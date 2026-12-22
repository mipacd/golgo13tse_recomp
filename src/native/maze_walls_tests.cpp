#include "capture_fixture.hpp"
#include "checkpoint_codec.hpp"
#include "checkpoint_test_formats.hpp"
#include "display_palette.hpp"
#include "tile_test_renderer.hpp"
#include <filesystem>
#include <iostream>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing wall assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
const MazeRoomState& maze(const FrameRuntime& game){return game.session().scene().maze().state();}
const MazeObjectRecord* wall(const FrameRuntime& game) {
    const auto& state=maze(game);
    for(unsigned i=0;i<std::min<std::size_t>(state.active_object_count,state.objects.size());++i)
        if((state.objects[i].type&0x3f)==3)return &state.objects[i];
    return nullptr;
}
void step(FrameRuntime& game,std::uint8_t input=0) {
    const auto result=game.update(input);
    require(result.status==NativeStepStatus::Advanced,"Wall route stopped at frame "+std::to_string(result.frame)+
        ", maze state "+std::to_string(maze(game).frame_state));
}
void settled(FrameRuntime& game,unsigned x,unsigned y,unsigned facing) {
    std::cout<<"Await pose "<<x<<','<<y<<','<<facing<<" from "<<unsigned(maze(game).grid_x)<<','<<unsigned(maze(game).grid_y)
        <<','<<unsigned(maze(game).facing)<<" frame-state="<<unsigned(maze(game).frame_state)<<'\n';
    for(unsigned i=0;i<512;++i) {
        step(game);const auto& state=maze(game);
        if(state.frame_state==8 && state.grid_x==x && state.grid_y==y && state.facing==facing && !state.animation_busy) {
            step(game); // Release through an actual input-polling standard frame.
            return;
        }
    }
    const auto& state=maze(game);
    throw std::runtime_error("Maze did not settle at requested pose; actual "+std::to_string(state.grid_x)+","+
        std::to_string(state.grid_y)+","+std::to_string(state.facing)+" state="+std::to_string(state.frame_state));
}
void turn(FrameRuntime& game,unsigned facing) {
    const auto x=maze(game).grid_x,y=maze(game).grid_y;
    step(game,0x80);settled(game,x,y,facing);
}
void screenshot(const std::filesystem::path& path,const FrameRuntime& game) {
    std::ofstream image(path,std::ios::binary);image<<"P6\n256 240\n255\n";
    for(auto index:game.display().pixels()) {
        const auto c=display_palette[index];const char rgb[]{char(c>>16),char(c>>8),char(c)};image.write(rgb,3);
    }
    require(bool(image),"Cannot save native wall image");
}
void model() {
    for(unsigned x=0;x<16;++x)for(unsigned y=0;y<15;++y) {
        MazeWallHistory history;const MazeWallPose north{0x9503,static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y+1),0};
        require(history.remember(north) && history.contains({0x9503,static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),2}),"Opposite N/S edge was not shared");
        if(x<15) {
            require(history.remember({0x9503,static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),1}) &&
                history.contains({0x9503,static_cast<std::uint8_t>(x+1),static_cast<std::uint8_t>(y),3}),"Opposite E/W edge was not shared");
        }
        auto snapshot=history;require(snapshot.edges().data()==history.edges().data(),"Snapshot cloned immutable wall history");
        const auto size=snapshot.edges().size();
        require(history.remember({0x9504,0,0,0}) && snapshot.edges().size()==size &&
            !snapshot.contains({0x9504,0,0,0}),"Future breach mutated an earlier snapshot");
    }
    MazeWallHistory history;require(!history.remember({0,0,0,0}) && !history.remember({1,16,0,0}) &&
        !history.remember({1,0,16,0}) && !history.remember({1,0,0,3}),"Invalid physical edge admitted");
    std::vector<MazeWallEdge> keys;for(unsigned i=1;i<=MazeWallHistory::maximum_edges;++i)keys.push_back({static_cast<std::uint16_t>(i),0,0,0});
    require(history.restore(keys) && !history.remember({5000,0,0,0}),"Wall capacity not enforced");
    auto invalid=keys;invalid[1]=invalid[0];require(!history.restore(invalid) && history.edges()==keys,"Invalid restore mutated history");
    invalid=keys;invalid.push_back({5000,0,0,0});require(!history.restore(invalid),"Oversize history admitted");
    FrameCheckpoint state;state.session.execution.initialized=true;state.session.scene.maze.destroyed_walls=history;
    const SaveAssetIdentity identity{};const auto encoded=encode_checkpoint(state,identity);
    FrameCheckpoint decoded;std::string error;
    require(decode_checkpoint(encoded,identity,decoded,error) && decoded.session.scene.maze.destroyed_walls.edges()==keys &&
        encoded.size()<maximum_native_save_bytes,"Maximum wall progress did not fit portable save");
}
void run(const std::string& assets,const std::string& fixture,const std::filesystem::path& output) {
    std::filesystem::create_directories(output);
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    auto scenes=test::captured_checkpoints(fixture,image);
    const FrameCheckpoint *intact=nullptr,*north_intact=nullptr,*blasted=nullptr;
    for(const auto& scene:scenes)if(scene.name.find("falling trap wall")!=std::string::npos) {
        if(scene.name.find("hole blasted")!=std::string::npos)blasted=&scene.checkpoint;
        else if(scene.name.find("Facing West")!=std::string::npos)intact=&scene.checkpoint;
        else if(scene.name.find("Facing North")!=std::string::npos)north_intact=&scene.checkpoint;
    }
    require(intact && north_intact && blasted,"Missing annotated west wall / north intact-and-blasted pair");
    std::cout<<"Intact fixture pose "<<unsigned(intact->session.scene.maze.grid_x)<<','<<unsigned(intact->session.scene.maze.grid_y)
        <<','<<unsigned(intact->session.scene.maze.facing)<<'\n';
    auto game=std::make_unique<FrameRuntime>(image);require(game->restore(*blasted),"Cannot adopt blasted wall");
    require(maze(*game).destroyed_walls.edges().empty(),"Captured storage guessed wall history");
    step(*game);require(maze(*game).destroyed_walls.edges().size()==1,"Visible old-save breach was not learned");
    require(game->restore(*intact),"Cannot adopt intact wall");
    require(maze(*game).destroyed_walls.edges().empty(),"Earlier restore inherited future wall history");
    step(*game);
    const unsigned x=maze(*game).grid_x,y=maze(*game).grid_y,facing=maze(*game).facing;
    constexpr int dx[]{0,1,0,-1},dy[]{-1,0,1,0};
    const unsigned ahead_x=static_cast<unsigned>(int(x)+dx[facing]),ahead_y=static_cast<unsigned>(int(y)+dy[facing]);
    const auto right=[&](unsigned turns){return (facing+turns)&3;};
    const auto charges=maze(*game).remaining_grenade_charges;
    {
        std::vector<std::uint8_t> initial;std::string error;
        require(game->export_save(initial,error),"Cannot export intact wall save");
        std::ofstream file(output/"intact.g13s",std::ios::binary);file.write(reinterpret_cast<const char*>(initial.data()),initial.size());
        require(bool(file),"Cannot write intact wall save");
    }
    screenshot(output/"intact.ppm",*game);
    step(*game,1); // Original contextual A action throws the maze grenade.
    for(unsigned i=0;i<600 && (!wall(*game) || wall(*game)->stage!=7 || maze(*game).animation_busy);++i)step(*game);
    require(wall(*game) && wall(*game)->stage==7 && !(wall(*game)->movement_block_flags&0x80),"Real grenade did not breach wall");
    settled(*game,x,y,facing);
    require(charges>0 && maze(*game).remaining_grenade_charges==charges-1 && maze(*game).destroyed_walls.edges().size()==1,"Completed breach lost history or spent wrong charges");
    screenshot(output/"destroyed.ppm",*game);
    std::string error;std::vector<std::uint8_t> save;require(game->export_save(save,error),"Cannot export destroyed wall save");
    std::ofstream file(output/"destroyed.g13s",std::ios::binary);file.write(reinterpret_cast<const char*>(save.data()),save.size());file.close();
    const auto after_destruction=*game->checkpoint();
    step(*game,0x10);settled(*game,ahead_x,ahead_y,facing); // Cross the original edge.
    turn(*game,right(1));turn(*game,right(2)); // Look back from its opposite side.
    require(wall(*game) && wall(*game)->stage==7 && !(wall(*game)->movement_block_flags&0x80),"Opposite approach did not recreate a passable breached slab");
    screenshot(output/"opposite.ppm",*game);
    step(*game,0x10);settled(*game,x,y,right(2)); // Cross back through the same hole.
    turn(*game,right(3));turn(*game,facing);
    require(wall(*game) && wall(*game)->stage==7 && maze(*game).remaining_grenade_charges==charges-1 &&
        maze(*game).destroyed_walls.edges().size()==1,"Backtracking restored a blocker or spent another grenade");
    screenshot(output/"revisited.ppm",*game);
    game->configure_remember_maze_walls(false);step(*game);
    require(wall(*game)->stage==7,"Disabling memory reconstructed the already open current wall");
    turn(*game,right(1));turn(*game,right(2));turn(*game,right(3));turn(*game,facing);
    require(wall(*game) && wall(*game)->stage<4 && (wall(*game)->movement_block_flags&0x80),"Off did not restore original revisit behavior");
    require(maze(*game).destroyed_walls.edges().size()==1,"Off erased recorded progress");
    game->configure_remember_maze_walls(true);step(*game);settled(*game,x,y,facing);
    require(wall(*game)->stage==7 && maze(*game).remaining_grenade_charges==charges-1,"Re-enabling memory did not restore existing breach");
    auto resumed=std::make_unique<FrameRuntime>(image);require(resumed->import_save(save,error),"Cannot load destroyed wall file");
    auto uninterrupted=std::make_unique<FrameRuntime>(image);require(uninterrupted->restore(after_destruction),"Cannot restore wall checkpoint");
    TileFrame tiles;resumed->set_tile_output(&tiles,false);
    for(unsigned i=0;i<128;++i) {
        const auto input=static_cast<std::uint8_t>((i%32)==0 ? 0x80 : 0);
        step(*uninterrupted,input);step(*resumed,input);
        std::vector<std::uint8_t> a,b;
        require(uninterrupted->export_save(a,error) && resumed->export_save(b,error) && a==b &&
            uninterrupted->display().pcm()==resumed->display().pcm(),"Wall save/load changed continuation");
        test::verify_tiles(tiles,image->character_data(),uninterrupted->display().pixels());
    }
    require(game->restore(*intact),"Cannot reset challenge fixture");game->configure_remember_maze_walls(false);
    auto rules=game->gameplay_rules();rules.challenge=true;require(game->configure_gameplay_rules(rules),"Cannot enable challenge policy");
    require(game->restore(*blasted),"Cannot adopt challenge breach");step(*game);
    require(!game->remember_maze_walls() && maze(*game).destroyed_walls.edges().size()==1,"Challenge did not force wall memory independently of preference");
    game->reset();require(maze(*game).destroyed_walls.edges().empty() && !game->remember_maze_walls(),"Reset kept run history or changed preference");
    // Exercise the other edge axis using the separately annotated north pair.
    auto north=std::make_unique<FrameRuntime>(image);require(north->restore(*north_intact),"Cannot adopt north wall");step(*north);
    const auto nx=maze(*north).grid_x,ny=maze(*north).grid_y;
    require(maze(*north).facing==0 && nx==blasted->session.scene.maze.grid_x && ny==blasted->session.scene.maze.grid_y,
        "North intact/blasted annotations no longer describe the same edge");
    const auto north_charges=maze(*north).remaining_grenade_charges;step(*north,1);
    for(unsigned i=0;i<600 && (!wall(*north) || wall(*north)->stage!=7);++i)step(*north);
    settled(*north,nx,ny,0);require(wall(*north) && wall(*north)->stage==7 &&
        maze(*north).remaining_grenade_charges==north_charges-1,"North grenade did not produce a remembered breach");
    step(*north,0x10);settled(*north,nx,ny-1,0);turn(*north,1);turn(*north,2);
    require(wall(*north) && wall(*north)->stage==7 && !(wall(*north)->movement_block_flags&0x80),"Opposite south approach lost north breach");
    screenshot(output/"north-opposite.ppm",*north);
    step(*north,0x10);settled(*north,nx,ny,2);
    std::cout<<"Native maze walls: real grenade, opposite crossing, backtracking, Off/On, challenge and file/GPU replay passed\n";
}
void console_saves(const std::string& assets,const std::filesystem::path& folder) {
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    unsigned files=0;
    for(const auto& entry:std::filesystem::directory_iterator(folder))if(entry.path().extension()==".g13s") {
        auto game=std::make_unique<FrameRuntime>(image);const auto bytes=load(entry.path().string());std::string error;
        require(game->import_save(bytes,error),"Cannot import console save: "+error);
        std::vector<std::uint8_t> encoded;require(game->export_save(encoded,error) && test::checkpoint_version(encoded,bytes[8])==bytes,"SH-4 save changed on Windows roundtrip/migration");
        const auto count=maze(*game).destroyed_walls.edges().size();
        for(unsigned i=0;i<16;++i)step(*game);
        require(maze(*game).destroyed_walls.edges().size()>=count,"Imported console save lost wall progress");
        ++files;
    }
    require(files>0,"No extracted console saves");std::cout<<"Console V4 files roundtripped and advanced on Windows: "<<files<<'\n';
}
}
int main(int argc,char** argv){try{require(argc==4 || argc==5,"Expected assets, captured storage, output and optional console-save directory");model();run(argv[1],argv[2],argv[3]);if(argc==5)console_saves(argv[1],argv[4]);}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
