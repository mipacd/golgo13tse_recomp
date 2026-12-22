#include "test_route_input.hpp"
#include "overworld_survey.hpp"
#include "capture_fixture.hpp"
#include "checkpoint_codec.hpp"
#include "checkpoint_test_formats.hpp"
#include "input_menu.hpp"
#include <filesystem>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
using namespace golgo::host;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::string& path){std::ifstream input(path,std::ios::binary);require(bool(input),"Missing overworld fixture: "+path);return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};}
SceneSnapshot pose(const NativeCartridgeImage& image,unsigned room,unsigned world_x=0,unsigned bank=0) {
    SceneSnapshot scene;scene.opening.prg_bank_shadow=static_cast<std::uint8_t>(bank);
    scene.phase_state.phase=static_cast<GameplayPhase>(3+(image.program_data()[9+6*room+2]>>4));
    scene.room.active_room=static_cast<std::uint8_t>(room);scene.room.coarse_scroll=static_cast<std::uint8_t>(world_x/256);
    scene.room.fine_scroll=static_cast<std::uint8_t>(world_x);return scene;
}
void metadata(const std::shared_ptr<const NativeCartridgeImage>& image,const std::shared_ptr<const OverworldLayoutCatalog>& layouts) {
    OverworldSurvey survey(layouts);SceneController scene;
    const auto observe=[&](const SceneSnapshot& state){scene.restore(state);survey.observe(scene);};
    observe(pose(*image,1,2000));observe(pose(*image,2,48));
    require(survey.map().find(2)->x==8 && survey.map().find(2)->y==0,"ROM right exit did not append the second Act 1 corridor");
    observe(pose(*image,2,1800));observe(pose(*image,6));
    require(survey.map().find(6)->compact && survey.map().find(6)->cells==1 && survey.map().find(6)->x==15 &&
        survey.map().find(6)->y==-1,"ROM Up gate did not place scene above its entrance");
    observe(pose(*image,2,1800));require(survey.map().connections().size()==2 && survey.map().find(2)->y==0,"Compact exit did not use reciprocal door direction");
    const auto older=survey.snapshot();const auto bytes=older->serialize();const auto* storage=survey.map().rooms().data();
    for(unsigned i=0;i<1000;++i)observe(pose(*image,2,1600+i%256));
    require(survey.map().rooms().data()==storage && older->serialize()==bytes,"Ordinary movement copied topology or mutated older snapshot");
    observe(pose(*image,2,1800));const auto stable=survey.snapshot();
    for(unsigned i=0;i<10000;++i)survey.observe(scene);
    require(survey.snapshot()==stable,"Idle observations replaced cached immutable graph");
    const auto a=layouts->sample(pose(*image,0x3c)),b=layouts->sample(pose(*image,0x4d));
    const auto c=layouts->sample(pose(*image,0x4c)),d=layouts->sample(pose(*image,0x4e));
    require(a.area==b.area && c.area==d.area && a.area!=c.area,"Reused layouts were not identified by complete parameter streams");
    require(layouts->sample(pose(*image,4)).area!=layouts->sample(pose(*image,5)).area,"Distinct compact scenes merged by artwork");
    survey.reset();observe(pose(*image,0x3c,320));
    auto maze=pose(*image,11);maze.opening.prg_bank_shadow=4;maze.phase_state.phase=GameplayPhase::BankFourHandoff;observe(maze);
    require(!survey.map().available(),"Maze exposed overworld overlay");
    const auto portal=survey.snapshot();OverworldSurvey resumed(layouts);
    require(resumed.restore_snapshot(portal) && resumed.matches_context(maze),"Pending maze link did not restore");
    scene.restore(pose(*image,0x4d,600));resumed.observe(scene);
    require(resumed.map().rooms().size()==1 && resumed.map().connections().size()==1 && resumed.map().connections()[0].maze &&
        resumed.map().find(a.area)->room==0x4d,"Alias/maze roundtrip lost discoveries or its portal");
    auto flight=pose(*image,1);flight.phase_state.phase=GameplayPhase::RoomCode1;
    require(layouts->sample(flight).mode==MapMode::Hidden,"Aerial stage exposed map");
    flight.opening.prg_bank_shadow=5;flight.room.active_room=9;
    require(layouts->sample(flight).mode==MapMode::Assassination && layouts->sample(flight).area==88,"Assassination namespace differs from flight");
    auto pan=pose(*image,1);pan.opening.prg_bank_shadow=2;
    require(layouts->sample(pan).mode==MapMode::Hidden,"Pan/zoom exposed map");
    auto dialogue=pose(*image,1,500,3);dialogue.encounter.route=BankThreeRoute::Encounter;dialogue.encounter.return_prg_bank=0;
    require(layouts->sample(dialogue).mode==MapMode::Ground,"Ground dialogue lost its overworld context");
    dialogue.encounter.return_prg_bank=2;require(layouts->sample(dialogue).mode==MapMode::Hidden,"Unrelated dialogue reused ground context");
    auto foreign=std::make_shared<OverworldMap>();foreign->observe({MapMode::Ground,150,1,2048,10});
    const auto baseline=resumed.snapshot();require(!resumed.restore_snapshot(foreign) && resumed.snapshot()==baseline,"Foreign graph restore was not transactional");
    std::cout<<"Native overworld metadata: right/up/reciprocal doors, aliases, compact rooms, dialogue and maze portals passed\n";
}
void presentation(const std::shared_ptr<const NativeCartridgeImage>& image,const std::shared_ptr<const OverworldLayoutCatalog>& layouts) {
    struct Host final : NativeMenuHost {
        OverworldSurvey::Snapshot state;bool challenge=false;
        bool keyboard_available() const override{return true;}
        std::string binding_name(InputBinding) const override{return "CONTROL";}
        bool save_input(const InputProfile&,std::string&) override{return true;}
        void request_quit() override{}
        bool overworld_map_available() const override{return true;}
        OverworldSurvey::Snapshot overworld_map_state() const override{return state;}
        bool challenge_active() const override{return challenge;}
    } host;
    auto map=std::make_shared<OverworldMap>();
    map->observe({MapMode::Ground,1,1,2048,2000});map->observe({MapMode::Ground,2,2,2048,48,MapDirection::Right});host.state=map;
    const auto immutable=map->serialize();InputProfile input;input.keys[0]={BindingKind::Key,1};input.keys[8]={BindingKind::Key,18};input.keys[10]={BindingKind::Key,10};
    NativeInputMenu menu(host,input);PhysicalInput physical;
    const auto poll=[&](bool map_button=false,unsigned navigation=0){physical.keys[10]=map_button;return menu.sample(physical,navigation);};
    poll();poll(true);poll();require(menu.overworld_map_open() && menu.paused(),"Overworld map did not open through dedicated binding");
    std::array<std::uint32_t,256*240> initial,shifted,centered;initial.fill(0);shifted.fill(0);centered.fill(0);
    menu.map_overlay().paint(initial);poll(false,NavRight);poll();menu.map_overlay().paint(shifted);
    require(initial!=shifted && map->serialize()==immutable,"Panning mutated exploration or failed to move the view");
    poll(false,NavAccept);poll();menu.map_overlay().paint(centered);require(centered==initial,"Recenter did not restore focused view");
    poll(false,NavBack);poll();require(!menu.paused(),"Overworld Back did not resume game");
    host.challenge=true;poll(true);poll();require(!menu.paused(),"Challenge exposed overworld map");host.challenge=false;
    NativeSettings settings;settings.input=input;settings.overworld_map=false;require(menu.restore_preferences(settings),"Cannot restore overworld Off");
    poll();poll(true);poll();require(!menu.paused(),"Overworld Off preference ignored");
    std::array<bool,158> seen{};unsigned total_cells=0;auto all=std::make_shared<OverworldMap>();
    const auto add=[&](const MapObservation& sample) {
        if(sample.mode!=MapMode::Ground && sample.mode!=MapMode::Underwater && sample.mode!=MapMode::Scene && sample.mode!=MapMode::Assassination)return;
        if(seen[sample.area])return;seen[sample.area]=true;
        total_cells+=(sample.mode==MapMode::Scene || sample.mode==MapMode::Assassination) ? 1 : sample.width/256;all->observe(sample);
    };
    for(unsigned room=0;room<79;++room) {
        add(layouts->sample(pose(*image,room)));auto assassination=pose(*image,room,0,5);assassination.phase_state.phase=GameplayPhase::RoomCode1;
        add(layouts->sample(assassination));
    }
    require(layouts->accepts(*all),"Overlay inventory produced foreign areas");
    // At most three rectangles per visited cell, six per connection (including
    // portal markers), and a conservative 2,048 for glyphs/background/dot.
    const auto bound=3*total_cells+6*512+2048;
    require(bound<=MapOverlay::maximum_stock_rectangles,"Full stock overworld exceeds guarded hardware budget");
    MapOverlay overlay;overlay.update(all);
    for(const auto& rect:overlay.rectangles())require(rect.width && rect.height && rect.x+rect.width<=256 && rect.y+rect.height<=240,"Overworld primitive escaped panel");
    std::cout<<"Overworld pan/recenter, pause, policy and stock command bound="<<bound<<" / "<<MapOverlay::maximum_stock_rectangles<<" passed\n";
}
void captures(const std::shared_ptr<const NativeCartridgeImage>& image,const std::shared_ptr<const OverworldLayoutCatalog>& layouts,const std::string& path) {
    unsigned visible=0,hidden=0,mazes=0,steps=0;
    for(const auto& capture:test::captured_checkpoints(path,image)) {
        auto game=std::make_unique<FrameRuntime>(image);require(game->restore(capture.checkpoint),"Cannot adopt overworld annotation");
        for(unsigned tick=0;tick<128;++tick) {
            const auto result=game->update(0);require(result.status==NativeStepStatus::Advanced,"Overworld annotation stopped: "+capture.name);++steps;
            const auto sample=layouts->sample(game->session().scene());const auto& ram=game->memory().cpu_ram;
            if(sample.mode==MapMode::Ground || sample.mode==MapMode::Underwater)
                require(sample.player_x==ram[0x18]*256+ram[0x19]+ram[0x23b],"Named player/scroll owners differ from annotated boundary");
            if(sample.mode==MapMode::Ground || sample.mode==MapMode::Underwater || sample.mode==MapMode::Scene || sample.mode==MapMode::Assassination)
                require(game->overworld_map().available() && game->overworld_map().current_area()==sample.area,"Native runtime lost visible overworld context");
            else require(!game->overworld_map().available(),"Excluded mode exposed overworld map");
            if(!tick){if(sample.mode==MapMode::Maze)++mazes;else if(game->overworld_map().available())++visible;else ++hidden;}
        }
        std::vector<std::uint8_t> bytes;std::string error;require(game->export_save(bytes,error),"Cannot encode captured overworld");
        auto replay=std::make_unique<FrameRuntime>(image);TileFrame tiles;replay->set_tile_output(&tiles,false);
        require(replay->import_save(bytes,error),"Cannot restore captured overworld: "+error);
        for(unsigned tick=0;tick<16;++tick) {
            require(game->update(0).status==NativeStepStatus::Advanced && replay->update(0).status==NativeStepStatus::Advanced,"Overworld replay stopped");
            std::vector<std::uint8_t> a,b;require(game->export_save(a,error) && replay->export_save(b,error) && a==b &&
                game->display().pcm()==replay->display().pcm(),"V6 file/GPU continuation differs");
        }
    }
    require(visible>=7 && hidden>=2 && mazes==7,"Overworld annotation coverage shrank");
    std::cout<<"Overworld annotations: visible="<<visible<<" hidden="<<hidden<<" maze="<<mazes<<" native updates="<<steps<<"; all file/GPU/PCM replays passed\n";
}
void connected(const std::shared_ptr<const NativeCartridgeImage>& image,const std::filesystem::path& output) {
    auto game=std::make_unique<FrameRuntime>(image);game->reset();GameplayRules rules;
    rules.health=CounterProtection::Infinite;rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    require(game->configure_gameplay_rules(rules),"Cannot configure traversal rules");std::string error;
    require(game->start_act(0,error),"Cannot start Act 1");
    for(unsigned i=0;i<4000 && !game->overworld_map().available();++i) {
        const auto& scene=game->session().scene();
        const auto input=scene.opening().state().prg_bank_shadow==2 ? test::aim_pan_zoom(scene.pan_zoom().state(),i) : scene.opening().state().prg_bank_shadow==3 ?
            (!(i&7) ? ((scene.encounters().state().script_state&15)==3 ? 2 : 1) : 0) : 0x81;
        require(game->update(static_cast<std::uint8_t>(input)).status==NativeStepStatus::Advanced,"Act title/prologue did not reach gameplay");
    }
    const auto initial=*game->checkpoint();
    std::cout<<"Act 1 entry: phase="<<unsigned(game->session().scene().phase())<<" bank="<<unsigned(game->session().scene().opening().state().prg_bank_shadow)
        <<" room="<<unsigned(game->session().scene().rooms().state().active_room)<<" map_available="<<game->overworld_map().available()
        <<" map_rooms="<<game->overworld_map().rooms().size()<<" current="<<game->overworld_map().current_area()<<'\n';
    require(initial.overworld_exploration && initial.overworld_exploration->rooms().size()==1,"Act start did not reveal its first area");
    bool reached=false;unsigned updates=0,pan_updates=0,dialogue_updates=0;
    for(;updates<8192;++updates) {
        const auto& scene=game->session().scene();
        pan_updates+=scene.opening().state().prg_bank_shadow==2;
        dialogue_updates+=scene.opening().state().prg_bank_shadow==3;
        const auto input=scene.opening().state().prg_bank_shadow==2 ? test::aim_pan_zoom(scene.pan_zoom().state(),updates) : scene.opening().state().prg_bank_shadow==3 ?
            (!(updates&7) ? ((scene.encounters().state().script_state&15)==3 ? 2 : 1) : 0) :
            (0x80 | (updates%96<24 && updates%6<3 ? 1 : 0) | (updates%96>=48 && updates%96<68 ? 2 : 0));
        const auto result=game->update(static_cast<std::uint8_t>(input));
        require(result.status==NativeStepStatus::Advanced,"Connected Act 1 stopped at room "+std::to_string(result.room)+" phase "+std::to_string(result.phase));
        if(result.room==2 && game->overworld_map().available()){reached=true;break;}
    }
    if(!reached) {
        const auto& scene=game->session().scene();const auto& room=scene.rooms().state();const auto& sprite=scene.sprites().state().sprites[0];
        std::cout<<"Travel stalled: bank="<<unsigned(scene.opening().state().prg_bank_shadow)<<" phase="<<unsigned(scene.phase())
            <<" room="<<unsigned(room.active_room)<<" scroll="<<unsigned(room.coarse_scroll)<<','<<unsigned(room.fine_scroll)
            <<" player="<<unsigned(sprite.x)<<','<<unsigned(sprite.y)<<" pose="<<unsigned(scene.sprites().state().scene_selector)
            <<" step="<<unsigned(scene.sprites().state().scene_step)<<" jump="<<unsigned(scene.sprites().state().work_31)<<'\n';
    }
    require(reached,"Connected Act 1 did not reach its second corridor");
    require(pan_updates && dialogue_updates,"Connected route lost its pan/zoom or dialogue coverage");
    const auto& map=game->overworld_map();
    require(map.find(1) && map.find(2) && map.find(1)->discovered==255 && map.find(2)->x==8 && map.find(2)->y==0 &&
        map.connections().size()==1 && map.connections()[0].direction==MapDirection::Right,"Live room transition produced incorrect discovery/topology");
    require(initial.overworld_exploration->rooms().size()==1 && initial.overworld_exploration->find(1)->discovered==1,"Future travel mutated initial checkpoint");
    std::vector<std::uint8_t> bytes;require(game->export_save(bytes,error),"Cannot save connected exploration");
    std::filesystem::create_directories(output);std::ofstream file(output/"connected.g13s",std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());require(bool(file),"Cannot write connected overworld fixture");
    const auto current=*game->checkpoint();auto invalid=current;
    invalid.session.scene.room.fine_scroll^=1;require(!game->restore(invalid),"Map/scene position mismatch admitted");
    auto foreign=std::make_shared<OverworldMap>();foreign->observe({MapMode::Ground,150,1,2048,10});invalid=current;invalid.overworld_exploration=foreign;
    require(!game->import_save(encode_checkpoint(invalid,image->identity()),error),"Foreign graph admitted through file restore");
    std::vector<std::uint8_t> after;require(game->export_save(after,error) && after==bytes,"Rejected overworld restore mutated game");
    const auto older=test::checkpoint_version(bytes,5);
    require(game->import_save(older,error) && game->overworld_map().rooms().empty(),"V5 migration retained future exploration");
    require(game->update(0).status==NativeStepStatus::Advanced && game->overworld_map().rooms().size()==1 && game->overworld_map().find(2),"Legacy load did not seed its current area");
    require(game->restore(initial) && game->overworld_map().rooms().size()==1 && !game->overworld_map().find(2),"Initial restore retained future room");
    game->reset();require(game->overworld_map().rooms().empty(),"New run retained old overworld");
    std::cout<<"Connected Act 1 corridor 1 -> 2 after "<<updates+1<<" updates ("<<pan_updates<<" pan/zoom, "<<dialogue_updates
        <<" dialogue); all eight cells, right transition, earlier restore and V5 migration passed\n";
}
void console_files(const std::shared_ptr<const NativeCartridgeImage>& image,const std::filesystem::path& directory) {
    unsigned files=0;
    for(const auto& entry:std::filesystem::directory_iterator(directory))if(entry.path().extension()==".g13s") {
        auto game=std::make_unique<FrameRuntime>(image);const auto bytes=read(entry.path().string());std::string error;
        require(game->import_save(bytes,error),"Cannot import SH4 overworld file: "+error);
        const auto& map=game->overworld_map();
        require(map.available() && map.rooms().size()==2 && map.find(1) && map.find(2) && map.find(1)->discovered==255 &&
            map.connections().size()==1,"SH4 overworld lost discovered rooms or transition");
        std::vector<std::uint8_t> canonical;require(game->export_save(canonical,error) && canonical==bytes,"SH4 overworld changed on Windows roundtrip");
        for(unsigned i=0;i<16;++i)require(game->update(0).status==NativeStepStatus::Advanced,"SH4 overworld continuation stopped");
        ++files;
    }
    require(files==2,"Expected two controlled SH4 overworld generations");
    std::cout<<"SH4 V6 overworld saves: byte-exact Windows roundtrip and native continuation passed for "<<files<<" files\n";
}
}
int main(int argc,char** argv){try{
    require(argc==4 || argc==5,"Expected assets, captures, output directory and optional console-save directory");const std::string assets=argv[1];
    auto image=std::make_shared<const NativeCartridgeImage>(read(assets+"/prg.bin"),read(assets+"/chr.bin"));
    auto layouts=std::make_shared<const OverworldLayoutCatalog>(*image);metadata(image,layouts);presentation(image,layouts);captures(image,layouts,argv[2]);connected(image,argv[3]);
    if(argc==5)console_files(image,argv[4]);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

