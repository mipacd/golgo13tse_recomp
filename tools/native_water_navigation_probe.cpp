// Development-only continuation through ordinary underwater/scene input.
#include "frame_runtime.hpp"
#include "test_campaign_navigation.hpp"
#include "display_palette.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& error){if(!value)throw std::runtime_error(error);}
std::vector<std::uint8_t> load(const std::filesystem::path& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing input data");return {std::istreambuf_iterator<char>(file),{}};}
void terrain_image(const std::filesystem::path& path,const NativeCartridgeImage& image,const SceneController& scene){
    const auto& room=scene.rooms().state();const auto* definition=image.rooms().room(room.active_room);const auto* palette=image.rooms().palette(room.active_room);
    require(definition && palette,"Missing terrain image metadata");const unsigned width=definition->record.parameter_words*256;
    std::vector<RoomTileAssets::Column> columns;
    for(unsigned col=0;col<width/16;++col){const auto value=image.room_tiles().column(room.parameters,definition->record.parameter_words,room.palette_option_high,room.palette_option_low,col);require(bool(value),"Missing terrain column");columns.push_back(*value);}
    std::ofstream file(path,std::ios::binary);file<<"P6\n"<<width<<" 240\n255\n";const auto& chr=image.character_data();
    for(unsigned y=0;y<240;++y)for(unsigned x=0;x<width;++x){const auto& column=columns[x/16];const unsigned tile=(x&8) ? column.right[y/8] : column.left[y/8];
        const unsigned at=room.chr_bank_one*4096u+16*tile+(y&7),bit=7-(x&7);
        const unsigned pixel=((chr.at(at)>>bit)&1)|(((chr.at(at+8)>>bit)&1)<<1);
        const auto color=display_palette[palette->background[pixel ? column.references[y/16].palette()*4+pixel : 0]&63];
        const char rgb[]{char(color>>16),char(color>>8),char(color)};file.write(rgb,3);}
    require(bool(file),"Cannot retain terrain image");
}
}
int main(int argc,char** argv){try{
    require(argc==5,"Expected assets, checkpoint, output and update limit");
    const std::filesystem::path assets=argv[1],output=argv[3];const unsigned limit=std::stoul(argv[4]);
    require(limit>0 && limit<=100000,"Invalid water update limit");std::filesystem::create_directories(output);
    const auto image=std::make_shared<const NativeCartridgeImage>(load(assets/"prg.bin"),load(assets/"chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image),replay=std::make_unique<FrameRuntime>(image);
    std::string error;require(game->import_save(load(argv[2]),error) && replay->import_save(load(argv[2]),error),error);
    GameplayRules rules;rules.health=rules.ammunition=CounterProtection::Infinite;rules.disable_passive_health_loss=true;
    require(game->configure_gameplay_rules(rules) && replay->configure_gameplay_rules(rules),"Cannot configure navigation rules");
    test::CampaignNavigation pilot(*image);std::ofstream trace(output/"water.tsv");
    trace<<"update\tbank\tphase\troom\tvariant\tx\ty\tcoarse\tfine\ttile\tgate\tinput\n";
    std::ofstream pan(output/"pan.tsv");
    pan<<"update\troom\tcount\tfailure\taim_x\taim_y\tcoarse\tfine\tvertical\tslot\ttype\tx\ty\textent\thp\tstate\tinput\tshot\tgraphic\tworld_page\tworld_x\tworld_y\tram_extent\toam\tflags\trender_class\n";
    bool reached=false;unsigned updates=0,previous=~0u;
    std::array<bool,79> terrain_retained{};
    std::ofstream collision(output/"collision.tsv");
    collision<<"update\tworld\ty\taddress\tactual\tm16\tm8\tzero\tp8\tp16\tstep\tjump_timer\tinput\n";
    try{for(unsigned tick=0;tick<limit;++tick){
        const auto& scene=game->session().scene();const auto& room=scene.rooms().state();const auto bank=scene.opening().state().prg_bank_shadow;
        if(bank==4 && scene.maze().state().frame_state==8){reached=true;break;}
        const auto input=pilot.input(scene,tick);
        if(bank==0 && scene.phase()==GameplayPhase::RoomCode0 && room.active_room<terrain_retained.size() && !terrain_retained[room.active_room]){
            terrain_image(output/("terrain-"+std::to_string(room.active_room)+".ppm"),*image,scene);terrain_retained[room.active_room]=true;}
        if(bank==2){const auto& view=scene.pan_zoom().state();
            for(unsigned i=0;i<view.object_count;++i){const auto& o=view.objects[i];
                pan<<tick<<'\t'<<unsigned(view.room)<<'\t'<<unsigned(view.object_count)<<'\t'<<unsigned(view.failure_status)<<'\t'<<unsigned(view.sprites[14].x)<<'\t'<<unsigned(view.sprites[14].y)<<'\t'<<unsigned(view.camera.coarse)<<'\t'<<unsigned(view.camera.fine)<<'\t'<<unsigned(view.camera.vertical)<<'\t'<<i<<'\t'<<unsigned(o.type)<<'\t'<<unsigned(o.screen_x)<<'\t'<<unsigned(o.screen_y)<<'\t'<<unsigned(o.packed_extent)<<'\t'<<unsigned(o.hits_remaining)<<'\t'<<unsigned(o.action_state)<<'\t'<<unsigned(input)<<'\t'<<unsigned(view.shot.state)<<'\t'<<unsigned(o.graphic_index)<<'\t'<<unsigned(o.world_x_page_flags)<<'\t'<<unsigned(o.world_x_offset)<<'\t'<<unsigned(o.world_y)<<'\t'<<unsigned(game->memory().cpu_ram[0x31f+i*16])<<'\t'<<unsigned(o.oam_offset)<<'\t'<<unsigned(o.sprite_count_flags)<<'\t'<<unsigned(view.render_class)<<'\n';}}
        const unsigned key=(unsigned(bank)<<16)|(unsigned(scene.phase())<<8)|room.active_room;
        if(key!=previous || tick%8==0){const auto& player=scene.sprites().state().sprites[0];
            trace<<tick<<'\t'<<unsigned(bank)<<'\t'<<unsigned(scene.phase())<<'\t'<<unsigned(room.active_room)<<'\t'<<unsigned(scene.phases().state().sound_variant)<<'\t'<<unsigned(player.x)<<'\t'<<unsigned(player.y)<<'\t'<<unsigned(room.coarse_scroll)<<'\t'<<unsigned(room.fine_scroll)<<'\t'<<unsigned(room.sampled_ppu_tile)<<'\t'<<unsigned(room.input_gate_mask)<<'\t'<<unsigned(input)<<'\n';previous=key;}
        std::array<int,5> samples{};int sample_world=0,sample_y=0;unsigned sample_address=0;
        const bool inspect=bank==0 && scene.phase()==GameplayPhase::RoomCode0 && room.active_room==15;
        if(inspect){const auto& p=scene.sprites().state().sprites[0];sample_world=room.coarse_scroll*256+room.fine_scroll+p.x+7;sample_y=static_cast<std::uint8_t>(p.y+47+room.vertical_scroll);sample_address=room.sample_ppu_address;
            const auto* definition=image->rooms().room(room.active_room);
            for(unsigned i=0;i<samples.size();++i){const int x=sample_world+(int(i)-2)*8;const auto column=x<0 ? std::nullopt : image->room_tiles().column(room.parameters,definition->record.parameter_words,room.palette_option_high,room.palette_option_low,unsigned(x)/16);
                samples[i]=column && sample_y<240 ? ((x&8) ? column->right[sample_y/8] : column->left[sample_y/8]) : -1;}}
        require(game->update(input).status==NativeStepStatus::Advanced,"Native water update unsupported");
        if(inspect){const auto& after=game->session().scene();collision<<tick<<'\t'<<sample_world<<'\t'<<sample_y<<'\t'<<sample_address<<'\t'<<unsigned(after.rooms().state().sampled_ppu_tile);for(auto tile:samples)collision<<'\t'<<tile;collision<<'\t'<<unsigned(after.sprites().state().scene_step)<<'\t'<<unsigned(after.sprites().state().work_31)<<'\t'<<unsigned(input)<<'\n';}
        require(replay->update(input).status==NativeStepStatus::Advanced && game->memory().cpu_ram==replay->memory().cpu_ram &&
            game->display().pixels()==replay->display().pixels() && game->display().pcm()==replay->display().pcm(),"Water replay diverged");++updates;
    }}catch(const std::exception& failure){error=failure.what();}
    std::vector<std::uint8_t> a,b;std::string save_error;
    require(game->export_save(a,save_error) && replay->export_save(b,save_error) && a==b,save_error);
    std::ofstream file(output/"continued.g13s",std::ios::binary);file.write(reinterpret_cast<const char*>(a.data()),a.size());require(bool(file),"Cannot retain water save");
    const auto& scene=game->session().scene();std::cout<<"Water continuation updates="<<updates<<" bank="<<unsigned(scene.opening().state().prg_bank_shadow)<<" phase="<<unsigned(scene.phase())<<" room="<<unsigned(scene.rooms().state().active_room)<<" maze="<<reached<<'\n';
    require(error.empty(),error);require(reached,"Underwater pilot did not reach a maze input boundary");
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
