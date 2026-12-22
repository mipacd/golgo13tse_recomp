#include "frame_runtime.hpp"
#include "maze_world.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message) {if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream input(path,std::ios::binary);require(bool(input),"Missing maze entry assets");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
void checks(const std::string& assets) {
    const auto program=load(assets+"/prg.bin"),characters=load(assets+"/chr.bin");
    const auto image=std::make_shared<const NativeCartridgeImage>(program,characters);
    auto game=std::make_unique<FrameRuntime>(image);game->reset();std::string error;
    for(unsigned selector=0;selector<18;++selector) {
        if(!game->start_maze_room(selector,error))
            throw std::runtime_error("Maze "+std::to_string(selector)+": "+error);
        const auto& maze=game->session().scene().maze().state();
        const auto* layout=image->maze_world().layout(selector);
        require(game->can_continue() && maze.selector==selector && maze.frame_state==8 &&
            maze.map_address==layout->identity && maze.width==layout->width && maze.height==layout->height &&
            maze.grid_x==layout->start.x && maze.grid_y==layout->start.y &&
            maze.facing==static_cast<std::uint8_t>(layout->start.facing),"Maze entry pose/layout changed");
        require(maze.remaining_grenade_charges==3,"Maze entry did not supply grenades");
        const auto& ram=game->memory().cpu_ram;
        require((unsigned(ram[0x38]) | unsigned(ram[0x39])<<8)==200 &&
            (unsigned(ram[0x3a]) | unsigned(ram[0x3b])<<8)==400,"Maze entry resources are wrong");
        require(game->display().pcm().empty(),"Maze entry exposed setup audio");
        std::vector<std::uint8_t> save;require(game->export_save(save,error),"Cannot save initialized maze");
        auto restored=std::make_unique<FrameRuntime>(image);
        require(restored->import_save(save,error),"Cannot restore initialized maze");
        for(unsigned tick=0;tick<48;++tick) {
            // Exercise turning as well as the idle view without leaving the room.
            const std::uint8_t input=tick==8 ? 0x80 : tick==32 ? 0x40 : 0;
            const auto a=game->update(input),b=restored->update(input);
            require(a.status==NativeStepStatus::Advanced && a.status==b.status && a.frame==b.frame &&
                game->memory().cpu_ram==restored->memory().cpu_ram &&
                game->display().pixels()==restored->display().pixels() &&
                game->display().pcm()==restored->display().pcm(),"Maze save continuation changed");
        }
        std::cout<<"Maze "<<selector<<": native entry and 48-update state/image/PCM replay passed\n";
    }
    std::vector<std::uint8_t> before,after;
    require(game->export_save(before,error),"Cannot save before rejection");
    require(!game->start_maze_room(18,error) && game->export_save(after,error) && before==after,
        "Invalid selector modified the live session");
    auto stopped=*game->checkpoint();stopped.memory.cpu_ram[0xfb]=7;
    require(game->restore(stopped) && game->update(0).status==NativeStepStatus::Unsupported &&
        game->start_maze_room(0,error) && game->can_continue(),"Maze entry failed to recover stopped session");
    require(image->program_data()==program && image->character_data()==characters,"Maze entry modified immutable assets");
}
}
int main(int argc,char** argv) {
    try {require(argc==2,"Expected assets directory");checks(argv[1]);}
    catch(const std::exception& failure){std::cerr<<failure.what()<<'\n';return 1;}
}
