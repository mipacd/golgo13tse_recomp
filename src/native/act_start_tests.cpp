#include "frame_runtime.hpp"
#include "display_palette.hpp"
#include "stage_select.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::filesystem::path& path) {
    std::ifstream input(path,std::ios::binary);require(bool(input),"missing act test assets");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
void screenshot(const std::filesystem::path& path,const FrameDevices& display) {
    std::ofstream image(path,std::ios::binary);image<<"P6\n256 240\n255\n";
    for(auto index:display.pixels()) {
        const auto c=display_palette[index&511];const char rgb[]{char(c>>16),char(c>>8),char(c)};image.write(rgb,3);
    }
    require(bool(image),"cannot write act screenshot");
}
void story_resume(const std::shared_ptr<const golgo13::decomp::NativeCartridgeImage>& image,const std::filesystem::path& output){
    using namespace golgo13::decomp;
    const auto plan=MazeRoomManager::story_resume_plan();const auto& program=image->program_data();
    const std::array<std::uint8_t,4> fields{plan.selector,plan.pose.x,plan.pose.y,static_cast<std::uint8_t>(plan.pose.facing)};
    // Independently verify the original $86B4 LDA/STA plan before the route
    // into room $43 and its story continuation into Act 12 / room $44.
    for(unsigned i=0;i<4;++i){
        const unsigned at=4*16384+0x6B4+i*5;
        require(program[at]==0xA9 && program[at+1]==fields[i] && program[at+2]==0x8D &&
            program[at+3]==0x10+i && program[at+4]==5,"Act 12 resume differs from original maze exit");
    }
    require(program[4*16384+0xBEC]==0x43,"Story predecessor route changed");
    const auto& stub=image->maze_visuals().upload_stub();require(stub.supported(),"Maze uploader asset invalid");
    const auto template_bytes=stub.bytes();for(unsigned i=0;i<6;++i)
        require(template_bytes[i]==program[4*16384+0x1074+i],"Owned maze uploader template differs");
    FrameDevices display;NativeMemoryBus bus(image,display);MazeRoomManager manager;
    const auto original=bus.snapshot();auto invalid=MazeStoryContext{plan,stub,3};
    invalid.plan.pose.x=image->maze_world().layout(plan.selector)->width;
    require(!manager.prepare_story_resume(bus,image->maze_world(),invalid) && bus.state().cpu_ram==original.cpu_ram,
        "Invalid resume coordinate changed memory");
    invalid={plan,stub,3};invalid.graphics_uploader.return_opcode=0;
    require(!manager.prepare_story_resume(bus,image->maze_world(),invalid) && bus.state().cpu_ram==original.cpu_ram,
        "Invalid upload descriptor changed memory");
    auto game=std::make_unique<FrameRuntime>(image);game->reset();std::string error;
    require(game->start_act(11,error),"Cannot start Act 12 story");
    require(game->session().scene().maze().state().view_plan==fields &&
        game->session().scene().maze().state().ppu_upload_stub.bytes()==template_bytes,
        "Act 12 did not preserve its maze prerequisites");
    auto restored=std::make_unique<FrameRuntime>(image);bool title=false,entered=false,saved=false;
    for(unsigned tick=0;tick<1400;++tick){
        const auto& scene=game->session().scene();const unsigned bank=scene.opening().state().prg_bank_shadow;
        const std::uint8_t input=bank==3 ? ((tick&7)==0 ? ((scene.encounters().state().script_state&15)==3 ? 2 : 1) : 0) :
            bank==5 ? ((tick&7)==0 ? 8 : 0) : bank==4 ? 0 : static_cast<std::uint8_t>(128|(tick%6<3 ? 1 : 0));
        require(game->update(input).status==NativeStepStatus::Advanced,"Act 12 story/maze handoff stopped");
        const auto& effect=game->session().scene().effects().state();title|=effect.effect_id==12 && (effect.stage&0x80);
        if(saved){
            require(restored->update(input).status==NativeStepStatus::Advanced && game->memory().cpu_ram==restored->memory().cpu_ram &&
                game->display().pixels()==restored->display().pixels() && game->display().pcm()==restored->display().pcm(),
                "Saved story prerequisite changed maze continuation");
        }
        if(tick==400){
            std::vector<std::uint8_t> bytes;require(game->export_save(bytes,error) && restored->import_save(bytes,error),"Cannot save/restore story before maze return");saved=true;
        }
        const auto& after=game->session().scene();const auto& maze=after.maze().state();
        if(after.opening().state().prg_bank_shadow==4 && maze.frame_state==8){
            const auto* layout=image->maze_world().layout(plan.selector);
            require(maze.selector==plan.selector && maze.grid_x==plan.pose.x && maze.grid_y==plan.pose.y &&
                maze.facing==static_cast<std::uint8_t>(plan.pose.facing) && maze.map_address==layout->identity &&
                maze.remaining_grenade_charges==3 && maze.ppu_upload_stub.supported(),"Story resumed at the wrong maze pose/resources");
            entered=true;
        }
    }
    require(title && saved && entered,"Act 12 title, story save or maze return was not reached");
    screenshot(output/"act-12-maze-return.ppm",game->display());
    auto broken=program;broken[4*16384+0x1074]=0;
    auto bad_image=std::make_shared<const NativeCartridgeImage>(broken,image->character_data());
    auto rejected=std::make_unique<FrameRuntime>(bad_image);rejected->reset();const auto before=rejected->checkpoint();
    require(!rejected->start_act(11,error) && rejected->memory().cpu_ram==before->memory.cpu_ram &&
        rejected->session().execution()==before->session.execution,"Invalid prerequisite changed live game during launch");
    std::cout<<"Act 12 original plan/uploader provenance, 1400-update connected story/maze return, saved continuation and transactional rejection passed\n";
}
void checks(const std::filesystem::path& assets,const std::filesystem::path& output) {
    const auto program=load(assets/"prg.bin"),characters=load(assets/"chr.bin");
    const auto image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(program,characters);
    FrameRuntime game(image);game.reset();std::filesystem::create_directories(output);std::string error;
    story_resume(image,output);
    for(unsigned act=0;act<golgo::host::acts.size();++act) {
        if(!game.start_act(act,error))throw std::runtime_error("act "+std::to_string(act+1)+": "+error);
        const auto& expected=golgo::host::acts[act];const auto& scene=game.session().scene();
        require(game.can_continue() && game.session().execution().completed_interrupts==2,"act did not finish native initialization");
        std::cout<<"Entry act="<<act+1<<" room="<<unsigned(scene.rooms().state().active_room)<<" variant="<<unsigned(scene.phases().state().sound_variant)
            <<" coarse="<<unsigned(scene.rooms().state().coarse_scroll)<<" phase="<<unsigned(scene.phase())<<'\n';
        require(scene.rooms().state().active_room==expected.opening_room &&
            scene.phases().state().sound_variant==expected.sound_variant && scene.rooms().state().packed_initial_scroll==expected.packed_scroll,
            "act entry does not match real title event");
        require(game.display().pcm().empty(),"act switch exposed prior audio");
        bool title=false;unsigned title_updates=0;
        for(unsigned tick=0;tick<600;++tick) {
            const auto result=game.update(0);
            if(result.status!=golgo13::decomp::NativeStepStatus::Advanced)
                throw std::runtime_error("act "+std::to_string(act+1)+" unsupported update "+std::to_string(tick));
            const auto& effect=game.session().scene().effects().state();
            if(effect.effect_id==act+1 && (effect.stage&0x80)) {title=true;++title_updates;}
            if(title_updates==60){screenshot(output/("act-"+std::to_string(act+1)+".ppm"),game.display());
                std::cout<<"Title capture act="<<act+1<<" update="<<result.frame<<'\n';}
        }
        require(title,"act never reached its original numbered title effect");
        std::vector<std::uint8_t> bytes;require(game.export_save(bytes,error),"act could not be saved");
        FrameRuntime restored(image);require(restored.import_save(bytes,error),"act save rejected");
        for(unsigned tick=0;tick<16;++tick) {
            const auto a=game.update(0),b=restored.update(0);
            require(a.status==b.status && a.status==golgo13::decomp::NativeStepStatus::Advanced && a.frame==b.frame &&
                game.memory().cpu_ram==restored.memory().cpu_ram && game.display().pixels()==restored.display().pixels() &&
                game.display().pcm()==restored.display().pcm(),"act save continuation changed");
        }
        std::cout<<"Act "<<act+1<<" room="<<unsigned(expected.opening_room)<<" title="<<act+1<<" updates=616\n";
    }
    const auto before=game.checkpoint();const auto pixels=game.display().pixels();
    require(!game.start_act(13,error) && game.memory().cpu_ram==before->memory.cpu_ram &&
        game.display().pixels()==pixels,"invalid act changed live game");
    auto stopped=*before;stopped.memory.cpu_ram[0xFB]=7;
    require(game.restore(stopped) && game.update(0).status==golgo13::decomp::NativeStepStatus::Unsupported &&
        game.start_act(0,error) && game.can_continue(),"act restart did not recover a stopped session");
    auto corrupt=program;corrupt[7*16384+0x1883]=0;corrupt[7*16384+0x1884]=0;
    const auto unsupported=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(corrupt,characters);
    FrameRuntime other(unsupported);other.reset();const auto original=other.checkpoint();
    require(!other.start_act(0,error) && other.memory().cpu_ram==original->memory.cpu_ram &&
        other.session().execution()==original->session.execution,"unsupported title table changed live game");
}
}
int main(int argc,char** argv){try{require(argc==3,"expected assets and screenshot directory");checks(argv[1],argv[2]);}
catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
