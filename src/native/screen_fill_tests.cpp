#include "frame_runtime.hpp"
#include "capture_fixture.hpp"
#include "tile_test_renderer.hpp"
#include "display_palette.hpp"
#include "scenery_edges.hpp"
#include "input_menu.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> load(const std::string& path){std::ifstream file(path,std::ios::binary);require(bool(file),"Missing assets");return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};}
void picture(const std::filesystem::path& path,const FrameDevices& devices){
    std::ofstream out(path,std::ios::binary);out<<"P6\n256 240\n255\n";
    for(auto index:devices.pixels()){const auto color=display_palette[index&511];const char rgb[]{char(color>>16),char(color>>8),char(color)};out.write(rgb,3);}
}
struct Host final : NativeMenuHost {
    bool enabled=false,fail=false;NativeSettings saved;
    bool keyboard_available() const override{return true;}
    bool screen_fill_available() const override{return true;}
    bool set_screen_fill(bool value,std::string& error) override{if(fail){error="TEST FAILURE";return false;}enabled=value;return true;}
    std::string binding_name(InputBinding) const override{return "KEY";}
    bool save_input(const InputProfile&,std::string&) override{return true;}
    bool save_preferences(const NativeSettings& value,std::string&) override{saved=value;return true;}
    void request_quit() override{}
};
void menu(){
    Host host;InputProfile profile;profile.keys[8]={BindingKind::Key,18};NativeInputMenu menu(host,profile);
    require(host.enabled && menu.view().screen_fill_enabled(),"New native profile did not default to Fill Screen On");
    PhysicalInput input;input.keys[18]=true;menu.sample(input,0);input={};menu.sample(input,0);
    const auto press=[&](unsigned key){menu.sample(input,key);menu.sample(input,0);};
    for(unsigned i=0;i<3;++i)press(NavDown);press(NavAccept);
    require(menu.view().rows()[0].label=="FILL SCREEN" && menu.view().rows()[0].enabled,"Fill Screen menu unavailable");
    press(NavAccept);require(!host.enabled && !host.saved.screen_fill && !menu.view().screen_fill_enabled(),"Fill Screen Off did not apply/persist");
    host.fail=true;press(NavAccept);require(!host.enabled && !host.saved.screen_fill && !menu.view().screen_fill_enabled(),"Failed Fill Screen change was not rolled back");
    host.fail=false;auto restored=host.saved;restored.screen_fill=true;
    require(menu.restore_preferences(restored) && host.enabled && menu.view().screen_fill_enabled(),"Fill Screen preference did not restore");
}
void mask_policy(const test::CapturedScene& capture,const NativeCartridgeImage& image){
    SceneController scene;scene.restore(capture.checkpoint.session.scene);
    const SceneryEdges edges(true,&scene,&image.rooms(),&image.room_tiles(),0);
    std::array<std::uint16_t,32> colors{};colors.fill(0x0F);
    require(edges.reveal(0) && edges.reveal(255) && edges.replacement(0,0) && !edges.replacement(248,0),"Native scroll origin or fresh-right policy changed");
    require(edges.mask_row(0,8,248,0xF7,3,16,255,0,colors),"Known black mask not identified");
    require(!edges.mask_row(14,8,248,0xF7,3,16,255,0,colors) && !edges.mask_row(0,8,248,0xF6,3,16,255,0,colors) &&
        !edges.mask_row(0,8,248,0xF7,3,16,127,0,colors),"Legitimate/transparent sprite mistaken for mask");
    colors[29]=0x30;require(!edges.mask_row(0,8,248,0xF7,3,16,255,0,colors),"Nonblack mask color removed");
    const SceneryEdges pending(true,&scene,&image.rooms(),&image.room_tiles(),8);
    require(pending.replacement(248,0) && !pending.replacement(247,0),"Incoming-column repair region changed");
    auto state=capture.checkpoint.session.scene;state.opening.prg_bank_shadow=3;state.encounter.return_prg_bank=0;
    state.encounter.route=BankThreeRoute::Encounter;scene.restore(state);
    const SceneryEdges dialogue(true,&scene,&image.rooms(),&image.room_tiles(),0);
    require(dialogue.reveal(0) && !dialogue.replacement(0,0),"Dialogue text overwritten with room scenery");
    state.opening.prg_bank_shadow=4;scene.restore(state);
    const SceneryEdges maze(true,&scene,&image.rooms(),&image.room_tiles(),0);
    require(!maze.reveal(0),"Non-scrolling scene used room fill");
}
void sprite_priority(const test::CapturedScene& capture,const NativeCartridgeImage& original){
    auto characters=original.character_data();
    for(unsigned at=0;at<characters.size();at+=16)
        for(unsigned row=0;row<8;++row){characters[at+row]=255;characters[at+8+row]=0;}
    auto image=std::make_shared<const NativeCartridgeImage>(original.program_data(),characters);
    SceneController scene;scene.restore(capture.checkpoint.session.scene);
    for(unsigned variant=0;variant<4;++variant){
        auto off=std::make_unique<FrameDevices>(),on=std::make_unique<FrameDevices>(),gpu=std::make_unique<FrameDevices>();
        NativeMemoryBus off_bus(image,*off),on_bus(image,*on),gpu_bus(image,*gpu);
        auto state=off->snapshot();state.registers.control=0x20;state.registers.mask=0x18;
        state.video.oam.fill(240);state.video.palette.fill(0x0F);
        for(unsigned i=2;i<256;i+=4)state.video.oam[i]=0;
        for(unsigned palette=0;palette<4;++palette)state.video.palette[4*palette+1]=0x21;
        state.video.palette[17]=0x30;
        for(unsigned i=0;i<14;++i){state.video.oam[4*i]=8+16*i;state.video.oam[4*i+1]=0xF7;
            state.video.oam[4*i+2]=3;state.video.oam[4*i+3]=248;}
        state.video.oam[56]=8;state.video.oam[57]=variant==2 ? 0xF7 : 2;
        state.video.oam[58]=variant==1 ? 0x20 : variant==2 ? 3 : 0;
        state.video.oam[59]=variant==3 ? 0 : 248;
        require(off->restore(state) && on->restore(state) && gpu->restore(state),"Cannot stage sprite priority scene");
        on->configure_screen_fill(true);gpu->configure_screen_fill(true);
        on->bind_scenery(image.get(),&scene);gpu->bind_scenery(image.get(),&scene);
        TileFrame commands;gpu->set_tile_output(&commands,false);
        off->finish_frame(off_bus);on->finish_frame(on_bus);gpu->finish_frame(gpu_bus);
        const unsigned x=variant==3 ? 0 : 248;
        const auto expected=variant==1 ? 0x21 : variant==2 ? 0x0F : 0x30;
        require(off->pixels()[9*256+x]==0x0F && on->pixels()[9*256+x]==expected,
            "Mask removal/left recovery changed sprite ownership or background priority");
        test::verify_tiles(commands,characters,on->pixels());
    }
}
void panorama_policy(const test::CapturedScene& capture,const NativeCartridgeImage& image){
    SceneController scene;auto state=capture.checkpoint.session.scene;
    state.phase_state.phase=static_cast<GameplayPhase>(0x13);state.opening.prg_bank_shadow=2;
    const auto* descriptor=image.panoramas().descriptor(0x50);require(descriptor,"Missing panorama model");
    state.pan_zoom.background_stream=descriptor->background_stream;
    state.pan_zoom.palette_high=descriptor->palette>>4;state.pan_zoom.palette_low=descriptor->palette&15;
    state.pan_zoom.camera.coarse=3;
    std::array<std::uint16_t,32> colors{};colors.fill(0x0F);
    for(unsigned fine=0;fine<256;++fine){
        state.pan_zoom.camera.fine=fine;scene.restore(state);
        const SceneryEdges edges(true,&scene,nullptr,nullptr,fine,&image.panoramas());
        require(edges.active() && !edges.reveal(0) && edges.reveal(255),"Panorama mode/left clipping/wrap differs");
        require(edges.row_boundary(0)==1 && edges.row_boundary(1)==161 && edges.row_boundary(160)==161 &&
            edges.row_boundary(161)==240,"Panorama vertical boundary differs");
        require(!edges.replacement(255,80,0) && !edges.replacement(255,80,161) &&
            !edges.replacement(0,80,50),"Panorama repair escaped scenery/right edge");
        const auto replacement=edges.replacement(255,80,80);
        require(bool(replacement)==((fine&15)>0 && (fine&15)<=8),"Panorama incoming-band bounds differ");
        if(replacement){
            const unsigned world=3*256+fine+255;
            const auto column=image.panoramas().column(descriptor->background_stream,descriptor->palette>>4,descriptor->palette&15,world/16);
            require(column && replacement->graphic==(((world>>3)&1) ? column->right[10] : column->left[10]) &&
                replacement->palette==column->references[5].palette() && replacement->x==(world&7),"Panorama sample origin differs");
        }
        for(unsigned slot=1;slot<=10;++slot)
            require(edges.mask_row(slot,(slot-1)*16,248,0xFC,3,16,255,0,colors),"Panorama mask template rejected");
        require(!edges.mask_row(0,0,248,0xFC,3,16,255,0,colors) &&
            !edges.mask_row(11,160,248,0xFC,3,16,255,0,colors) &&
            !edges.mask_row(1,16,248,0xFC,3,16,255,0,colors) &&
            !edges.mask_row(1,0,248,0xF7,3,16,255,0,colors) &&
            !edges.mask_row(1,0,248,0xFC,3,16,127,0,colors),"Panorama legitimate sprite removed");
    }
    state.opening.prg_bank_shadow=1;scene.restore(state);
    require(SceneryEdges(true,&scene,nullptr,nullptr,0,&image.panoramas()).active(),"Shared bank-one panorama route excluded");
    state.pan_zoom.background_stream=0;scene.restore(state);
    require(!SceneryEdges(true,&scene,nullptr,nullptr,0,&image.panoramas()).active(),"Unknown panorama stream enabled fill");
}
}
int main(int argc,char** argv){try{
    require(argc==4,"Expected assets, capture fixture and output directory");
    auto image=std::make_shared<const NativeCartridgeImage>(load(std::string(argv[1])+"/prg.bin"),load(std::string(argv[1])+"/chr.bin"));
    const auto captures=test::captured_checkpoints(argv[2],image);
    menu();
    bool model=false;for(const auto& capture:captures)
        if(capture.checkpoint.session.scene.opening.prg_bank_shadow==0 &&
           capture.checkpoint.session.scene.phase_state.phase==GameplayPhase::RoomCode0){mask_policy(capture,*image);sprite_priority(capture,*image);panorama_policy(capture,*image);model=true;break;}
    require(model,"No ground scene for mask-policy check");
    std::filesystem::create_directories(argv[3]);
    unsigned frames=0,changed=0,panoramas=0;std::array<unsigned,3> modes{};
    for(unsigned index=0;index<captures.size();++index){
        const auto& capture=captures[index];
        auto original=std::make_unique<FrameRuntime>(image),filled=std::make_unique<FrameRuntime>(image),gpu=std::make_unique<FrameRuntime>(image);
        require(original->restore(capture.checkpoint) && filled->restore(capture.checkpoint) && gpu->restore(capture.checkpoint),"Cannot restore captured scene");
        filled->configure_screen_fill(true);gpu->configure_screen_fill(true);
        TileFrame commands;gpu->set_tile_output(&commands,false);
        bool saved=false;
        for(unsigned tick=0;tick<128;++tick){
            const std::uint8_t input=tick<64 ? 0 : 0x41; // Walk left/fire after a stationary interval.
            const auto a=original->update(input),b=filled->update(input),c=gpu->update(input);
            require(a.status==NativeStepStatus::Advanced && a.status==b.status && a.status==c.status,"Fill Screen changed native execution");
            require(original->memory().cpu_ram==filled->memory().cpu_ram && filled->memory().cpu_ram==gpu->memory().cpu_ram &&
                    original->display().pcm()==filled->display().pcm() && filled->display().pcm()==gpu->display().pcm(),"Fill Screen changed RAM/audio");
            test::verify_tiles(commands,image->character_data(),filled->display().pixels());
            unsigned differences=0;
            const bool panorama=b.phase>=0x10 && b.phase<=0x13 && (b.route==2 || (b.route==1 && b.phase==0x13));
            for(unsigned y=0;y<240;++y)for(unsigned x=0;x<256;++x)
                if(original->display().pixels()[y*256+x]!=filled->display().pixels()[y*256+x]){
                    require(x<8 || x>=248,"Fill Screen changed interior pixels");++differences;
                    if(panorama)require(x>=248 && y>=1 && y<=160,"Panorama fill changed left edge or lower UI");
                }
            if(differences){
                ++changed;
                if(panorama)++panoramas;
                if(b.route==0 && b.phase>=3 && b.phase<=5)++modes[b.phase-3];
                if(!saved){picture(std::filesystem::path(argv[3])/(std::to_string(index)+"-off.ppm"),original->display());
                    picture(std::filesystem::path(argv[3])/(std::to_string(index)+"-on.ppm"),filled->display());saved=true;}
            }
            if((tick&31)==0){
                std::vector<std::uint8_t> off,on;std::string error;
                require(original->export_save(off,error) && filled->export_save(on,error) && off==on,"Presentation policy changed saved game");
            }
            ++frames;
        }
        filled->configure_screen_fill(false);
        require(original->update(0).status==NativeStepStatus::Advanced && filled->update(0).status==NativeStepStatus::Advanced &&
            original->display().pixels()==filled->display().pixels(),"Off did not immediately restore original rendering");
        filled->configure_screen_fill(true);filled->reset();require(filled->screen_fill_enabled(),"Reset lost Fill Screen preference");
    }
    std::cout<<"changed="<<changed<<" ground/flying/water="<<modes[0]<<'/'<<modes[1]<<'/'<<modes[2]<<'\n';
    require(changed && modes[0] && modes[1] && modes[2] && panoramas,"Ground/flying/underwater/panorama edge coverage missing");
    std::cout<<panoramas<<" pan/zoom frames changed only in right scenery strip, retaining lower UI and left clipping\n";
    std::cout<<frames<<" capture frames; "<<changed<<" changed only at screen edges; modes "<<modes[0]<<'/'<<modes[1]<<'/'<<modes[2]
             <<"; CPU/tile rendering, unchanged RAM/PCM/saves, Off and reset passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
