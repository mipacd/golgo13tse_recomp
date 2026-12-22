#include "checkpoint_codec.hpp"
#include "capture_fixture.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
using golgo::host::AudioRendering;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
std::vector<std::uint8_t> load(const std::string& path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing FM test assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
std::vector<std::uint8_t> save(const FrameRuntime& game){
    std::vector<std::uint8_t> bytes;std::string error;require(game.export_save(bytes,error),error.c_str());return bytes;
}
std::vector<std::uint8_t> canonical(const FrameRuntime& game){
    auto state=game.checkpoint();require(bool(state),"Missing complete FM frame");state->audio_presentation.reset();
    return encode_checkpoint(*state,game.active_assets().identity());
}
void advance(FrameRuntime& game,unsigned buttons=0){require(game.update(buttons).status==NativeStepStatus::Advanced,"Native FM update rejected");}
bool audible(const std::vector<std::int16_t>& pcm){return std::any_of(pcm.begin(),pcm.end(),[](int value){return std::abs(value)>100;});}
void direct(const NativeCartridgeImage& assets,AudioRendering mode){
    AudioSnapshot driver;driver.voices[0].active=1;driver.voices[0].duration=60;
    driver.voices[0].channel_control=15;driver.voices[0].timer_low=253;
    driver.voices[0].stream_pointer=0xA827;
    std::string error;auto fm=make_fm_presentation(mode,44100,driver,assets,nullptr,error);require(bool(fm),error.c_str());
    fm->command_started({1,3});fm->tick_completed(driver);
    PsgAudio psg;auto state=psg.snapshot();std::vector<std::int16_t> pcm(4000);fm->render(state,pcm.data(),pcm.size());
    require(audible(pcm),"Typed FM music voice silent");
    auto saved=fm->snapshot();require(saved->bytes.size()<32768,"FM snapshot exceeds portable extension budget");
    fm->render(state,pcm.data(),pcm.size());
    auto resumed=make_fm_presentation(mode,44100,driver,assets,saved.get(),error);require(bool(resumed),error.c_str());
    std::vector<std::int16_t> actual(pcm.size());resumed->render(state,actual.data(),actual.size());
    require(actual==pcm,"FM presentation/filter continuation changed");
    require(fm->snapshot()->bytes==resumed->snapshot()->bytes,"FM presentation counters/chips did not resume exactly");
    fm->command_started({14,4});driver.voices[2].active=1;fm->tick_completed(driver);
    auto effects=fm->snapshot();require(effects->bytes[5]==4 && effects->bytes[6]==4,"Lower-priority effect was remixed as music");
    driver.voices[2].active=0;driver.voices[7].active=1;fm->tick_completed(driver);
    effects=fm->snapshot();require(effects->bytes[5]==0 && effects->bytes[6]==8,"Priority effect mask or ended-effect cleanup failed");
    fm->command_started({0,255});driver={};fm->tick_completed(driver);
    saved=fm->snapshot();require(saved->bytes[5]==0 && saved->bytes[6]==0 && saved->bytes[7]==0,"Stop command retained voices/cue");
    require(bool(make_fm_presentation(mode,44100,driver,assets,saved.get(),error)),"Stopped FM state did not restore");
    auto bad=*saved;bad.bytes.back()^=1;
    require(!make_fm_presentation(mode,44100,driver,assets,&bad,error),"Corrupt FM wrapper accepted");
}
void runtime(const std::shared_ptr<const NativeCartridgeImage>& assets,AudioRendering mode,const std::filesystem::path& output){
    auto fm=std::make_unique<FrameRuntime>(assets),original=std::make_unique<FrameRuntime>(assets);
    std::string error;fm->reset();original->reset();
    require(fm->configure_audio_rendering(mode,error),error.c_str());
    unsigned different=0,musical=0;
    for(unsigned i=0;i<3300;++i) {
        const auto& ram=original->memory().cpu_ram;
        const unsigned buttons=ram[0xFB]==5 ? ((i&7)==0 ? 8 : 0) :
            ram[0xFB]==3 ? ((i&7)==0 ? ((ram[0x418]&15)==3 ? 2 : 1) : 0) : 0x81;
        advance(*fm,buttons);advance(*original,buttons);
        require(canonical(*fm)==save(*original),"FM changed canonical game/PSG continuation");
        different+=fm->display().pcm()!=original->display().pcm();
        musical+=(fm->session().scene().audio().state().voices[0].active&1)!=0;
    }
    require(different>100 && musical>100,"Native sound-driver events never reached FM presentation");
    const auto saved=save(*fm);require(saved[8]==12,"FM save did not use optional V12 envelope");
    {std::ofstream file(output/(mode==AudioRendering::Ym2612 ? "ym2612.g13s" : "opl3.g13s"),std::ios::binary);file.write(reinterpret_cast<const char*>(saved.data()),saved.size());require(bool(file),"Cannot write cross-build FM fixture");}
    auto resumed=std::make_unique<FrameRuntime>(assets);
    require(resumed->configure_audio_rendering(mode,error) && resumed->import_save(saved,error),error.c_str());
    require(save(*resumed)==saved,"Fresh-instance FM save roundtrip changed bytes");
    for(unsigned i=0;i<90;++i){advance(*fm);advance(*resumed);require(fm->display().pcm()==resumed->display().pcm() && save(*fm)==save(*resumed),"Fresh native FM save changed next PCM/state");}
    auto invalid=*fm->checkpoint();auto audio=std::make_shared<AudioPresentationState>(*invalid.audio_presentation);
    audio->bytes.back()^=1;invalid.audio_presentation=audio;const auto before=save(*fm);
    require(!fm->restore(invalid) && save(*fm)==before,"Rejected FM restore changed live game or audio");
    auto corrupted=before;corrupted.back()^=1;
    require(!fm->import_save(corrupted,error) && save(*fm)==before,"Corrupt envelope changed live state");
    auto native=std::make_unique<FrameRuntime>(assets);require(native->import_save(saved,error),error.c_str());
    require(native->audio_rendering()==AudioRendering::Nes && !native->checkpoint()->audio_presentation && save(*native)[8]<12,
        "Original-audio preference retained an active FM extension");
    const auto other=mode==AudioRendering::Ym2612 ? AudioRendering::Opl3 : AudioRendering::Ym2612;
    auto changed=std::make_unique<FrameRuntime>(assets);require(changed->configure_audio_rendering(other,error) && changed->import_save(saved,error),error.c_str());
    require(changed->audio_rendering()==other && canonical(*changed)==canonical(*native),"Load changed chosen rendering mode or canonical PSG");
    bool heard=false;for(unsigned i=0;i<60;++i){advance(*changed);heard|=audible(changed->display().pcm());}require(heard,"Mode-changing FM restore failed to revoice");
    auto old=save(*original);require(resumed->import_save(old,error),error.c_str());
    heard=false;for(unsigned i=0;i<60;++i){advance(*resumed);heard|=audible(resumed->display().pcm());}require(heard,"PSG-only save did not recover FM musical context");
    resumed->reset();require(resumed->audio_rendering()==mode,"Reset lost FM preference");
    advance(*resumed);auto reset=save(*resumed);require(resumed->import_save(reset,error),"Reset FM state failed to resume");
    resumed->configure_audio(48000);advance(*resumed);
    auto rate=save(*resumed);require(resumed->display().audio().state().sample_rate==48000 && resumed->import_save(rate,error),"FM rate reconfiguration/save failed");
    require(resumed->start_act(0,error) && resumed->audio_rendering()==mode,"Act selection lost FM preference");
    require(resumed->configure_audio_rendering(AudioRendering::Nes,error) && save(*resumed)[8]<12,"Original mode retained FM save payload");
    std::cout<<(mode==AudioRendering::Ym2612 ? "YM2612" : "OPL3")<<" portable save bytes "<<saved.size()<<", canonical state unchanged, exact 90-update continuation\n";
}
#ifdef GOLGO_NATIVE_CAPTURE_FIXTURE_PATH
void captured_modes(const std::shared_ptr<const NativeCartridgeImage>& assets){
    unsigned contexts=0,updates=0;
    for(const auto& capture:test::captured_checkpoints(GOLGO_NATIVE_CAPTURE_FIXTURE_PATH,assets))
    for(auto mode:{AudioRendering::Ym2612,AudioRendering::Opl3}) {
        auto fm=std::make_unique<FrameRuntime>(assets),original=std::make_unique<FrameRuntime>(assets);std::string error;
        require(fm->configure_audio_rendering(mode,error) && fm->restore(capture.checkpoint) && original->restore(capture.checkpoint),"Captured FM context restore failed");
        for(unsigned i=0;i<32;++i){advance(*fm);advance(*original);require(canonical(*fm)==save(*original),"FM altered captured game mode");++updates;}
        auto resumed=std::make_unique<FrameRuntime>(assets);
        require(resumed->configure_audio_rendering(mode,error) && resumed->import_save(save(*fm),error),error.c_str());
        for(unsigned i=0;i<32;++i){advance(*fm);advance(*resumed);require(fm->display().pcm()==resumed->display().pcm() && save(*fm)==save(*resumed),"Captured FM mode lost exact continuation");++updates;}
        ++contexts;
    }
    require(contexts==44,"FM mode coverage lost annotated contexts");
    std::cout<<contexts<<" annotated mode/renderer contexts, "<<updates<<" canonical or exact FM continuation updates\n";
}
#endif
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets and fixture output");require(FrameRuntime::fm_audio_available(),"FM test built without optional backend");
    auto assets=std::make_shared<const NativeCartridgeImage>(load(std::string(argv[1])+"/prg.bin"),load(std::string(argv[1])+"/chr.bin"));
    std::filesystem::create_directories(argv[2]);
    for(auto mode:{AudioRendering::Ym2612,AudioRendering::Opl3}){direct(*assets,mode);runtime(assets,mode,argv[2]);}
#ifdef GOLGO_NATIVE_CAPTURE_FIXTURE_PATH
    captured_modes(assets);
#endif
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
