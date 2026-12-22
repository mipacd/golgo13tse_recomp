#include "input_menu.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo::host;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::shared_ptr<const MazeMap> scene(bool active=true) {
    auto map=std::make_shared<MazeMap>();
    map->observe({true,true,1,2,1,0,0,1,0,0,true});
    if(!active)map->observe({});return map;
}
struct Host final : NativeMenuHost {
    std::shared_ptr<const MazeMap> state=scene();
    bool challenge=false,resumable=true;unsigned feedbacks=0,writes=0;
    NativeSettings saved;
    bool keyboard_available() const override{return true;}
    std::string binding_name(InputBinding) const override{return "CONTROL";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& settings,std::string&) override{saved=settings;++writes;return true;}
    void request_quit() override{}
    bool can_resume_game() const override{return resumable;}
    bool maze_map_available() const override{return true;}
    MazeSurvey::Snapshot maze_map_state() const override{return state;}
    bool challenge_active() const override{return challenge;}
    void feedback(const golgo13::decomp::GameplayEvents&) override{++feedbacks;}
};
InputProfile defaults() {
    InputProfile profile;profile.keys[0]={BindingKind::Key,1};profile.keys[8]={BindingKind::Key,18};
    profile.keys[9]={BindingKind::Key,9};profile.keys[10]={BindingKind::Key,10};return profile;
}
void controls() {
    Host host;NativeInputMenu menu(host,defaults());PhysicalInput physical;physical.connected=true;
    const auto sample=[&](bool map=false,bool fire=false,bool main=false,unsigned navigation=0) {
        physical.keys[10]=map;physical.keys[1]=fire;physical.keys[18]=main;
        return menu.sample(physical,navigation);
    };
    const auto map_press=[&](){sample();sample(true);sample();};
    const auto nav=[&](unsigned direction){sample(false,false,false,direction);sample();};
    sample();const auto held=sample(true,true);
    require(menu.map_open() && menu.paused() && !menu.view().open() && menu.game_buttons(held)==0,"Map failed to consume input/pause game");
    require(!menu.map_overlay().rectangles().empty(),"Map opened without presentation commands");
    for(unsigned i=0;i<100;++i)sample(true,true);
    require(menu.map_open(),"Held map button repeatedly toggled overlay");
    NativeFrameResult result;result.status=golgo13::decomp::NativeStepStatus::Advanced;
    for(unsigned i=0;i<600;++i)menu.completed_update(result);
    require(!host.feedbacks,"Paused map advanced game feedback/menu time");
    sample();auto input=sample(true,true);
    require(!menu.paused() && !menu.map_open() && menu.game_buttons(input)==0,"Closing map leaked a held shot");
    input=sample(false,true);require(menu.game_buttons(input)==0,"Held shot escaped release gate");
    sample();input=sample(false,true);require(menu.game_buttons(input)==1,"Fresh shot did not resume after map");sample();
    map_press();nav(NavBack);require(!menu.paused(),"Back did not close map");
    map_press();sample(false,false,true);sample();
    require(menu.view().open() && !menu.map_open(),"Menu key did not replace overlay with remaster menu");
    sample(true);sample();require(!menu.map_open(),"Map opened inside remaster menu");
    sample(false,false,true);sample();require(!menu.paused(),"Menu did not resume game");
    map_press();physical.focused=false;sample();
    require(menu.view().open() && !menu.map_open(),"Focus loss left map or game running");
    physical.focused=true;sample();sample(false,false,true);sample();
    map_press();physical.connected=false;sample();
    require(menu.view().open() && !menu.map_open(),"Disconnect did not replace map with recovery menu");
    physical.connected=true;sample();sample(false,false,true);sample();
    host.challenge=true;map_press();require(!menu.paused(),"Challenge mode exposed map");
    host.challenge=false;host.state=scene(false);map_press();require(!menu.paused(),"Retained inactive floor exposed map");
    host.state=scene();host.resumable=false;map_press();require(!menu.paused(),"Stopped game exposed map");host.resumable=true;
    map_press();host.challenge=true;sample();require(!menu.map_open(),"Challenge change left an open map");host.challenge=false;sample();
    NativeSettings settings;settings.input=defaults();settings.maze_map=MazeMapDisplay::Off;
    require(menu.restore_preferences(settings),"Map preferences rejected");map_press();require(!menu.paused(),"Off map preference ignored");
    settings.maze_map=MazeMapDisplay::Sidebar;require(menu.restore_preferences(settings),"Sidebar preference rejected");
    map_press();require(menu.map_open(),"Sidebar did not fall back to overlay at native aspect");nav(NavBack);
    sample(false,false,true);sample();for(unsigned i=0;i<8;++i)nav(NavDown);nav(NavAccept);
    bool maze=false,overworld=false;
    for(const auto& row:menu.view().rows()) {
        if(row.label=="MAZE MAP")maze=row.enabled;
        if(row.label=="OVERWORLD MAP OVERLAY")overworld=row.enabled;
    }
    require(maze && !overworld,"Maze capability enabled unavailable overworld map");
    nav(NavDown);nav(NavRight);
    require(host.writes==1 && host.saved.maze_map==MazeMapDisplay::Off,"Map menu edit did not persist exact mode");
    std::cout<<"Native map pause/input, focus/disconnect, challenge, mode fallback and capability checks passed\n";
}
void drawing(const std::string& assets,const std::filesystem::path& output) {
    std::ifstream input(assets+"/prg.bin",std::ios::binary);require(bool(input),"Missing stock map inventory");
    const std::vector<std::uint8_t> program{std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
    require(program.size()==131072,"Invalid map inventory asset");std::size_t maximum=0;
    MazeMapOverlay overlay;
    for(unsigned descriptor=0;descriptor<18;++descriptor) {
        const unsigned at=4*16384+0x11cb+4*descriptor,w=program[at+2],h=program[at+3];
        auto map=std::make_shared<MazeMap>();
        // Worst presentation load: stairs plus trap/enemy markers in every
        // observed direction, on every cell of each accepted stock layout.
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)for(unsigned facing=0;facing<4;++facing)
            map->observe({true,true,1,static_cast<std::uint8_t>(w),static_cast<std::uint8_t>(h),
                static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),static_cast<std::uint8_t>(facing),0xaa,MazeTrap|MazeEnemy,false});
        overlay.update(map);maximum=std::max(maximum,overlay.rectangles().size());
        require(overlay.rectangles().size()<=MazeMapOverlay::maximum_stock_rectangles,"Stock map exceeds hardware vertex budget");
        for(const auto& rect:overlay.rectangles())require(rect.width && rect.height && rect.x+rect.width<=256 &&
            rect.y+rect.height<=240 && (rect.color>>24)==255,"Map primitive escaped canvas");
        std::array<std::uint32_t,256*240> reference,pixels;reference.fill(0xff101a27);pixels.fill(0);
        paint_maze_map(*map,reference.data(),256,240,8,24,240,160);overlay.paint(pixels);
        for(unsigned y=24;y<184;++y)for(unsigned x=8;x<248;++x)
            require(reference[y*256+x]==pixels[y*256+x],"GPU command model changed shared map geometry");
        const auto* buffer=overlay.rectangles().data();const auto count=overlay.rectangles().size();
        for(unsigned i=0;i<100;++i)overlay.update(map);
        require(buffer==overlay.rectangles().data() && count==overlay.rectangles().size(),"Paused map rebuilt stable commands");
        if(descriptor==4) {
            std::filesystem::create_directories(output);std::ofstream image(output/"worst-stock.ppm",std::ios::binary);
            image<<"P6\n256 240\n255\n";for(auto c:pixels){image.put(c>>16);image.put(c>>8);image.put(c);}
            require(bool(image),"Cannot write map presentation fixture");
        }
    }
    const auto sidebar=scene();
    for(unsigned width:{53u,120u}){
        overlay.update_sidebar(sidebar,width,"E-123-456");require(!overlay.rectangles().empty(),"Sidebar missing");
        for(const auto& rect:overlay.rectangles())require(rect.x+rect.width<=width && rect.y+rect.height<=240,"Sidebar escaped pillarbox");
        const auto* stable=overlay.rectangles().data();overlay.update_sidebar(sidebar,width,"E-123-456");require(stable==overlay.rectangles().data(),"Stable sidebar rebuilt");
        overlay.update(sidebar);require(overlay.rectangles().front().width==256,"Sidebar cache leaked into overlay");
    }
    overlay.update(scene(false));require(overlay.rectangles().empty(),"Inactive map produced overlay commands");
    overlay.clear();require(overlay.rectangles().empty(),"Closed map retained drawing commands");
    std::cout<<"Native stock map maximum rectangles="<<maximum<<" / "<<MazeMapOverlay::maximum_stock_rectangles<<"; geometry/pixel equivalence passed\n";
}
void checkpoint_image(const std::string& assets,const std::filesystem::path& output,const std::string& path) {
    const auto read=[](const std::string& name){std::ifstream input(name,std::ios::binary);require(bool(input),"Missing map image fixture");
        return std::vector<std::uint8_t>{std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};};
    auto assets_image=std::make_shared<const golgo13::decomp::NativeCartridgeImage>(read(assets+"/prg.bin"),read(assets+"/chr.bin"));
    auto game=std::make_unique<FrameRuntime>(assets_image);std::string error;
    require(game->import_save(read(path),error),"Cannot load map reference checkpoint");
    MapOverlay overlay;
    if(game->maze_map().available())overlay.update(game->maze_map_state());
    else overlay.update(game->overworld_map_state());
    require(!overlay.rectangles().empty(),"Reference checkpoint has no active map");
    std::array<std::uint32_t,256*240> pixels{};overlay.paint(pixels);
    std::ofstream image(output/"checkpoint-map.ppm",std::ios::binary);image<<"P6\n256 240\n255\n";
    for(auto c:pixels){image.put(c>>16);image.put(c>>8);image.put(c);}
    require(bool(image),"Cannot write checkpoint map reference");
    std::cout<<"Reference map rectangles="<<overlay.rectangles().size()<<'\n';
}
}
int main(int argc,char** argv){try{require(argc==3 || argc==4,"Expected assets, image directory and optional checkpoint");controls();drawing(argv[1],argv[2]);if(argc==4)checkpoint_image(argv[1],argv[2],argv[3]);}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
