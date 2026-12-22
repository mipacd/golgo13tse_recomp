#include "frame_runtime.hpp"
#include "sidescroll_test_renderer.hpp"
#include "test_dialogue_input.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <tuple>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing dialogue assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void setup(FrameRuntime& game,golgo::host::AspectRatio aspect,bool fill){
    GameplayRules rules;rules.health=CounterProtection::Infinite;rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    require(game.configure_gameplay_rules(rules),"Cannot configure route protections");
    require(game.configure_actor_viewport(static_cast<ViewportAspect>(aspect)),"Cannot configure dialogue viewport");
    game.configure_screen_fill(fill);
}
void run(const std::shared_ptr<const NativeCartridgeImage>& image,unsigned act,golgo::host::AspectRatio aspect,bool fill,unsigned& comparisons,const std::filesystem::path& output,unsigned& retained){
    auto live=std::make_unique<FrameRuntime>(image),control=std::make_unique<FrameRuntime>(image);
    setup(*live,aspect,fill);setup(*control,aspect,fill);
    SideScrollFrame warm(aspect);live->set_sidescroll_output(&warm);
    std::string error;require(live->start_act(act-1,error) && control->start_act(act-1,error),"Cannot begin dialogue route");
    std::set<std::tuple<unsigned,unsigned,unsigned,unsigned,unsigned>> covered;
    bool entered=false,returned=false,pictured=false;unsigned routes=0,dialogue_ticks=0;
    for(unsigned tick=0;tick<18000;++tick){
        const auto& scene=live->session().scene();const auto& encounter=scene.encounters().state();
        const bool dialogue=scene.opening().state().prg_bank_shadow==3 && scene.phase()==GameplayPhase::RoomCode0;
        std::unique_ptr<FrameRuntime> cold;SideScrollFrame restored(aspect);
        if(dialogue){
            ++dialogue_ticks;
            entered=true;routes|=1u<<static_cast<unsigned>(encounter.route);
            if(!pictured && fill && aspect==golgo::host::AspectRatio::Wide21x9 &&
                ((act==4 && encounter.frame_stage==4 && encounter.text_tile_offset>=32) ||
                 (act==13 && dialogue_ticks>=50 && encounter.ppu_transition_state==3))){
                std::vector<std::uint8_t> saved;require(live->export_save(saved,error),"Cannot retain GPU dialogue context");
                const auto name=act==4 ? "native-dialogue-conversation.g13s" : "native-dialogue-sign.g13s";
                std::ofstream file(output/name,std::ios::binary);file.write(reinterpret_cast<const char*>(saved.data()),saved.size());
                require(bool(file),"Cannot write GPU dialogue checkpoint");pictured=true;++retained;
            }
            const unsigned glyph_cursor=encounter.route==BankThreeRoute::NametableTransition ? encounter.ppu_cursor : encounter.text_tile_offset;
            const auto key=std::make_tuple(unsigned(encounter.route),unsigned(encounter.ppu_transition_state),unsigned(encounter.frame_stage),unsigned(encounter.script_state),glyph_cursor);
            if(covered.insert(key).second){
                std::vector<std::uint8_t> save;require(live->export_save(save,error),"Cannot export dialogue checkpoint: "+error);
                cold=std::make_unique<FrameRuntime>(image);setup(*cold,aspect,fill);
                require(cold->import_save(save,error),"Cannot import dialogue checkpoint: "+error);
                cold->set_sidescroll_output(&restored);
            }
        }
        const auto input=test::dialogue_input(scene,tick);
        const auto result=live->update(input),reference=control->update(input);
        require(result.status==NativeStepStatus::Advanced && reference.status==result.status,"Connected dialogue route stopped");
        require(live->memory().cpu_ram==control->memory().cpu_ram && live->display().pixels()==control->display().pixels() && live->display().pcm()==control->display().pcm(),"Dialogue composition changed original execution/output");
        if(cold){
            require(cold->update(input).status==NativeStepStatus::Advanced,"Cold dialogue update stopped");
            require(cold->memory().cpu_ram==live->memory().cpu_ram && cold->display().pixels()==live->display().pixels() && cold->display().pcm()==live->display().pcm(),"Cold dialogue simulation differs");
            require(restored.ready() && warm.ready() && !restored.bands().empty(),"Cold dialogue has no composed frame");
            for(const auto& band:restored.bands())require(band.background_valid && band.view.layout.extended,"Cold dialogue lost expanded room scenery");
            const auto composed=test::render_sidescroll(warm,image->character_data());
            require(composed==test::render_sidescroll(restored,image->character_data()),"Warm/cold dialogue world, text or HUD pixels differ");
            const unsigned width=warm.bands().front().view.layout.width;
            // Below the relocated L/B HUD, the entire native dialogue pane
            // must retain the original CPU renderer's pixels, including text,
            // zero-color background, actor/glyph priority and edge masks.
            for(const auto& band:warm.bands())for(unsigned y=std::max(48u,band.first_row);y<band.end_row;++y)for(unsigned x=0;x<256;++x){
                const int destination=band.view.layout.native_x+int(x);
                if(destination<0 || destination>=int(width))continue;
                const auto expected=display_palette[live->display().pixels()[y*256+x]&511];
                require(composed[y*width+destination]==expected,"Composed dialogue pane differs from original pixels: act="+std::to_string(act)+" x="+std::to_string(x)+" y="+std::to_string(y));
            }
            std::vector<std::uint8_t> a,b;require(live->export_save(a,error) && cold->export_save(b,error) && a==b,"Cold dialogue checkpoint continuation differs");
            ++comparisons;
        }
        if(entered && result.route==0 && result.phase==3){returned=true;break;}
    }
    if(covered.size()<5)for(const auto& key:covered)std::cerr<<"Dialogue stage "<<std::get<0>(key)<<'/'<<std::get<1>(key)<<'/'<<std::get<2>(key)<<'/'<<std::get<3>(key)<<'\n';
    require(entered && returned && covered.size()>=5,"Insufficient connected dialogue stages: act="+std::to_string(act)+" aspect="+std::to_string(unsigned(aspect))+" entered="+std::to_string(entered)+" returned="+std::to_string(returned)+" covered="+std::to_string(covered.size()));
    std::cout<<"Act "<<act<<" aspect="<<unsigned(aspect)<<" fill="<<fill<<": "<<covered.size()<<" cold dialogue stages / route bits="<<routes<<"; exact full composition, RAM, original pixels, PCM and saves\n";
}
}
int main(int argc,char** argv){try{
    require(argc==3,"Expected assets/output");const std::filesystem::path assets=argv[1],output=argv[2];std::filesystem::create_directories(output);
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets/"prg.bin"),load(assets/"chr.bin"));unsigned comparisons=0,retained=0;
    for(unsigned act:{4,10,13})for(auto aspect:{golgo::host::AspectRatio::Wide16x9,golgo::host::AspectRatio::Wide21x9})for(bool fill:{false,true})run(image,act,aspect,fill,comparisons,output,retained);
    require(comparisons>=60 && retained==2,"Insufficient dialogue restore comparisons/GPU contexts");std::cout<<comparisons<<" connected cold-restore images and continuations matched\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
