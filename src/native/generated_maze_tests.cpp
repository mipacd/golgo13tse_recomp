#include "frame_runtime.hpp"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing generated maze assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
void reject(FrameRuntime& game,std::vector<std::uint8_t> bytes,std::size_t at,std::uint8_t value) {
    const auto before=game.checkpoint();const auto pixels=game.display().pixels();bytes.at(at)=value;
    std::uint32_t crc=~0u;for(std::size_t i=36;i<bytes.size();++i){crc^=bytes[i];for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^((crc&1) ? 0xedb88320u : 0);}
    for(unsigned i=0;i<4;++i)bytes[16+i]=static_cast<std::uint8_t>((~crc)>>(8*i));
    std::string error;require(!game.import_save(bytes,error) && game.memory().cpu_ram==before->memory.cpu_ram &&
        game.display().pixels()==pixels && game.maze_run_progress().frames==before->maze_run_progress.frames &&
        game.checkpoint()->generated_maze==before->generated_maze,"Malformed scenario save changed live state");
}
const MazeRoomState& maze(const FrameRuntime& game){return game.session().scene().maze().state();}
void step(FrameRuntime& game,std::uint8_t input=0) {
    if(game.update(input).status!=NativeStepStatus::Advanced)throw std::runtime_error("Unsupported generated frame "+std::to_string(maze(game).frame_state)+" layout "+std::to_string(maze(game).selector));
}
void wait(FrameRuntime& game,unsigned frame,unsigned maximum=240) {
    for(unsigned i=0;i<maximum;++i){if(maze(game).frame_state==frame)return;step(game);}
    throw std::runtime_error("Generated wait timed out: wanted "+std::to_string(frame)+" got "+std::to_string(maze(game).frame_state));
}
// Adopt a controlled view boundary to cover every portal independently of a
// route planner. Production travel below always uses actual port-one input.
void view(FrameRuntime& game,unsigned room,MazePose pose) {
    auto state=*game.checkpoint();auto& m=state.session.scene.maze;
    const auto* layout=state.generated_maze->scenario()->world().layout(room);require(layout,"Missing generated test layout");
    m.selector=static_cast<std::uint8_t>(room);m.grid_x=pose.x;m.grid_y=pose.y;m.facing=static_cast<std::uint8_t>(pose.facing);
    m.map_address=layout->identity;m.width=layout->width;m.height=layout->height;
    m.view_plan={m.selector,m.grid_x,m.grid_y,m.facing};m.frame_state=0x1e;m.stage=0;
    m.active_object_count=0;m.objects={};m.animation_busy=m.object_block_flags=m.movement_kind=m.movement_animation=m.redraw_requested=0;
    m.scenario_portal.reset();m.scenario_completed=false;
    state.maze_run_progress={};state.maze_run_progress.entered=true;
    auto& ram=state.memory.cpu_ram;
    ram[0x500]=m.frame_state;ram[0x501]=m.selector;ram[0x502]=0;
    for(unsigned i=0;i<4;++i)ram[0x510+i]=m.view_plan[i];
    ram[0x514]=static_cast<std::uint8_t>(m.map_address);ram[0x515]=static_cast<std::uint8_t>(m.map_address>>8);
    ram[0x516]=m.width;ram[0x517]=m.height;ram[0x518]=m.grid_x;ram[0x519]=m.grid_y;ram[0x51a]=m.facing;
    ram[0x301]=ram[0x6f]=ram[0x71]=ram[0x72]=ram[0x84]=ram[0x7c]=0;
    for(unsigned i=0;i<15*16;++i)ram[0x310+i]=0;
    state.maze_exploration.reset();state.overworld_exploration.reset();
    require(game.restore(state),"Cannot adopt generated portal boundary");wait(game,8);step(game);
}
void replay(FrameRuntime& game,const std::shared_ptr<const NativeCartridgeImage>& image) {
    const auto state=game.checkpoint();auto copy=std::make_unique<FrameRuntime>(image);
    copy->configure_gameplay_rules(game.gameplay_rules());
    require(state && copy->restore(*state),"Cannot restore generated in-process checkpoint");
    for(unsigned i=0;i<24;++i) {
        const std::uint8_t input=i==4 ? 0x80 : i==16 ? 0x40 : 0;
        step(game,input);step(*copy,input);
        require(game.memory().cpu_ram==copy->memory().cpu_ram && game.display().pixels()==copy->display().pixels() &&
            game.display().pcm()==copy->display().pcm() && maze(game).scenario_completed==maze(*copy).scenario_completed,
            "Generated checkpoint continuation changed state, pixels or audio");
    }
}
void boundaries() {
    MazeRunProgress progress;
    for(unsigned i=0;i<10;++i)progress.observe(false,false,200);
    require(!progress.entered && !progress.frames,"Run clock counted initialization");
    progress.observe(true,false,200);require(progress.entered && !progress.frames,"Run clock did not start at input");
    progress.observe(false,false,200);progress.observe(false,true,200);
    require(progress.finished && progress.won && progress.frames==2,"Run clock missed completion");
    progress.observe(true,false,0);require(progress.frames==2 && progress.won,"Finished run clock changed");
    MazeLayout layout;layout.identity=1;layout.width=3;layout.height=1;layout.sampling_window.fill(0x55);
    auto world=std::make_shared<const MazeWorld>(std::vector<MazeLayout>{layout},std::array<std::uint8_t,6>{});
    MazeScenarioRoom room;room.encounters.push_back({0,0,1,0xd6});MazeScenario scenario(world,{room});
    require(scenario.spawns(0,{0,0,MazeFacing::East},false,3).types[1]==0xd6 &&
        scenario.spawns(0,{1,0,MazeFacing::West},false,3).types[1]==0xd6,"Laser boundary missing one approach");
    for(auto pose:{MazePose{1,0,MazeFacing::East},MazePose{1,0,MazeFacing::North},MazePose{2,0,MazeFacing::West}})
        require(!scenario.spawns(0,pose,false,3).types[1],"Laser appeared beyond its single boundary");
    require(scenario.spawns(0,{2,0,MazeFacing::West},false,0).types[0]==0xd1,"Zero-grenade resupply missing");
}
void checks(const std::string& assets,const std::string& output) {
    std::filesystem::create_directories(output);
    const auto prg=load(assets+"/prg.bin"),chr=load(assets+"/chr.bin");
    const auto image=std::make_shared<const NativeCartridgeImage>(prg,chr);
    auto game=std::make_unique<FrameRuntime>(image);game->reset();std::string error;
    GameplayRules rules;rules.health=rules.ammunition=CounterProtection::Infinite;
    require(game->configure_gameplay_rules(rules),"Cannot configure generated regression policies");
    unsigned doors=0,ladders=0,falls=0,exits=0;
    for(unsigned difficulty=0;difficulty<3;++difficulty) {
        golgo::host::MazeSelection selection;selection.difficulty=static_cast<golgo::host::MazeDifficulty>(difficulty);selection.seed=0x12345;
        if(!game->start_generated_maze(selection,error))throw std::runtime_error(error);
        const auto data=game->checkpoint()->generated_maze;
        require(data && maze(*game).width==data->definition().floors[0].width,"Generated geometry not bound at entry");
        replay(*game,image);
        std::vector<std::uint8_t> bytes;
        require(game->export_save(bytes,error) && bytes[8]==7,"Generated scenario was not saved as V7");
        std::ofstream fixture(std::filesystem::path(output)/("generated-"+std::to_string(difficulty)+".g13s"),std::ios::binary);
        fixture.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());require(bool(fixture),"Cannot write generated save fixture");
        auto loaded=std::make_unique<FrameRuntime>(image);loaded->configure_gameplay_rules(game->gameplay_rules());
        require(loaded->import_save(bytes,error) && loaded->generated_maze() &&
            loaded->generated_maze()->definition().selection.seed==data->definition().selection.seed &&
            loaded->maze_run_progress().frames==game->maze_run_progress().frames,"Generated portable continuation lost world or clock");
        const auto tail=bytes.size()-(bytes[bytes.size()-2]+256u*bytes.back());
        reject(*loaded,bytes,tail,3); // Difficulty enum.
        reject(*loaded,bytes,tail+5,255); // Noncanonical seed.
        reject(*loaded,bytes,tail+7,0); // Unsupported generator.
        reject(*loaded,bytes,tail+22,2); // Non-boolean entered flag.
        reject(*loaded,bytes,tail+8,255); // Asset component selectors must match at restore.
        for(unsigned z=0;z<data->definition().floors.size();++z) {
            const auto& floor=data->definition().floors[z];
            for(const auto& portal:floor.portals) {
                const MazePose pose{static_cast<std::uint8_t>(portal.x),static_cast<std::uint8_t>(portal.y),static_cast<MazeFacing>(portal.facing)};
                view(*game,z,pose);
                if(portal.kind==golgo::host::MazeConnection::Fall) {
                    bool arrived=false;
                    for(unsigned tick=0;tick<600;++tick){step(*game);if(maze(*game).selector!=z){arrived=true;break;}}
                    require(arrived && maze(*game).selector==portal.destination,"Generated fall missed target layout");++falls;continue;
                }
                step(*game,0x10);
                const bool door=portal.kind==golgo::host::MazeConnection::Door || portal.kind==golgo::host::MazeConnection::InteriorDoor || portal.kind==golgo::host::MazeConnection::Exit;
                wait(*game,door ? 0x10 : 0x16);
                require(maze(*game).selector==z && !maze(*game).scenario_completed,"Approach crossed a portal before confirmation");
                // Replaying the zoom/wait boundary must retain the chosen portal.
                const auto zoom=game->checkpoint();auto resumed=std::make_unique<FrameRuntime>(image);
                resumed->configure_gameplay_rules(game->gameplay_rules());
                require(zoom && resumed->restore(*zoom),"Cannot retain generated portal during confirmation");
                if(door && doors==0) {
                    step(*game,0x20);wait(*game,8);
                    require(maze(*game).selector==z && maze(*game).grid_x==portal.x && maze(*game).grid_y==portal.y &&
                        !maze(*game).scenario_completed && game->restore(*zoom),"Door cancellation moved the player");
                }
                std::vector<std::uint8_t> zoom_file;
                require(game->export_save(zoom_file,error) && resumed->import_save(zoom_file,error),"Cannot persist pending generated portal");
                const auto zoom_tail=zoom_file.size()-(zoom_file[zoom_file.size()-2]+256u*zoom_file.back());
                reject(*resumed,zoom_file,zoom_tail+26,255); // Pending portal room.
                if(doors==0 && door) {
                    std::ofstream pending(std::filesystem::path(output)/"pending-door.g13s",std::ios::binary);
                    pending.write(reinterpret_cast<const char*>(zoom_file.data()),zoom_file.size());require(bool(pending),"Cannot write pending-door fixture");
                }
                step(*game,0);step(*resumed,0);step(*game,1);step(*resumed,1);
                for(unsigned tick=0;tick<240 && maze(*game).frame_state!=8;++tick) {
                    step(*game);step(*resumed);
                    require(game->memory().cpu_ram==resumed->memory().cpu_ram && game->display().pcm()==resumed->display().pcm(),"Portal continuation differs");
                }
                require(maze(*game).frame_state==8,"Confirmed portal did not return to input");
                if(portal.kind==golgo::host::MazeConnection::Exit){require(maze(*game).scenario_completed && game->maze_run_progress().finished && game->maze_run_progress().won,"Exit not completed");++exits;}
                else {
                    require(maze(*game).selector==portal.destination && maze(*game).grid_x==portal.target_x && maze(*game).grid_y==portal.target_y &&
                        maze(*game).facing==portal.target_facing,"Portal arrived at wrong pose");
                    if(door)++doors;else ++ladders;
                }
            }
        }
        std::cout<<"Generated difficulty "<<difficulty<<": "<<data->definition().floors.size()<<" zones initialized and all portal boundaries exercised\n";
    }
    require(doors && ladders && falls && exits==3,"Generated regression missed a portal category");
    for(unsigned generation:{1u,2u})for(unsigned difficulty=0;difficulty<3;++difficulty) {
        golgo::host::MazeSelection legacy;legacy.generation=generation;legacy.seed=42;legacy.difficulty=static_cast<golgo::host::MazeDifficulty>(difficulty);
        require(game->start_generated_maze(legacy,error),"Legacy generated password entry failed");replay(*game,image);
    }
    auto old=game->checkpoint();golgo::host::MazeSelection bad;bad.stock=0;
    require(!game->start_generated_maze(bad,error) && game->checkpoint()->generated_maze==old->generated_maze &&
        game->memory().cpu_ram==old->memory.cpu_ram,"Rejected generated entry changed current game");
    golgo::host::MazeSelection challenge;challenge.seed=2;challenge.challenge=true;
    require(game->start_generated_maze(challenge,error) && game->gameplay_rules().challenge && !game->gameplay_rules().protects_health(),"Generated challenge did not override cheat policy");
    require(game->start_maze_room(0,error) && !game->generated_maze() && !game->gameplay_rules().challenge && game->gameplay_rules().protects_health(),"Generated world/challenge leaked into stock entry");
    require(image->program_data()==prg && image->character_data()==chr,"Generated gameplay modified original assets");
    std::cout<<"Native generated portals: doors="<<doors<<" ladders="<<ladders<<" falls="<<falls<<" exits="<<exits<<"; original asset bytes unchanged\n";
}
void console_files(const std::string& assets,const std::string& directory) {
    const auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    unsigned files=0;
    for(const auto& entry:std::filesystem::directory_iterator(directory))if(entry.path().extension()==".g13s") {
        auto game=std::make_unique<FrameRuntime>(image);const auto bytes=load(entry.path().string());std::string error;
        require(game->import_save(bytes,error) && game->generated_maze() && game->generated_maze()->definition().selection.seed==0x12345,
            "SH4 generated file did not reconstruct scenario");
        std::vector<std::uint8_t> canonical;require(game->export_save(canonical,error) && canonical==bytes,"SH4 generated save changed on Windows roundtrip");
        const auto frames=game->maze_run_progress().frames;
        for(unsigned i=0;i<16;++i)step(*game);
        require(game->maze_run_progress().frames==frames+16,"SH4 generated clock did not continue");++files;
    }
    require(files==2,"Expected two generated VMU generations");
    std::cout<<"SH4 V7 generated files: two byte-exact Windows roundtrips and native continuations passed\n";
}
}
int main(int argc,char** argv){try{require(argc==3 || argc==4,"Expected assets, output directory and optional console saves");boundaries();checks(argv[1],argv[2]);if(argc==4)console_files(argv[1],argv[3]);}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
