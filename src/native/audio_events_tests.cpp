#include "audio_sequence.hpp"
#include "audio_preview_bus.hpp"
#include "encounter_data_bus.hpp"
#include "frame_runtime.hpp"
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
std::vector<std::uint8_t> load(const std::string& path){
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing sound event assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
struct Observer final : AudioDriverEvents {
    std::array<AudioCommandEvent,256> commands{};
    unsigned count=0,ticks=0;
    AudioSnapshot last{};
    void command_started(AudioCommandEvent event) noexcept override {
        if(count<commands.size())commands[count]=event;
        ++count;
    }
    void tick_completed(const AudioSnapshot& state) noexcept override {++ticks;last=state;}
};
struct Bus final : BootBus {
    std::array<std::uint8_t,65536> bytes{};
    Observer events;
    unsigned io_writes=0,io_at_tick=0;
    explicit Bus(const std::vector<std::uint8_t>& program){
        std::copy_n(program.begin()+5*16384,16384,bytes.begin()+0x8000);
        std::copy_n(program.begin()+7*16384,16384,bytes.begin()+0xC000);
    }
    std::uint8_t read(std::uint16_t at) override {return bytes[at<0x2000 ? at&2047 : at];}
    void write(std::uint16_t at,std::uint8_t value) override {
        bytes[at<0x2000 ? at&2047 : at]=value;
        if(at>=0x4000 && at<=0x4017)++io_writes;
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
    void audio_command(AudioCommandEvent event) noexcept override {events.command_started(event);}
    void audio_tick(const AudioSnapshot& state) noexcept override {
        io_at_tick=io_writes;events.tick_completed(state);
    }
    std::uint16_t word(unsigned at) const {return bytes[at]|(bytes[at+1]<<8);}
};
void command_checks(const std::vector<std::uint8_t>& program){
    for(unsigned command=0;command<=0x45;++command){
        auto bus=std::make_unique<Bus>(program);AudioSequenceManager audio;
        std::uint8_t expected=command ? 0 : 255;
        if(command){
            unsigned descriptor=bus->word(0xA5A6+(command-1)*2),records=0;
            while(bus->bytes[descriptor]!=255){
                require(++records<=8 && bus->bytes[descriptor]<8,"Invalid stock descriptor");
                expected|=static_cast<std::uint8_t>(1u<<bus->bytes[descriptor]);descriptor+=3;
            }
        }
        bus->bytes[0x6E0]=1;bus->bytes[0x6E1]=command;
        require(audio.drain_commands(*bus),"Stock command rejected");
        require(bus->events.count==1 && bus->events.commands[0].command==command &&
            bus->events.commands[0].voices==expected && bus->events.ticks==0,
            "Command event missing, duplicated by preview, or incorrectly decoded");
        require(bus->bytes[0x6E0]==0,"Observer changed command drain");
    }
    auto bus=std::make_unique<Bus>(program);AudioSequenceManager audio;
    // A valid first command followed by a malformed descriptor must not leak
    // the first command through admission's isolated fast/slow executions.
    bus->bytes[0x6E0]=2;bus->bytes[0x6E1]=1;bus->bytes[0x6E2]=2;
    bus->bytes[0xA5A8]=0;bus->bytes[0xA5A9]=0x90;bus->bytes[0x9000]=8;
    const auto before=bus->bytes;
    require(!audio.drain_commands(*bus) && bus->bytes==before && bus->events.count==0,
        "Rejected queue published a command or modified live memory");
    detail::AudioPreviewBus preview(*bus);
    preview.audio_command({1,3});preview.audio_tick(audio.state());
    require(bus->events.count==0 && bus->events.ticks==0,"Preview forwarded sound events");
    bool supported=true;detail::EncounterDataBus forwarded(*bus,supported);
    forwarded.audio_command({7,5});forwarded.audio_tick(audio.state());
    require(bus->events.count==1 && bus->events.commands[0].command==7 &&
        bus->events.ticks==1,"Live forwarding view dropped sound events");
}
void tick_checks(const std::vector<std::uint8_t>& program){
    auto bus=std::make_unique<Bus>(program);AudioSequenceManager audio;
    bus->bytes[0x6E0]=1;bus->bytes[0x6E1]=1;
    require(audio.try_advance_tick(*bus),"Initial stock music tick rejected");
    require(bus->events.count==1 && bus->events.ticks==1 && bus->io_at_tick>0 &&
        bus->io_at_tick==bus->io_writes && bus->events.last==audio.snapshot(),
        "Tick event duplicated, stale, or published before sound register flush");
    for(unsigned tick=0;tick<180;++tick)require(audio.try_advance_tick(*bus),"Stock music continuation rejected");
    require(bus->events.ticks==181 && bus->events.count==1,"Driver tick confused with command start");
    bus->bytes[0xA444]=0;bus->bytes[0xA445]=0x20;
    const auto before=bus->bytes;const auto saved=audio.snapshot();const auto writes=bus->io_writes;
    require(!audio.try_advance_tick(*bus) && bus->bytes==before && audio.snapshot()==saved &&
        bus->events.ticks==181 && bus->io_writes==writes,"Rejected tick leaked presentation or writes");
}
void native_checks(const std::string& assets){
    auto image=std::make_shared<const NativeCartridgeImage>(load(assets+"/prg.bin"),load(assets+"/chr.bin"));
    FrameDevices watched,plain;Observer observer;watched.set_audio_events(&observer);
    NativeMemoryBus left(image,watched),right(image,plain);NativeSession first,second;
    first.power_on(left);second.power_on(right);
    for(unsigned frame=0;frame<360;++frame){
        watched.begin_frame();plain.begin_frame();
        const auto a=first.advance_owned_interrupt(left),b=second.advance_owned_interrupt(right);
        require(a.status==NativeStepStatus::Advanced && a.status==b.status,"Native sound fixture failed");
        watched.finish_audio();plain.finish_audio();
        require(left.state().cpu_ram==right.state().cpu_ram && first.snapshot().scene.audio==second.snapshot().scene.audio &&
            watched.pcm()==plain.pcm(),"Sound observer altered native state or canonical PSG samples");
    }
    require(observer.count>0 && observer.ticks>0,"Native interrupt path dropped typed sound events");
    const auto ticks=observer.ticks;watched.set_audio_events(nullptr);
    require(first.advance_owned_interrupt(left).status==NativeStepStatus::Advanced && observer.ticks==ticks,
        "Detached audio observer received events");
}
}
int main(int argc,char** argv){try{
    require(argc==2,"Expected assets directory");const std::string assets=argv[1];const auto program=load(assets+"/prg.bin");
    command_checks(program);tick_checks(program);native_checks(assets);
    std::cout<<"Native typed sound events: 70 commands, admission isolation, driver ticks, forwarding and canonical PCM passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
