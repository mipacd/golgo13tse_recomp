#include "test_observed_game.hpp"
#include "frame_runtime.hpp"
#include "capture_fixture.hpp"
#include "checkpoint_codec.hpp"
#include "room_palette.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::string& path){
    std::ifstream input(path,std::ios::binary);require(bool(input),"Missing assets");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
using ObservedBus = test::ObservedBus;
using Game = test::ObservedGame;
bool panorama(const FrameCheckpoint& state){
    return state.session.scene.opening.prg_bank_shadow==2 ||
        (state.session.scene.opening.prg_bank_shadow==1 && static_cast<unsigned>(state.session.scene.phase_state.phase)==0x13);
}
void compare(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures){
    unsigned scenes=0,updates=0;std::uint64_t before=0,after=0;
    for(const auto& capture:captures)if(panorama(capture.checkpoint)){
        auto checked=std::make_unique<Game>(image,capture.checkpoint,ExecutionContract::AtomicAdmission);
        auto owned=std::make_unique<Game>(image,capture.checkpoint,ExecutionContract::ExclusiveUpdate);
        for(unsigned tick=0;tick<256;++tick){
            const auto buttons=static_cast<std::uint8_t>((tick<64 ? 0 : tick<128 ? 0x81 : tick<192 ? 0x41 : 0x11));
            const auto a=checked->step(buttons),b=owned->step(buttons);
            require(a.status==NativeStepStatus::Advanced && b.status==a.status,"Paired native pan/zoom stopped");
            require(checked->save(*image)==owned->save(*image) && checked->display.pixels()==owned->display.pixels() &&
                checked->display.pcm()==owned->display.pcm() && checked->bus.writes==owned->bus.writes,
                "Helper ownership changed saves/pixels/PCM/ordered production writes");
            ++updates;
        }
        before+=checked->bus.reads;after+=owned->bus.reads;++scenes;
    }
    require(scenes && after<before,"No duplicate pan/zoom work removed");
    std::cout<<scenes<<" contexts / "<<updates<<" updates: identical saves/pixels/PCM/ordered writes; reads "<<before<<" -> "<<after<<'\n';
}
void failure(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures){
    FrameDevices ad,bd;NativeMemoryBus a(image,ad),b(image,bd);
    auto seed=a.state();seed.mapper.program=2;seed.mapper.control=0x0C;
    seed.cpu_ram[0x21]=0;seed.cpu_ram[0x23]=0x20; // Seven legal references, then unsafe I/O.
    require(a.restore(seed) && b.restore(seed),"Cannot stage rejected source");
    ObservedBus checked(a,*image,ExecutionContract::AtomicAdmission),owned(b,*image,ExecutionContract::ExclusiveUpdate);
    RoomPaletteManager first,second;
    require(!first.decode_pan_zoom_tile_rows(checked,0) && !second.decode_pan_zoom_tile_rows(owned,0) &&
        checked.writes.empty() && !owned.writes.empty(),"Checked atomic/owned partial failure contract changed");
    auto program=image->program_data();
    for(unsigned family=0;family<13;++family){program[7*16384+0x7DC+2*family]=0;program[7*16384+0x7DD+2*family]=0x20;}
    auto broken=std::make_shared<const NativeCartridgeImage>(program,image->character_data());
    const FrameCheckpoint* fixture=nullptr;
    for(const auto& capture:captures)if(panorama(capture.checkpoint) &&
        static_cast<unsigned>(capture.checkpoint.session.scene.phase_state.phase)==0x13){fixture=&capture.checkpoint;break;}
    require(fixture,"Missing pan/zoom failure fixture");
    auto runtime=std::make_unique<FrameRuntime>(broken);TileFrame tiles;runtime->set_tile_output(&tiles,false);
    require(runtime->restore(*fixture),"Cannot restore failure fixture");
    bool rejected=false;std::uint64_t samples=0;
    for(unsigned tick=0;tick<64;++tick){
        samples=runtime->display().audio().state().samples;
        if(runtime->update(0x80).status==NativeStepStatus::Unsupported){rejected=true;break;}
    }
    std::vector<std::uint8_t> bytes;std::string error;
    require(rejected,"Bad graphics did not reject");
    require(!runtime->can_continue() && !runtime->checkpoint() && !runtime->export_save(bytes,error) &&
        !tiles.ready() && runtime->display().audio().state().samples==samples,"Failure published partial output or save");
    const auto ram=runtime->memory().cpu_ram;
    require(runtime->update(0).status==NativeStepStatus::Unsupported && ram==runtime->memory().cpu_ram,"Faulted pan/zoom retried");
    runtime->reset();require(runtime->update(0).status==NativeStepStatus::Advanced,"Reset did not recover failed session");
    std::cout<<"Atomic source rejection, partial exclusive failure, sticky fault/no output/save/retry and reset recovery passed\n";
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets and capture fixture");
    auto image=std::make_shared<const NativeCartridgeImage>(read(std::string(argv[1])+"/prg.bin"),read(std::string(argv[1])+"/chr.bin"));
    const auto captures=test::captured_checkpoints(argv[2],image);compare(image,captures);failure(image,captures);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

