#include "frame_runtime.hpp"
#include "display_palette.hpp"
#include "banked_preview_bus.hpp"
#include "input_preview.hpp"
#include "console_policy.hpp"
#include "tile_test_renderer.hpp"
#include "input_menu.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>
using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const char* reason) {if(!value)throw std::runtime_error(reason);}
void address(NativeMemoryBus& bus,unsigned value) {
    bus.read(0x2002);bus.write(0x2006,value>>8);bus.write(0x2006,value&255);
}
void palette(NativeMemoryBus& bus,unsigned entry,std::uint8_t value) {
    address(bus,0x3F00+entry);bus.write(0x2007,value);
}
void scroll(NativeMemoryBus& bus) {
    bus.read(0x2002);bus.write(0x2000,0);bus.write(0x2005,0);bus.write(0x2005,0);
}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream file(path,std::ios::binary);if(!file)throw std::runtime_error("missing test assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
void display_checks() {
    std::vector<std::uint8_t> prg(131072),chr(131072);
    for(unsigned row=0;row<8;++row){chr[row]=128;chr[16+row]=64;}
    const auto image=std::make_shared<const NativeCartridgeImage>(std::move(prg),std::move(chr));
    FrameDevices display;NativeMemoryBus bus(image,display);
    // Hide unused sprites; one sprite starts at Y=1 and lights its second pixel.
    for(unsigned i=0;i<64;++i)bus.write(static_cast<std::uint16_t>(0x200+i*4),255);
    bus.write(0x200,0);bus.write(0x201,1);bus.write(0x202,0);bus.write(0x203,0);
    bus.write(0x4014,2);
    palette(bus,0,0x0F);palette(bus,1,1);palette(bus,17,0x16);
    scroll(bus);bus.write(0x2001,0x1E);
    display.begin_frame();
    require((bus.read(0x2002)&128)!=0,"missing explicit VBlank event");
    require((bus.read(0x2002)&128)==0,"VBlank was not consumed");
    display.wait_for_sprite_zero_hit(bus);
    palette(bus,1,0x22);scroll(bus);
    display.finish_frame(bus);
    const auto& pixels=display.pixels();
    require(pixels[0]==1,"top raster band was overwritten");
    require(pixels[256]==0x22,"post-split background palette was lost");
    require(pixels[257]==0x16,"sprite DMA/palette/placement incorrect");
    require(pixels[1]==0x0F,"background transparency incorrect");
    // Check the settled read buffer independently of the pixel compositor.
    address(bus,0x2000);bus.write(0x2007,0x2A);address(bus,0x2000);
    bus.read(0x2007);require(bus.read(0x2007)==0x2A,"nametable read buffer incorrect");
    const auto sky=display_palette[0x22],brick=display_palette[7];
    require((sky&255)>200 && ((sky>>8)&255)>((sky>>16)&255)+20,"native sky palette is not blue");
    require(((brick>>16)&255)>3*((brick>>8)&255),"native brick palette is not red");
    for(unsigned e=0;e<8;++e)for(unsigned level=0;level<4;++level)
        require(display_palette[e*64+level*16+14]==0xFF000000u,"palette black under emphasis changed");
    const auto saved_video=display.video_memory().snapshot();
    const auto saved_registers=display.video_registers().snapshot();
    auto invalid=saved_registers;invalid.fine_x=8;
    require(!display.restore_video(saved_video,invalid),"invalid video import accepted");
    require(display.pixels()[257]==0x16 && display.video_registers().state().fine_x==saved_registers.fine_x,
        "rejected video import changed the current display");
}
void sprite_band_checks(bool disable_after_split) {
    std::vector<std::uint8_t> prg(131072),chr(131072);
    for(unsigned row=0;row<8;++row)chr[16+row]=255;
    const auto image=std::make_shared<const NativeCartridgeImage>(std::move(prg),std::move(chr));
    TileFrame tiles;
    FrameDevices display;display.set_tile_output(&tiles);NativeMemoryBus bus(image,display);
    for(unsigned i=0;i<64;++i)bus.write(static_cast<std::uint16_t>(0x200+i*4),255);
    // Sprite zero marks the scene's split after row three. Sprite one spans it.
    bus.write(0x200,3);bus.write(0x201,0);bus.write(0x202,0);bus.write(0x203,0);
    bus.write(0x204,0);bus.write(0x205,1);bus.write(0x206,0);bus.write(0x207,16);
    bus.write(0x4014,2);palette(bus,0,0x0F);palette(bus,17,0x16);
    scroll(bus);bus.write(0x2001,0x1E);display.begin_frame();
    display.wait_for_sprite_zero_hit(bus);
    palette(bus,17,0x22);
    // The lower band must consume its own palette, DMA and visibility state.
    bus.write(0x207,32);bus.write(0x200,1);bus.write(0x4014,2);
    // A subsequent marker above completed rows must not rewind the compositor.
    display.wait_for_sprite_zero_hit(bus);
    if(disable_after_split)bus.write(0x2001,0);
    scroll(bus);display.finish_frame(bus);
    const auto& pixels=display.pixels();
    require(pixels[256+16]==0x16,"lower-band sprite state overwrote upper-band sprite");
    require(pixels[3*256+16]==0x16,"repeated split rewound completed sprite rows");
    require(pixels[256+32]==0x0F,"lower-band DMA leaked into upper band");
    require(pixels[4*256+16]==0x0F,"upper-band sprite position leaked below split");
    require(pixels[4*256+32]==(disable_after_split ? 0x0F : 0x22),"lower-band sprite state not applied");
    test::verify_tiles(tiles,image->character_data(),pixels);
}
void input_preview_checks() {
    const auto image=std::make_shared<const NativeCartridgeImage>(
        std::vector<std::uint8_t>(131072),std::vector<std::uint8_t>(131072));
    FrameDevices display;NativeMemoryBus bus(image,display);
    display.buttons(0x81);FrameInputSource input(bus,0x81);
    bus.write(0x4016,1);bus.write(0x4016,0);
    require((bus.read(0x4016)&1)==1,"input test serial A not latched");
    const auto before=bus.snapshot();
    for(unsigned previous=0;previous<256;++previous) {
        const auto frame=input.preview(static_cast<std::uint8_t>(previous));
        require(frame && frame->player_one_held==0x81 && frame->player_two_held==0 &&
            frame->player_one_pressed==static_cast<std::uint8_t>(0x81&~previous),"immutable input edge incorrect");
    }
    require(bus.state().cpu_ram==before.cpu_ram && bus.state().open_bus==before.open_bus,
        "input preview changed production memory");
    require((bus.read(0x4016)&1)==0,"input preview consumed/reset the serial pad");
    detail::BankedPreviewBus outer(bus,0);outer.write(0x10B,0x80);
    detail::PreviewInput first(outer,&input,{});
    require(first.sample().player_one_pressed==1,"preview ignored overlay previous buttons");
    detail::BankedPreviewBus inner(outer,0);inner.write(0x10B,1);
    detail::PreviewInput second(inner,&first,{});
    require(second.sample().player_one_pressed==0x80,"nested preview lost immutable input contract");
    struct Unknown final : InputSource {
        unsigned samples=0;
        InputFrame sample() override {++samples;return {};}
    } unknown;
    detail::PreviewInput deferred(inner,&unknown,{7,8,9});
    require(!deferred.preview(0) && deferred.sample().player_one_pressed==9 && unknown.samples==0,
        "unknown input source was sampled during preflight");
    const auto actual=input.sample();
    require(actual.player_one_held==0x81 && actual.player_one_pressed==0x81 && bus.state().cpu_ram[0x10D]==0x81,
        "real input poll disagrees with immutable preview");
}
void background_band_checks() {
    std::vector<std::uint8_t> prg(131072),chr(131072);
    for(unsigned row=0;row<8;++row) {
        const auto color=row%3+1;
        chr[row]=(color&1) ? 255 : 0;chr[row+8]=(color&2) ? 255 : 0;
    }
    const auto image=std::make_shared<const NativeCartridgeImage>(std::move(prg),std::move(chr));
    FrameDevices display;NativeMemoryBus bus(image,display);
    palette(bus,0,0x0F);palette(bus,1,1);palette(bus,2,2);palette(bus,3,3);
    scroll(bus);bus.write(0x2001,0x0A);display.begin_frame();
    bool rejected=false;
    try {bus.present_background_band({8,16,BackgroundSource::VideoAddress});}
    catch(const std::invalid_argument&) {rejected=true;}
    require(rejected,"noncontiguous native display band accepted");
    bus.present_background_band({0,MazeDisplayLayout::compass_top,BackgroundSource::Scroll});
    address(bus,0x2320);
    bus.present_background_band({192,230,BackgroundSource::VideoAddress});
    palette(bus,3,0x16);address(bus,0x23A0);
    bus.present_background_band({230,234,BackgroundSource::VideoAddress});
    address(bus,0x23A0);
    bus.present_background_band({234,240,BackgroundSource::VideoAddress});
    display.finish_frame(bus);
    const auto pixel=[&](unsigned y){return display.pixels()[y*256+32];};
    require(pixel(0)==1 && pixel(191)==2,"main display band source changed");
    require(pixel(192)==3 && pixel(193)==1 && pixel(229)==2,"compass band origin/fine Y incorrect");
    require(pixel(230)==0x16 && pixel(231)==1,"lower band did not restart at video address");
    require(pixel(234)==0x16 && pixel(235)==1,"bottom band did not restart at video address");
}
void console_policy_checks() {
    const std::array<std::uint32_t,8> bindings{{2,4,8,16,32,64,128,256}};
    require(console_buttons(2,bindings)==1 && console_buttons(4,bindings)==2 &&
        console_buttons(256,bindings)==0x80,"console mapping reversed native NES bits");
    ConsoleAutofire fire;
    for(unsigned tick=0;tick<24;++tick)
        require(fire.apply(0x80,true,false)==((tick%6)<3 ? 0x81 : 0x80),"console autofire changed direction bits or cadence");
    fire.apply(0,false,true);
    require(fire.apply(0,true,false)==1,"console autofire did not restart after pause/release");
    ConsoleFrameClock clock;clock.reset(1000);
    require(!clock.due(999) && clock.due(1000),"console clock start gate incorrect");
    for(unsigned tick=0;tick<600988;++tick)clock.advance();
    require(clock.deadline()==10000001000ull,"console game cadence accumulated clock drift");
    clock.reset(555);
    require(clock.due(555) && !clock.due(554),"console clock reset retained a stale deadline");
    require(console_glyph('L') && console_glyph('B') && console_glyph('9') && !console_glyph(' '),
        "native VMU glyph set incomplete");
}
void scrolling_fragment_checks() {
    std::vector<std::uint8_t> prg(131072),chr(131072);
    for(unsigned row=0;row<8;++row) {
        chr[row]=0xAA;chr[row+8]=0xCC;chr[row+16]=0x0F;chr[row+24]=0xF0;
    }
    const auto image=std::make_shared<const NativeCartridgeImage>(std::move(prg),std::move(chr));
    TileFrame tiles;
    FrameDevices display;display.set_tile_output(&tiles);NativeMemoryBus bus(image,display);
    write_mmc1_control(bus,0x1E); // Separate physical pages across the horizontal seam.
    for(unsigned page=0;page<2;++page) {
        address(bus,0x2000+page*1024);
        for(unsigned i=0;i<960;++i)bus.write(0x2007,page);
        for(unsigned i=0;i<64;++i)bus.write(0x2007,0xE4); // Four attribute quadrants.
    }
    palette(bus,0,0x0F);
    for(unsigned color=1;color<16;++color)palette(bus,color,0x20+color);
    for(unsigned mask:{0x0Au,0x08u,0xABu,0xE8u})for(unsigned fine=0;fine<8;++fine) {
        scroll(bus);bus.write(0x2005,248+fine);bus.write(0x2005,0);bus.write(0x2001,mask);
        display.begin_frame();display.finish_frame(bus);
        test::verify_tiles(tiles,image->character_data(),display.pixels());
        for(unsigned y:{0u,16u,239u})for(unsigned x=0;x<256;++x) {
            const auto source=(x+248+fine)&511;
            const auto low=source<256 ? 0xAAu : 0x0Fu,high=source<256 ? 0xCCu : 0xF0u;
            const auto bit=7-(source&7);
            auto color=((low>>bit)&1)|(((high>>bit)&1)<<1);
            if(x<8 && !(mask&2))color=0;
            const auto quadrant=((y/8)&2)|(((source/8)&2)>>1);
            unsigned expected=color ? 0x20+quadrant*4+color : 0x0F;
            if(mask&1)expected&=0x30;
            expected|=(mask>>5)<<6;
            require(display.pixels()[y*256+x]==expected,"tile fragment seam/attribute/left mask/emphasis mismatch");
        }
    }
}
void video_view_checks() {
    std::vector<std::uint8_t> prg(131072),chr(131072);
    for(unsigned bank=0;bank<32;++bank)for(unsigned i=0;i<4096;++i)
        chr[bank*4096+i]=static_cast<std::uint8_t>(bank+i);
    const auto image=std::make_shared<const NativeCartridgeImage>(std::move(prg),std::move(chr));
    FrameDevices display;NativeMemoryBus bus(image,display);
    NativePpuMemory storage;
    auto physical=storage.snapshot();
    for(unsigned i=0;i<2048;++i)physical.nametables[i]=static_cast<std::uint8_t>(i/1024*101+i);
    require(storage.restore(physical),"video view fixture rejected");
    // All mirroring modes and both CHR bank sizes must share the ordinary
    // memory accessor's mapping. Rendering must not touch device latches.
    for(unsigned control=0;control<32;++control) {
        auto state=bus.snapshot();state.mapper.control=control;
        state.mapper.chr_zero=7;state.mapper.chr_one=19;
        require(bus.restore(state),"video mapper fixture rejected");
        const auto before=bus.snapshot();
        const auto view=storage.read_view(bus);
        for(unsigned offset=0;offset<8192;++offset)
            require(view.pattern(offset)==storage.read(bus,offset),"borrowed CHR mapping differs from storage read");
        require(view.tile_id(0)==((control&16) ? 7u : 6u)*256 &&
            view.tile_id(0x1FFF)==((control&16) ? 19u : 7u)*256+255,
            "physical tile ID lost mapper bank selection");
        for(unsigned table=0;table<4;++table)for(unsigned y=0;y<30;++y)for(unsigned x=0;x<32;++x) {
            require(view.tile(table,x,y)==storage.read(bus,0x2000+table*1024+y*32+x),
                "borrowed nametable mirroring differs from storage read");
            require(view.attribute(table,x,y)==storage.read(bus,0x23C0+table*1024+(y/4)*8+x/4),
                "borrowed attributes differ from storage read");
        }
        require(bus.state().open_bus==before.open_bus && bus.state().cpu_ram==before.cpu_ram,
            "rendering view changed CPU state");
    }
    auto state=bus.snapshot();state.mapper.control=0x1C;
    state.mapper.chr_zero=1;require(bus.restore(state),"initial mapping rejected");
    const auto old=storage.read_view(bus);
    state.mapper.chr_zero=2;state.mapper.control=0x1D;
    require(bus.restore(state),"replacement mapping rejected");
    const auto fresh=storage.read_view(bus);
    require(old.pattern(0)==1 && fresh.pattern(0)==2,"borrowed CHR view did not pin selected mapping");
    storage.write(bus,0x2000,87);
    require(fresh.tile(0,0,0)==87 && old.tile(0,0,0)!=87,
        "borrowed nametable view did not pin selected physical page");
    storage.write(bus,0x2400,93);
    require(fresh.tile(1,0,0)==93,"borrowed view copied physical storage");
}
void boot_checks(const std::string& assets) {
    const auto data=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    {
        FrameRuntime intro(data);
        intro.reset();
        bool saw_six=false,completed_cycle=false;
        for(unsigned tick=0;tick<300 && !completed_cycle;++tick){
            require(intro.update(0).status==NativeStepStatus::Advanced,"Intro failed without input");
            const auto& opening=intro.session().scene().opening().state();
            saw_six|=opening.frame_index==6;
            if(saw_six && opening.frame_index==7){
                require(opening.sprite_frame==0 && opening.countdown==0x28,"Intro cycle transition lost its timer or cursor");
                completed_cycle=true;
            }
        }
        require(completed_cycle,"Intro animation requires Start to advance");
    }
    FrameRuntime game(data);TileFrame tiles;game.set_tile_output(&tiles);game.reset();
    struct Observer final : NativeFrameObserver {
        std::vector<NativeFrameWork> stages;
        void stage(NativeFrameWork work) override {stages.push_back(work);}
    } observer;
    unsigned visited=0;bool ground=false;std::uint64_t sample_count=0;bool audible=false;
    for(unsigned tick=0;tick<4000;++tick) {
        const auto& ram=game.memory().cpu_ram;
        const std::uint8_t input=ram[0xFB]==5 ? ((tick&7)==0 ? 8 : 0) :
            ram[0xFB]==3 ? ((tick&7)==0 ? ((ram[0x418]&15)==3 ? 2 : 1) : 0) : 0x81;
        const auto frame=game.update(input,tick==0 ? &observer : nullptr);
        require(frame.status==NativeStepStatus::Advanced,"unsupported native boot frame");
        if(tick==0)test::verify_tiles(tiles,data->character_data(),game.display().pixels());
        const auto& pcm=game.display().pcm();sample_count+=pcm.size();
        for(auto sample:pcm)if(sample>100 || sample<-100)audible=true;
        require(sample_count==(std::uint64_t(tick+1)*44100*10000)/600988,"game audio cadence drifted");
        visited|=1u<<frame.route;
        if(frame.route==0 && frame.phase==3 && frame.room==1){ground=true;break;}
    }
    require(ground && (visited&0x29)==0x29,"native opening/briefing/ground transition failed");
    require(observer.stages==std::vector<NativeFrameWork>{NativeFrameWork::Logic,NativeFrameWork::Display,
        NativeFrameWork::Audio,NativeFrameWork::Complete},"native host timing observer stage order changed");
    require(audible,"translated sound driver produced no native audio");
    const auto before=game.session().execution().completed_interrupts;
    for(unsigned i=0;i<60;++i)require(game.update(0x81).status==NativeStepStatus::Advanced,"native ground movement/fire failed");
    require(game.session().execution().completed_interrupts==before+60,"native tick count changed");

    const auto checkpoint=game.checkpoint();require(bool(checkpoint),"healthy game cannot be checkpointed");
    // Controlled original phase-seven completion entries, with the same ROM
    // selectors checked by phase_seven_selection. Exercise the semantic event
    // through the full native update and host save boundary.
    for(unsigned selector:{3u,6u}) {
        FrameRuntime stage(data);auto entry=*checkpoint;
        entry.memory.cpu_ram[0x14]=7;entry.memory.cpu_ram[0x30]=8;
        entry.memory.cpu_ram[0x36]=static_cast<std::uint8_t>(selector*3);
        entry.memory.cpu_ram[0x28]=0;entry.memory.cpu_ram[0x421]=0;
        require(stage.restore(entry),"stage completion fixture rejected");
        struct StageHost final : NativeMenuHost {
            FrameRuntime& game;std::vector<std::uint8_t> saved;
            explicit StageHost(FrameRuntime& value):game(value){}
            bool keyboard_available() const override{return false;}
            std::string binding_name(InputBinding) const override{return "CONTROL";}
            bool save_input(const InputProfile&,std::string&) override{return true;}
            bool game_saves_available() const override{return true;}
            bool autosave_available() const override{return true;}
            bool save_game(unsigned slot,std::string& error) override{
                require(slot==0,"stage autosave used a manual slot");return game.export_save(saved,error);
            }
            void request_quit() override{}
        } host(stage);
        InputProfile profile;profile.keys[8]={BindingKind::Key,18};NativeInputMenu menu(host,profile);
        require(menu.restore_preferences({profile,golgo::host::AutosaveMode::StageClear}),"stage autosave policy rejected");
        const auto finished=stage.update(0);
        require(finished.status==NativeStepStatus::Advanced && finished.stage_completed==(selector==3),
            "native stage completion event lost or invented");
        menu.completed_update(finished);
        require(host.saved.empty()==(selector!=3),"stage autosave did not follow actual native event");
        if(selector==3) {
            FrameRuntime loaded(data);std::string error;
            require(loaded.import_save(host.saved,error) && loaded.session().execution().completed_interrupts==finished.frame,
                "stage autosave was not a completed restorable update");
            const auto next=loaded.update(0);
            require(next.status==NativeStepStatus::Advanced && !next.stage_completed,"stage autosave did not continue or replayed an old event");
        }
    }
    FrameRuntime resumed(data);TileFrame resumed_tiles;resumed.set_tile_output(&resumed_tiles);
    require(!resumed.checkpoint(),"unstarted game checkpoint accepted");
    require(resumed.restore(*checkpoint),"fresh runtime rejected native checkpoint");
    require(!resumed_tiles.ready() && resumed.display().pcm().empty(),"restore exposed stale presentation");
    for(unsigned tick=0;tick<90;++tick) {
        const auto buttons=static_cast<std::uint8_t>(tick%3 ? 0x81 : 0x42);
        const auto expected=game.update(buttons),actual=resumed.update(buttons);
        require(expected.status==NativeStepStatus::Advanced && actual.status==expected.status &&
            actual.frame==expected.frame && actual.phase==expected.phase && actual.route==expected.route &&
            actual.room==expected.room,"checkpoint continuation diverged");
        require(game.memory().cpu_ram==resumed.memory().cpu_ram &&
            game.memory().cartridge_ram==resumed.memory().cartridge_ram,"checkpoint changed RAM continuation");
        require(game.display().pixels()==resumed.display().pixels(),"checkpoint changed next-frame pixels");
        require(game.display().pcm()==resumed.display().pcm(),"checkpoint changed exact PCM continuation");
        test::verify_tiles(resumed_tiles,data->character_data(),resumed.display().pixels());
    }
    auto invalid=*checkpoint;invalid.devices.audio_fraction=600988;
    const auto unchanged=resumed.checkpoint();
    require(!resumed.restore(invalid) && resumed.memory().cpu_ram==unchanged->memory.cpu_ram &&
        resumed.session().execution()==unchanged->session.execution,"bad checkpoint mutated runtime");
    invalid=*checkpoint;invalid.memory.mapper.serial_shift=0;
    require(!resumed.restore(invalid),"bad checkpoint mapper accepted");
    invalid=*checkpoint;invalid.devices.sound.noise.shift=0;
    require(!resumed.restore(invalid),"bad checkpoint PSG accepted");
    invalid=*checkpoint;invalid.session.execution.faulted=true;
    require(!resumed.restore(invalid),"faulted checkpoint accepted");
    FrameRuntime rejected_control(data);
    require(rejected_control.restore(*unchanged),"rejection control restore failed");
    for(unsigned tick=0;tick<8;++tick) {
        require(resumed.update(0x80).status==NativeStepStatus::Advanced &&
            rejected_control.update(0x80).status==NativeStepStatus::Advanced,"rejected restore damaged execution");
        require(resumed.display().pixels()==rejected_control.display().pixels() &&
            resumed.display().pcm()==rejected_control.display().pcm() &&
            resumed.memory().cpu_ram==rejected_control.memory().cpu_ram,
            "rejected restore changed future game/video/audio");
    }
    struct DuringUpdate final : NativeFrameObserver {
        FrameRuntime& runtime;const FrameCheckpoint& state;
        DuringUpdate(FrameRuntime& r,const FrameCheckpoint& s):runtime(r),state(s){}
        void stage(NativeFrameWork) override {
            require(!runtime.checkpoint() && !runtime.restore(state),"mid-update checkpoint operation accepted");
        }
    } during(resumed,*checkpoint);
    require(resumed.update(0,&during).status==NativeStepStatus::Advanced,"checkpoint guard affected execution");
    struct FailedPresentation final : NativeFrameObserver {
        void stage(NativeFrameWork work) override {
            if(work==NativeFrameWork::Audio)throw std::runtime_error("injected presentation failure");
        }
    } failed_presentation;
    bool interrupted=false;
    try {resumed.update(0,&failed_presentation);}catch(const std::runtime_error&){interrupted=true;}
    require(interrupted && !resumed.checkpoint(),"incomplete device frame could be saved");
    require(resumed.restore(*checkpoint) && resumed.checkpoint().has_value(),"healthy checkpoint did not recover interrupted runtime");
    FrameDevices fault_display;NativeMemoryBus fault_bus(data,fault_display);NativeSession fault_session;
    fault_session.power_on(fault_bus);
    const auto route=fault_bus.read(0xFB);
    fault_bus.write(0xFB,7);
    require(fault_session.advance_owned_interrupt(fault_bus).status==NativeStepStatus::Unsupported &&
        fault_session.execution().faulted && fault_session.execution().completed_interrupts==0,
        "unsupported owned frame did not fault the session");
    fault_bus.write(0xFB,route);
    const auto failed_memory=fault_bus.snapshot();
    require(fault_session.advance_owned_interrupt(fault_bus).status==NativeStepStatus::Unsupported &&
        fault_session.advance_interrupt(fault_bus).status==NativeStepStatus::Unsupported &&
        fault_bus.state().cpu_ram==failed_memory.cpu_ram && fault_bus.state().open_bus==failed_memory.open_bus,
        "faulted session retried a partial frame");
    fault_session.power_on(fault_bus);
    struct ThrowingBus final : BootBus {
        NativeMemoryBus& bus;
        explicit ThrowingBus(NativeMemoryBus& value):bus(value) {}
        std::uint8_t read(std::uint16_t a) override {return bus.read(a);}
        void write(std::uint16_t,std::uint8_t) override {throw std::runtime_error("injected device failure");}
        void wait_for_vblank() override {bus.wait_for_vblank();}
        void set_interrupts_enabled(bool value) override {bus.set_interrupts_enabled(value);}
        void set_stack_pointer(std::uint8_t value) override {bus.set_stack_pointer(value);}
        std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,std::uint16_t a) const override {
            return bus.read_prg_bank(bank,a);
        }
    } throwing(fault_bus);
    bool threw=false;
    try {fault_session.advance_owned_interrupt(throwing);}catch(const std::runtime_error&) {threw=true;}
    require(threw && fault_session.execution().faulted && fault_session.execution().completed_interrupts==0,
        "exception left owned session resumable");
    fault_session.power_on(fault_bus);
    FrameInputSource input(fault_bus,0);
    require(!fault_session.execution().faulted &&
        fault_session.advance_owned_interrupt(fault_bus,&input).status==NativeStepStatus::Advanced,
        "reset did not recover faulted session");
}
}
int main(int argc,char** argv) {
    try {display_checks();sprite_band_checks(false);sprite_band_checks(true);input_preview_checks();background_band_checks();console_policy_checks();scrolling_fragment_checks();video_view_checks();if(argc>1)boot_checks(argv[1]);std::cout<<"Native display bands, input/console policies, video views, tile/sprite rendering and boot checks passed\n";}
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
