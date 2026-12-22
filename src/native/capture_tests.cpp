#include "frame_runtime.hpp"
#include "content_assets.hpp"
#include "checkpoint_codec.hpp"
#include "display_palette.hpp"
#include "tile_test_renderer.hpp"
#include "capture_fixture.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

using namespace golgo13::native;
using namespace golgo13::decomp;
namespace {
void require(bool value,const std::string& why) {if(!value)throw std::runtime_error(why);}
std::vector<std::uint8_t> load(const std::string& path) {
    std::ifstream stream(path,std::ios::binary);require(bool(stream),"Cannot read "+path);
    return {std::istreambuf_iterator<char>(stream),std::istreambuf_iterator<char>()};
}
using Fixture=test::Fixture;
void screenshot(const std::filesystem::path& path,const FrameDevices& display,bool hud=false) {
    std::ofstream stream(path,std::ios::binary);require(bool(stream),"Cannot write capture image");
    stream<<"P6\n256 240\n255\n";
    std::array<std::uint32_t,256*240> pixels{};
    for(unsigned i=0;i<pixels.size();++i)pixels[i]=display_palette[display.pixels()[i]&511];
    if(hud)display.health_bar().paint(pixels);
    for(auto color:pixels) {
        const char rgb[]{static_cast<char>(color>>16),static_cast<char>(color>>8),static_cast<char>(color)};
        stream.write(rgb,3);
    }
    require(bool(stream),"Cannot finish capture image");
}
// Explicit little-endian value hashing, never padding-dependent object bytes.
// Covers every update, including intermediate gameplay and waveform state as
// observed through PCM. This is an equivalence check, not a save-file format.
class Digest {
public:
    std::uint64_t value=14695981039346656037ull;
    void byte(std::uint8_t v) {value^=v;value*=1099511628211ull;}
    template<class T> void array(const T& values) {for(auto v:values)byte(v);}
    void word(std::uint16_t v) {byte(v&255);byte(v>>8);}
};
struct FrameDigests {std::uint64_t state=0,view=0,full=0;};
FrameDigests digest(const NativeMemoryBus& bus,const FrameDevices& display,const NativeSession& session,bool include_audio=true,bool normalize_sprite_status=false) {
    Digest result;const auto& memory=bus.state();
    result.array(memory.cpu_ram);result.array(memory.cartridge_ram);
    result.byte(memory.mapper.control);result.byte(memory.mapper.chr_zero);result.byte(memory.mapper.chr_one);
    result.byte(memory.mapper.program);result.byte(memory.mapper.serial_shift);
    result.byte(memory.open_bus);result.byte(memory.stack_pointer);result.byte(memory.interrupts_enabled);
    const auto& video=display.video_memory().state();
    result.array(video.nametables);result.array(video.palette);result.array(video.oam);
    const auto& r=display.video_registers().state();
    result.byte(r.control);result.byte(r.mask);
    const bool split_scene=memory.cpu_ram[0xfb]==1 || memory.cpu_ram[0xfb]==5;
    result.byte(normalize_sprite_status && split_scene ? r.status&0x3f : r.status);result.byte(r.oam_address);
    result.word(r.address);result.word(r.temporary_address);result.byte(r.fine_x);
    result.byte(r.read_buffer);result.byte(r.io_latch);result.byte(r.second_write);
    result.byte(session.execution().cpu_x);
    if(include_audio) {
        result.array(display.sound_registers());
        for(auto sample:display.pcm())result.word(static_cast<std::uint16_t>(sample));
    }
    const auto fraction=[&](const EnemyDamageState& value,unsigned family,unsigned slot) {
        if(value.half_damage || value.expected_health || value.type) {
            result.byte(0xD1);result.byte(static_cast<std::uint8_t>(family));result.byte(static_cast<std::uint8_t>(slot));
            result.byte(value.half_damage);result.byte(value.expected_health);result.byte(value.type);
        }
    };
    const auto& scene=session.scene();
    for(unsigned i=0;i<16;++i)fraction(scene.room_code_zero_action().state().enemy_damage[i],0,i);
    for(unsigned i=0;i<15;++i)fraction(scene.pan_zoom().state().objects[i].enemy_damage,1,i);
    fraction(scene.pan_zoom().state().overflow_record.enemy_damage,1,15);
    for(unsigned i=0;i<15;++i)fraction(scene.maze().state().objects[i].enemy_damage,2,i);
    const auto& maze=scene.maze().state();
    if(!maze.destroyed_walls.edges().empty()) {
        result.byte(0xd2);result.word(static_cast<std::uint16_t>(maze.destroyed_walls.edges().size()));
        for(const auto& edge:maze.destroyed_walls.edges()) {
            result.word(edge.floor);result.byte(edge.x);result.byte(edge.y);result.byte(edge.axis);
        }
        result.byte(bool(maze.painted_breach));
        if(maze.painted_breach) {
            const auto& pose=*maze.painted_breach;result.word(pose.floor);result.byte(pose.x);result.byte(pose.y);result.byte(pose.facing);
        }
    }
    const auto state=result.value;
    Digest view;
    for(unsigned i=0;i<display.pixels().size();++i) {
        result.word(display.pixels()[i]);
        if(i<191*256)view.word(display.pixels()[i]);
    }
    return {state,view.value,result.value};
}
void captures(const std::string& assets,const std::string& fixture,const std::filesystem::path& output,bool serial,bool owned,bool tiles,const std::string& patch,GameplayRules rules,bool turn_audio,bool generic_context,bool health_bar,bool remember_walls) {
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    if(!patch.empty()) {
        std::string error;const auto changed=make_decensor_assets(*image,load(patch),error);
        require(bool(changed),error);image=changed;
    }
    Fixture reader(fixture);const auto count=reader.little(4);
    require(count && count<=256,"Invalid capture count");
    std::filesystem::create_directories(output);
    if(health_bar)std::filesystem::create_directories(output/"hud");
    std::ofstream trace(output/"frames.tsv");require(bool(trace),"Cannot open capture trace");
    trace<<"capture\tsequence\ttick\troute\tphase\tengine_phase\tx\tstep\n";
    std::ofstream hashes(output/"digests.tsv");require(bool(hashes),"Cannot open capture digests");
    hashes<<"capture\tsequence\ttick\troute\tdigest\tstate_digest\tview_digest\n";
    std::ofstream game_hashes(output/"game-digests.tsv");require(bool(game_hashes),"Cannot open gameplay digests");
    game_hashes<<"capture\tsequence\ttick\tdigest\n";
    std::ofstream raster_hashes(output/"raster-state-digests.tsv");require(bool(raster_hashes),"Cannot open raster comparison digests");
    raster_hashes<<"capture\tsequence\ttick\troute\tstate_digest\n";
    std::filesystem::create_directories(output/"raster-state");
    std::uint64_t corrected=0;
    unsigned frames=0;std::uint32_t routes=0;std::array<bool,256> phases{};
    for(unsigned capture=0;capture<count;++capture) {
        double logic_seconds=0,display_seconds=0,audio_seconds=0;
        const auto name=reader.name();const auto incoming_x=reader.byte();reader.byte();
        NativeMemoryState memory;reader.array(memory.cpu_ram);reader.array(memory.cartridge_ram);
        memory.mapper.control=reader.byte();memory.mapper.chr_zero=reader.byte();
        memory.mapper.chr_one=reader.byte();memory.mapper.program=reader.byte();
        NativePpuMemoryState video;reader.array(video.nametables);reader.array(video.palette);reader.array(video.oam);
        NativePpuRegisterState registers;
        registers.control=reader.byte();registers.mask=reader.byte();registers.status=reader.byte();registers.oam_address=reader.byte();
        registers.address=reader.little(2);registers.temporary_address=reader.little(2);
        registers.second_write=reader.byte()!=0;registers.fine_x=reader.byte();registers.read_buffer=reader.byte();
        // Controlled frame-boundary adoption, not full FCEUX resumption. The
        // beam, controller shift phase and prior audio history are not imported.
        for(unsigned sequence=0;sequence<2;++sequence) {
            TileFrame tile_frame;
            FrameDevices display;NativeMemoryBus bus(image,display);NativeSession session;
            FrameDevices gpu_display;NativeMemoryBus gpu_bus(image,gpu_display);NativeSession gpu_session;
            FrameDevices resumed_display;NativeMemoryBus resumed_bus(image,resumed_display);NativeSession resumed_session;
            display.configure_health_bar(health_bar);gpu_display.configure_health_bar(health_bar);
            require(bus.configure_gameplay_rules(rules) && gpu_bus.configure_gameplay_rules(rules) &&
                resumed_bus.configure_gameplay_rules(rules),"Invalid capture gameplay policy");
            if(tiles) {
                gpu_display.set_tile_output(&tile_frame,false);
                require(gpu_bus.restore(memory) && gpu_display.restore_video(video,registers),"Invalid tile fixture");
                gpu_session.adopt_machine_state(gpu_bus,incoming_x);
                gpu_session.configure_maze_turn_audio(turn_audio);
                gpu_session.configure_remember_maze_walls(remember_walls);
            }
            require(bus.restore(memory),name+": invalid captured memory");
            require(display.restore_video(video,registers),name+": invalid captured video");
            session.adopt_machine_state(bus,incoming_x);
            session.configure_maze_turn_audio(turn_audio);resumed_session.configure_maze_turn_audio(turn_audio);
            session.configure_remember_maze_walls(remember_walls);resumed_session.configure_remember_maze_walls(remember_walls);
            for(unsigned tick=0;tick<256;++tick) {
                bus.clear_gameplay_events();gpu_bus.clear_gameplay_events();resumed_bus.clear_gameplay_events();
                const std::uint8_t input=sequence ? static_cast<std::uint8_t>((1u<<(4+(tick/16)%4)) |
                    ((tick%8)==0 ? 1 : 0) | ((tick%16)==15 ? 2 : 0)) : 0;
                display.buttons(input);display.begin_frame();
                const auto mark=[&](const char* step) {
                    const auto& ram=bus.state().cpu_ram;
                    trace<<capture<<'\t'<<sequence<<'\t'<<tick<<'\t'<<unsigned(ram[0xFB])<<'\t'<<unsigned(ram[0x14])
                        <<'\t'<<unsigned(ram[0x500])<<'\t'<<unsigned(session.execution().cpu_x)<<'\t'<<step<<'\n';trace.flush();
                };
                mark("logic");
                const auto incoming_route=bus.state().cpu_ram[0xFB];
                const auto before_logic=std::chrono::steady_clock::now();
                FrameInputSource frame_input(bus,input);
                session.seed_protected_resources(bus);
                const auto result=owned ? (generic_context ? session.advance_owned_interrupt(static_cast<BootBus&>(bus),&frame_input) : session.advance_owned_interrupt(bus,&frame_input)) :
                    session.advance_interrupt(bus,serial ? nullptr : &frame_input);
                const auto before_display=std::chrono::steady_clock::now();
                const auto& ram=bus.state().cpu_ram;
                require(result.status==NativeStepStatus::Advanced,name+" sequence "+std::to_string(sequence)+
                    " tick "+std::to_string(tick)+" unsupported route/phase "+std::to_string(ram[0xFB])+"/"+std::to_string(ram[0x14]));
                mark("display");display.finish_frame(bus);const auto before_audio=std::chrono::steady_clock::now();
                display.finish_health_bar(session.scene().vitals().state().health,ram[0xFB],ram[0x14]);
                mark("audio");display.finish_audio();const auto end_audio=std::chrono::steady_clock::now();++frames;
                game_hashes<<capture<<'\t'<<sequence<<'\t'<<tick<<'\t'<<std::hex<<digest(bus,display,session,false).full<<std::dec<<'\n';
                if(tiles) {
                    gpu_display.buttons(input);gpu_display.begin_frame();FrameInputSource gpu_input(gpu_bus,input);
                    gpu_session.seed_protected_resources(gpu_bus);
                    const auto gpu_result=generic_context ? gpu_session.advance_owned_interrupt(static_cast<BootBus&>(gpu_bus),&gpu_input) : gpu_session.advance_owned_interrupt(gpu_bus,&gpu_input);
                    require(gpu_result.status==NativeStepStatus::Advanced,
                        "Tile-only execution failed");
                    gpu_display.finish_frame(gpu_bus);gpu_display.finish_audio();
                    gpu_display.finish_health_bar(gpu_session.scene().vitals().state().health,ram[0xFB],ram[0x14]);
                    const auto& cpu_hud=display.health_bar().rectangles();const auto& gpu_hud=gpu_display.health_bar().rectangles();
                    require(cpu_hud.size()==gpu_hud.size(),"Tile-only HUD command count differs");
                    for(unsigned i=0;i<cpu_hud.size();++i)require(cpu_hud[i].x==gpu_hud[i].x && cpu_hud[i].y==gpu_hud[i].y &&
                        cpu_hud[i].width==gpu_hud[i].width && cpu_hud[i].height==gpu_hud[i].height && cpu_hud[i].color==gpu_hud[i].color,
                        "Tile-only HUD command differs");
                    require(digest(gpu_bus,gpu_display,gpu_session).state==digest(bus,display,session).state,
                        "Tile-only execution changed game/video/audio state");
                    require(gpu_bus.gameplay_events()==bus.gameplay_events(),"Tile-only execution changed accepted gameplay events");
                    test::verify_tiles(tile_frame,image->character_data(),display.pixels());
                }
                // Resume every annotated context after 128 real updates, when
                // envelopes, waveform phases and fractional audio timing are
                // live. Compare every remaining update with uninterrupted play.
                if(tick==127) {
                    const FrameCheckpoint checkpoint{bus.snapshot(),session.snapshot(),display.snapshot()};
                    const auto file=encode_checkpoint(checkpoint,image->identity());
                    if(turn_audio || remember_walls) {
                        std::ofstream saved(output/(std::to_string(capture)+"-"+std::to_string(sequence)+"-128.g13s"),std::ios::binary);
                        saved.write(reinterpret_cast<const char*>(file.data()),file.size());saved.flush();
                        require(bool(saved),"Cannot export controlled native checkpoint fixture");
                        auto normalized=checkpoint;
                        if(normalized.memory.cpu_ram[0xfb]==1 || normalized.memory.cpu_ram[0xfb]==5)normalized.devices.registers.status&=0x3f;
                        const auto normalized_file=encode_checkpoint(normalized,image->identity());
                        std::ofstream raster_saved(output/"raster-state"/(std::to_string(capture)+"-"+std::to_string(sequence)+"-128.g13s"),std::ios::binary);
                        raster_saved.write(reinterpret_cast<const char*>(normalized_file.data()),normalized_file.size());
                        require(bool(raster_saved),"Cannot export raster comparison checkpoint");
                    }
                    FrameCheckpoint decoded;std::string error;
                    require(decode_checkpoint(file,image->identity(),decoded,error),"Native save decode failed: "+error);
                    require(resumed_bus.restore(decoded.memory) && resumed_display.restore(decoded.devices),
                        "Native continuation snapshot rejected");
                    resumed_session.restore(decoded.session);
                } else if(tick>127) {
                    resumed_display.buttons(input);resumed_display.begin_frame();
                    FrameInputSource resumed_input(resumed_bus,input);
                    resumed_session.seed_protected_resources(resumed_bus);
                    const auto continued=generic_context ? resumed_session.advance_owned_interrupt(static_cast<BootBus&>(resumed_bus),&resumed_input) : resumed_session.advance_owned_interrupt(resumed_bus,&resumed_input);
                    require(continued.status==NativeStepStatus::Advanced && continued.interrupt && result.interrupt &&
                        continued.interrupt->stage_completed==result.interrupt->stage_completed,
                        "Native continuation failed or changed a stage event");
                    resumed_display.finish_frame(resumed_bus);resumed_display.finish_audio();
                    require(digest(resumed_bus,resumed_display,resumed_session).full==digest(bus,display,session).full,
                        "Native continuation changed game/video/PCM state");
                    require(resumed_bus.gameplay_events()==bus.gameplay_events(),"Continuation replayed or lost gameplay events");
                }
                logic_seconds+=std::chrono::duration<double>(before_display-before_logic).count();
                display_seconds+=std::chrono::duration<double>(before_audio-before_display).count();
                audio_seconds+=std::chrono::duration<double>(end_audio-before_audio).count();
                const auto hash=digest(bus,display,session);
                raster_hashes<<capture<<'\t'<<sequence<<'\t'<<tick<<'\t'<<unsigned(incoming_route)<<'\t'
                    <<digest(bus,display,session,true,true).state<<'\n';
                hashes<<capture<<'\t'<<sequence<<'\t'<<tick<<'\t'<<unsigned(incoming_route)<<'\t'
                    <<hash.full<<'\t'<<hash.state<<'\t'<<hash.view<<'\n';
                require(ram[0xFB]<32,"Invalid trace route");
                routes|=1u<<ram[0xFB];phases[ram[0x14]]=true;
                require(std::all_of(display.pixels().begin(),display.pixels().end(),[](auto p){return p<512;}),"Invalid display color index");
                if(tick==0 || tick==255)screenshot(output/(std::to_string(capture)+"-"+std::to_string(sequence)+"-"+std::to_string(tick)+".ppm"),display);
                if(health_bar && (tick==0 || tick==255))screenshot(output/"hud"/(std::to_string(capture)+"-"+std::to_string(sequence)+"-"+std::to_string(tick)+".ppm"),display,true);
            }
            corrected+=session.scene().audio().suppressed_pulse_restarts();
        }
        std::cout<<"Native capture advanced: "<<capture<<" "<<name<<" logic_seconds="<<logic_seconds
            <<" display_seconds="<<display_seconds<<" audio_seconds="<<audio_seconds<<'\n';
    }
    require(reader.done(),"Trailing capture fixture bytes");
    if(turn_audio)require(corrected>0,"Maze turn policy never suppressed a captured redundant restart");
    std::cout<<"Native capture updates="<<frames<<" contexts="<<count<<" routes="<<routes
        <<" distinct_phase_bytes="<<std::count(phases.begin(),phases.end(),true)
        <<" corrected_pulse_restarts="<<corrected<<'\n';
}
}
int main(int argc,char** argv) {
    try {
        require(argc>=4,"Expected assets, storage fixture, output, optional --serial/--owned/--tiles and --decensor IPS");
        bool serial=false,owned=false,tiles=false,turn_audio=false,generic_context=false,health_bar=false,remember_walls=false;std::string patch;GameplayRules rules;
        for(int i=4;i<argc;++i) {
            const std::string flag=argv[i];
            if(flag=="--serial")serial=true;
            else if(flag=="--owned")owned=true;
            else if(flag=="--tiles")owned=tiles=true;
            else if(flag=="--maze-turn-audio")turn_audio=true;
            else if(flag=="--health-bar")health_bar=true;
            else if(flag=="--remember-walls")remember_walls=true;
            else if(flag=="--generic-context")generic_context=owned=true;
            else if(flag=="--decensor" && i+1<argc)patch=argv[++i];
            else if(flag=="--rules" && i+4<argc) {
                const auto health=std::stoul(argv[++i]),ammo=std::stoul(argv[++i]),passive=std::stoul(argv[++i]),challenge=std::stoul(argv[++i]);
                require(health<=2 && ammo<=2 && passive<=1 && challenge<=1,"Invalid capture policy values");
                rules={static_cast<CounterProtection>(health),static_cast<CounterProtection>(ammo),passive!=0,challenge!=0,rules.difficulty};
            }
            else if(flag=="--difficulty" && i+1<argc) {
                const auto mode=std::stoul(argv[++i]);require(mode<3,"Invalid capture difficulty");rules.difficulty=static_cast<Difficulty>(mode);
            }
            else throw std::runtime_error("Unknown capture option: "+flag);
        }
        captures(argv[1],argv[2],argv[3],serial,owned,tiles,patch,rules,turn_audio,generic_context,health_bar,remember_walls);
    }
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
