#include "maze_survey.hpp"
#include "maze_enemy_view.hpp"
#include "capture_fixture.hpp"
#include "checkpoint_codec.hpp"
#include "checkpoint_test_formats.hpp"
#include <filesystem>
#include <iostream>

using namespace golgo13::decomp;
using namespace golgo13::native;
using namespace golgo::host;
namespace {
void require(bool value,const std::string& message) {if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream input(path,std::ios::binary);require(bool(input),"Missing survey assets");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
MazeRoomState pose(const NativeCartridgeImage& image,unsigned selector) {
    const auto& bytes=image.program_data();const unsigned base=4*16384+0x11cb+4*selector;
    MazeRoomState state;state.selector=static_cast<std::uint8_t>(selector);
    state.map_address=static_cast<std::uint16_t>(bytes[base]|bytes[base+1]<<8);
    state.width=bytes[base+2];state.height=bytes[base+3];state.frame_state=8;
    return state;
}
void model(const std::shared_ptr<const NativeCartridgeImage>& image,
    const std::shared_ptr<const MazeLayoutCatalog>& catalog) {
    MazeSurvey survey(catalog);
    require(!survey.map().available() && survey.map().floors().empty(),"New survey revealed a floor");
    for(unsigned selector=0;selector<18;++selector) {
        auto state=pose(*image,selector);
        const auto sample=catalog->sample(true,state);
        require(sample.active && sample.floor==state.map_address && sample.width==state.width &&
            sample.height==state.height && sample.features_valid && sample.movement_valid,"Descriptor sample mismatch");
        const auto expected=image->program_data()[4*16384+state.map_address-0x8000];
        require(sample.geometry==expected,"Decoded cell differs from stock layout");
        for(unsigned facing=0;facing<4;++facing) {
            state.facing=static_cast<std::uint8_t>(facing);state.active_object_count=1;
            auto& object=state.objects[0];object={};object.type=0x43;object.movement_block_flags=0x80;
            const auto intact=catalog->sample(true,state);
            require(maze_edge(intact.geometry,facing)==1 && intact.features==(MazeTrap|MazeClosedWall),"Drop wall missing");
            object.type=0xc3;object.movement_block_flags=0;
            const auto breached=catalog->sample(true,state);
            require(maze_edge(breached.geometry,facing)==0 && !breached.features,"Breach remains blocked on map");
            require((breached.geometry&~(3u<<(2*facing)))==(expected&~(3u<<(2*facing))),"Breach changed another edge");
            object.type=0x81;require(catalog->sample(true,state).features==MazeEnemy,"Enemy flags lost type identity");
            for(unsigned kind:{6u,7u,8u,9u,10u,11u,12u,13u})for(unsigned flags:{0u,64u,128u,192u}){
                object.type=static_cast<std::uint8_t>(kind|flags);
                const unsigned offset=kind==6 || kind==10 ? 0 : kind==7 || kind==11 ? 2 : kind==8 || kind==12 ? 1 : 3;
                const auto enemy=catalog->sample(true,state);
                require(enemy.enemy_directions_valid && enemy.enemy_directions==(1u<<((facing+offset)&3)) &&
                    enemy.features==(offset==0 ? MazeEnemy : 0),"Directional enemy was misplaced or marked as a trap");
            }
            object.type=0x45;require(catalog->sample(true,state).features==MazeTrap,"Fall trap missing");
            state.frame_state=0x0a;
            require(!catalog->sample(true,state).features_valid && !catalog->sample(true,state).features,
                "Turning view attributed stale objects to its new facing");
            state.frame_state=0x10;require(catalog->sample(true,state).features_valid,"Alternate input view rejected");
            state.frame_state=8;
        }
        state.active_object_count=0;state.facing=0;
        require(!catalog->sample(false,state).active,"Non-maze route exposed retained maze state");
        const auto invalid=[&](const MazeRoomState& candidate) {require(!catalog->sample(true,candidate).active,"Invalid pose admitted");};
        auto bad=state;bad.selector=18;invalid(bad);bad=state;bad.map_address^=1;invalid(bad);
        bad=state;++bad.width;invalid(bad);bad=state;bad.grid_x=state.width;invalid(bad);
        bad=state;bad.grid_y=state.height;invalid(bad);bad=state;bad.facing=4;invalid(bad);
        bad=state;bad.active_object_count=16;invalid(bad);
        survey.observe(true,state);
    }
    require(catalog->accepts(survey.map()),"Survey produced foreign layouts");
    auto state=pose(*image,0);survey.reset();survey.observe(true,state);
    const auto* stable=&survey.map();
    for(unsigned i=0;i<10000;++i)require(!survey.observe(true,state) && &survey.map()==stable,"Idle survey copied progress");
    auto older=survey;const auto old_bytes=older.serialize();
    state.facing=1;require(survey.observe(true,state) && &survey.map()!=stable,"Changed view failed to detach");
    require(older.serialize()==old_bytes,"Future observation mutated a retained checkpoint");
    const auto saved=survey.serialize();MazeSurvey restored(catalog);
    require(restored.restore(saved.data(),saved.size()) && restored.serialize()==saved,"Map bytes did not roundtrip");
    if(state.width>1) {
        auto continuous=survey,resumed=restored;state.grid_x=1;
        continuous.observe(true,state);resumed.observe(true,state);
        require(continuous.serialize()==resumed.serialize(),"First movement after native survey restore changed exploration");
        state.grid_x=0;
    }
    auto corrupt=saved;corrupt[5]=0;corrupt[6]=0;
    require(!restored.restore(corrupt.data(),corrupt.size()) && restored.serialize()==saved,"Bad active floor mutated map");
    corrupt=saved;corrupt[11]=0;corrupt[12]=0;
    require(!restored.restore(corrupt.data(),corrupt.size()) && restored.serialize()==saved,"Foreign floor admitted");
    require(!restored.restore(saved.data(),saved.size()-1) && !restored.restore(nullptr,0),"Truncated survey admitted");
    corrupt.assign(40000,0);require(!restored.restore(corrupt.data(),corrupt.size()),"Oversize survey admitted");
    require(restored.observe(false,state) && !restored.map().available() && !restored.map().floors().empty(),"Leaving maze erased history");
    restored.observe(true,state);require(restored.map().available(),"Returning to maze lost history");
    restored.reset();require(restored.map().floors().empty() && !restored.map().available(),"New run retained exploration");
    auto invalid_program=image->program_data();invalid_program[4*16384+0x11cd]=17;
    bool rejected=false;try {NativeCartridgeImage invalid(invalid_program,image->character_data());MazeLayoutCatalog bad(invalid);}
    catch(const std::invalid_argument&){rejected=true;}
    require(rejected,"Invalid immutable layout descriptor admitted");
}
// Independent oracle at the migration boundary: compare typed sampling with
// the RAM fields of the supplied annotated storage, without linking an emulator.
void enemy_rotations(const std::shared_ptr<const NativeCartridgeImage>& image,const std::shared_ptr<const MazeLayoutCatalog>& catalog){
    const auto& program=image->program_data();unsigned checked=0;
    for(unsigned type=6;type<=13;++type)for(unsigned motion=1;motion<=3;++motion){
        const auto before=maze_enemy_view(static_cast<std::uint8_t>(type));
        const auto replacement=program.at(65536+0xb69+4*type+motion);
        const auto after=maze_enemy_view(replacement);
        const unsigned player_rotation=motion==1 ? 3 : motion==2 ? 1 : 2;
        require(before && after && (player_rotation+static_cast<unsigned>(*after))%4==static_cast<unsigned>(*before),
            "Enemy direction disagrees with original reorientation table");++checked;
    }
    auto state=pose(*image,11);state.grid_x=7;state.grid_y=1;state.active_object_count=1;state.facing=2;
    state.objects[0].type=0xca;MazeSurvey survey(catalog);require(survey.observe(true,state),"Cannot observe visible opponent");
    state.objects[0].type=0x4b;require(survey.observe(true,state),"Rear opponent did not invalidate observation cache");
    const auto& cell=survey.map().current_floor()->cells[15];
    require(cell.features[0]==MazeEnemy && cell.features[2]==0 && !(cell.features[0]&MazeTrap),"Departed opponent left a stale front/trap marker");
    state.facing=0;state.objects[0].type=0xca;survey.observe(true,state);
    require(survey.map().current_floor()->cells[15].features[0]==MazeEnemy,"Turning changed opponent world direction");
    state.active_object_count=0;survey.observe(true,state);
    for(const auto feature:survey.map().current_floor()->cells[15].features)require(!(feature&MazeEnemy),"Removed opponent left a marker");
    unsigned explored=0;for(const auto& c:survey.map().current_floor()->cells)explored+=c.explored;
    require(explored==1,"Enemy direction revealed another maze cell");
    const auto bytes=survey.map().serialize();MazeMap restored;
    require(restored.restore(bytes.data(),bytes.size()) && restored.serialize()==bytes,"Directional markers changed portable map format");
    std::cout<<checked<<" original enemy rotations and live front/rear/removal map observations passed\n";
}
void captured(const std::shared_ptr<const NativeCartridgeImage>& image,
    const std::shared_ptr<const MazeLayoutCatalog>& catalog,const std::string& fixture,
    const std::filesystem::path& output) {
    unsigned mazes=0,other=0,updates=0;std::filesystem::create_directories(output);
    for(const auto& captured:test::captured_checkpoints(fixture,image)) {
        const auto& ram=captured.checkpoint.memory.cpu_ram;
        const bool active=ram[0xfb]==4 && ram[0x14]==0x20;
        const auto& state=captured.checkpoint.session.scene.maze;
        const auto sample=catalog->sample(active,state);
        if(!active){require(!sample.active,"Retained state exposed a map outside maze mode");++other;continue;}
        ++mazes;
        require(sample.active && sample.floor==(ram[0x514]|ram[0x515]<<8) && sample.width==ram[0x516] &&
            sample.height==ram[0x517] && sample.x==ram[0x518] && sample.y==ram[0x519] && sample.facing==ram[0x51a],
            "Annotated pose mismatch: "+captured.name);
        require(sample.features_valid==(ram[0x500]==8 || ram[0x500]==0x10),"Annotated view ownership mismatch");
        MazeSurvey survey(catalog);survey.observe(true,state);
        auto game=std::make_unique<FrameRuntime>(image);require(game->restore(captured.checkpoint),"Capture restore rejected");
        for(unsigned i=0;i<128;++i) {
            const auto result=game->update(0);require(result.status==NativeStepStatus::Advanced,"Captured maze route stopped");
            survey.observe(result.route==4 && result.phase==0x20,game->session().scene().maze().state());++updates;
        }
        const auto bytes=survey.serialize();MazeSurvey replay(catalog);
        require(replay.restore(bytes.data(),bytes.size()) && replay.serialize()==bytes,"Live native survey roundtrip changed progress");
        std::array<std::uint32_t,256*240> pixels;pixels.fill(0xff0d1822);
        paint_maze_map(survey.map(),pixels.data(),256,240,8,8,240,224);
        const auto path=output/(std::to_string(mazes)+".ppm");std::ofstream picture(path,std::ios::binary);
        picture<<"P6\n256 240\n255\n";
        for(auto color:pixels){picture.put(static_cast<char>(color>>16));picture.put(static_cast<char>(color>>8));picture.put(static_cast<char>(color));}
        require(bool(picture),"Survey image write failed");
    }
    require(mazes>=7 && other>=10,"Annotated route coverage unexpectedly shrank");
    std::cout<<"Typed native survey: "<<mazes<<" maze contexts, "<<other<<" other contexts, "<<updates<<" native updates\n";
}
unsigned explored(const MazeMap& map) {
    unsigned count=0;for(const auto& floor:map.floors())for(const auto& cell:floor.cells)count+=cell.explored;
    return count;
}
void integration(const std::shared_ptr<const NativeCartridgeImage>& image,
    const std::string& fixture,const std::filesystem::path& output) {
    auto game=std::make_unique<FrameRuntime>(image);
    const auto scenes=test::captured_checkpoints(fixture,image);const FrameCheckpoint* intact=nullptr;
    for(const auto& scene:scenes)if(scene.name.find("falling trap wall")!=std::string::npos &&
        scene.name.find("Facing West")!=std::string::npos)intact=&scene.checkpoint;
    require(intact && game->restore(*intact),"Missing intact west-wall scene");
    const auto step=[&](std::uint8_t input=0) {require(game->update(input).status==NativeStepStatus::Advanced,"Survey route stopped");};
    const auto settled=[&](unsigned x,unsigned y,unsigned facing) {
        for(unsigned i=0;i<512;++i) {
            step();const auto& state=game->session().scene().maze().state();
            if(state.frame_state==8 && state.grid_x==x && state.grid_y==y && state.facing==facing && !state.animation_busy){step();return;}
        }
        throw std::runtime_error("Survey movement did not settle");
    };
    step();
    require(game->maze_map().available() && explored(game->maze_map())==1,"Native frame runtime did not own exploration");
    const auto before=*game->checkpoint();const auto before_map=game->maze_map().serialize();
    std::string error;std::vector<std::uint8_t> initial;
    require(game->export_save(initial,error),"Cannot save initial map");
    std::ofstream first(output/"intact.g13s",std::ios::binary);
    first.write(reinterpret_cast<const char*>(initial.data()),initial.size());require(bool(first),"Cannot write initial maze file");
    const auto x=before.session.scene.maze.grid_x,y=before.session.scene.maze.grid_y;
    settled(x,y,3);step(1);
    bool breached=false;
    for(unsigned i=0;i<600 && !breached;++i) {
        step();const auto& state=game->session().scene().maze().state();
        for(unsigned slot=0;slot<state.active_object_count;++slot)if((state.objects[slot].type&63)==3 &&
            state.objects[slot].stage==7)breached=true;
    }
    require(breached,"Survey route could not open wall");settled(x,y,3);
    step(0x10);settled(x-1,y,3);
    require(explored(game->maze_map())==2,"Crossing did not discover adjacent cell");
    step(0x80);settled(x-1,y,0);step(0x80);settled(x-1,y,1);
    step(0x10);settled(x,y,1);
    require(explored(game->maze_map())==2,"Backtracking changed discovery count");
    require(before.maze_exploration && before.maze_exploration->serialize()==before_map &&
        explored(*before.maze_exploration)==1,"Live exploration mutated older checkpoint");
    std::vector<std::uint8_t> save;require(game->export_save(save,error) && save[8]==6,"Exploration save is not V6");
    std::ofstream file(output/"explored.g13s",std::ios::binary);
    file.write(reinterpret_cast<const char*>(save.data()),save.size());require(bool(file),"Cannot write exploration fixture");
    auto replay=std::make_unique<FrameRuntime>(image);TileFrame tiles;replay->set_tile_output(&tiles,false);
    require(replay->import_save(save,error) && replay->maze_map().serialize()==game->maze_map().serialize(),"Map lost across native file/GPU restore");
    for(unsigned i=0;i<128;++i) {
        step();require(replay->update(0).status==NativeStepStatus::Advanced,"Map replay stopped");
        std::vector<std::uint8_t> a,b;
        require(game->export_save(a,error) && replay->export_save(b,error) && a==b &&
            game->display().pcm()==replay->display().pcm(),"File restore changed native map/game/PCM continuation");
    }
    const auto baseline=*game->checkpoint();std::vector<std::uint8_t> baseline_file;
    require(game->export_save(baseline_file,error),"Cannot capture map rejection baseline");
    auto invalid=baseline;auto foreign=std::make_shared<MazeMap>();foreign->observe({true,true,1,1,1,0,0,0,0,0});
    invalid.maze_exploration=foreign;require(!game->restore(invalid),"Foreign checkpoint map admitted");
    require(!game->import_save(encode_checkpoint(invalid,image->identity()),error),"Foreign map admitted through native file codec");
    invalid=baseline;invalid.session.scene.maze.grid_x^=1;require(!game->restore(invalid),"Map/scene pose mismatch admitted");
    require(!game->import_save(encode_checkpoint(invalid,image->identity()),error),"Mismatched map pose admitted through native file codec");
    invalid=baseline;invalid.session.scene.maze.width=1;require(!game->restore(invalid),"Map/scene dimension mismatch admitted");
    std::vector<std::uint8_t> after;require(game->export_save(after,error) && after==baseline_file,"Rejected map restore mutated game");
    require(game->restore(before) && game->maze_map().serialize()==before_map && explored(game->maze_map())==1,"Earlier checkpoint retained future discovery");
    // Strip both exploration extensions while preserving the frozen V4 prefix.
    const auto older=test::checkpoint_version(initial,4);
    require(game->import_save(older,error) && game->maze_map().floors().empty(),"V4 load retained future discovery");
    step();require(explored(game->maze_map())==1,"Old save did not begin fresh exploration at its pose");
    require(game->start_act(0,error) && game->maze_map().floors().empty(),"New act run retained exploration");
    game->reset();require(game->maze_map().floors().empty(),"Reset retained exploration");
    std::cout<<"Native exploration: real breach/cross/backtrack, earlier checkpoint, V6 file/GPU/PCM replay, V4 migration and transactional rejection passed\n";
}
void console_files(const std::shared_ptr<const NativeCartridgeImage>& image,const std::filesystem::path& directory) {
    unsigned files=0;
    for(const auto& entry:std::filesystem::directory_iterator(directory))if(entry.path().extension()==".g13s") {
        auto game=std::make_unique<FrameRuntime>(image);const auto bytes=load(entry.path().string());std::string error;
        require(game->import_save(bytes,error),"Cannot read SH4 exploration save: "+error);
        const auto count=explored(game->maze_map());
        std::vector<std::uint8_t> canonical;require(game->export_save(canonical,error),"Cannot re-export SH4 exploration save");
        if(bytes[8]>=5)require(test::checkpoint_version(canonical,bytes[8])==bytes && count==2,"SH4 exploration changed on Windows roundtrip/migration");
        else require(!count && game->maze_map().floors().empty(),"Older SH4 file retained future exploration");
        for(unsigned i=0;i<16;++i)require(game->update(0).status==NativeStepStatus::Advanced,"Imported SH4 exploration stopped");
        require(explored(game->maze_map())>=count,"Imported SH4 file lost discovery");++files;
    }
    require(files==2,"Expected controlled two-generation console saves");
    std::cout<<"SH4 exploration files imported, V5 byte-exact roundtripped, and advanced on Windows: "<<files<<'\n';
}
}
int main(int argc,char** argv) {try {
    require(argc==4 || argc==5,"Expected assets, captured storage, image directory and optional console-save directory");
    const std::string assets=argv[1];
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    auto catalog=std::make_shared<const MazeLayoutCatalog>(*image);
    model(image,catalog);enemy_rotations(image,catalog);captured(image,catalog,argv[2],argv[3]);integration(image,argv[2],argv[3]);
    if(argc==5)console_files(image,argv[4]);
    std::cout<<"Layout validation, dynamic walls, stable ownership, checkpoint isolation and portable survey persistence passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
