#include "audio_sequence.hpp"
#include "maze_room.hpp"
#include "checkpoint_codec.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
struct Bus final : BootBus {
    std::array<std::uint8_t,65536> bytes{};
    std::vector<std::pair<std::uint16_t,std::uint8_t>> output;
    std::uint8_t read(std::uint16_t at) override{return bytes[at];}
    void write(std::uint16_t at,std::uint8_t value) override{bytes[at]=value;if(at>=0x4000 && at<=0x4017)output.emplace_back(at,value);}
    void wait_for_vblank() override{}
    void set_interrupts_enabled(bool) override{}
    void set_stack_pointer(std::uint8_t) override{}
    void note(unsigned channel,unsigned remaining=7) {
        const unsigned voice=0x700+24*channel,shadow=0x6D0+channel*4;
        bytes[0xF5]|=static_cast<std::uint8_t>(0x11u<<channel);
        bytes[voice]=1;bytes[voice+1]=remaining;bytes[voice+3]=0x64;bytes[voice+4]=0xAE;
        bytes[voice+96]=0;
        bytes[shadow]=0x75;bytes[shadow+1]=8;bytes[shadow+2]=0xEF;bytes[shadow+3]=0x0B;
        output.clear();
    }
    bool restarted(unsigned channel) const {
        return std::any_of(output.begin(),output.end(),[&](auto value){return value.first==0x4003+channel*4;});
    }
};
void checks() {
    for(unsigned frame=0;frame<256;++frame) {
        MazeRoomManager maze;MazeRoomState state;state.frame_state=frame;maze.restore(state);
        const bool refresh=frame==6 || frame==7 || frame==9 || frame==10 || frame==11;
        require((maze.audio_activity()==AudioSceneActivity::MazeViewRefresh)==refresh,"Wrong typed maze audio activity");
    }
    for(unsigned channel=0;channel<2;++channel) {
        Bus bus;AudioSequenceManager audio;audio.configure_maze_turn_audio(true);
        bus.note(channel);audio.flush_apu_registers(bus,AudioSceneActivity::MazeViewRefresh);
        require(bus.restarted(channel),"First note was suppressed");
        const auto saved=audio.snapshot();
        bus.note(channel,6);audio.flush_apu_registers(bus,AudioSceneActivity::MazeViewRefresh);
        require(!bus.restarted(channel) && audio.suppressed_pulse_restarts()==1,"Redundant restore restarted pulse");
        require(bus.bytes[0x6D0+channel*4]==0x55,"Correction changed stored control/volume");
        AudioSequenceManager resumed;resumed.configure_maze_turn_audio(true);resumed.restore(saved);
        Bus repeat;repeat.note(channel,6);resumed.flush_apu_registers(repeat,AudioSceneActivity::MazeViewRefresh);
        require(repeat.output==bus.output && resumed.snapshot()==audio.snapshot(),"History restore changed next sound writes");
        bus.bytes[0xA444]=0;bus.bytes[0xA445]=0x20;bus.output.clear();
        const auto before_rejection=audio.snapshot();const auto memory_before_rejection=bus.bytes;
        require(!audio.try_advance_tick(bus,AudioSceneActivity::MazeViewRefresh) && audio.snapshot()==before_rejection &&
            bus.bytes==memory_before_rejection && bus.output.empty(),"Rejected driver scan mutated sound/history");
        for(unsigned change=0;change<7;++change) {
            audio.restore(saved);bus.note(channel,6);
            const unsigned shadow=0x6D0+channel*4,voice=0x700+channel*24;
            if(change==0)++bus.bytes[shadow+2]; // New pitch.
            if(change==1)++bus.bytes[shadow+1]; // New sweep.
            if(change==2)bus.bytes[shadow]^=0x40; // New duty.
            if(change==3)++bus.bytes[voice+3]; // New stream note at same pitch.
            if(change==4)bus.bytes[voice+1]=8; // Repeated stream reload.
            if(change==5)bus.bytes[voice+96]=1; // Genuine priority sound.
            if(change==6)bus.bytes[0xF5]&=static_cast<std::uint8_t>(~(0x10u<<channel));
            audio.flush_apu_registers(bus,AudioSceneActivity::MazeViewRefresh);
            require(bus.restarted(channel),"Real note or priority articulation suppressed");
        }
        audio.restore(saved);bus.note(channel,6);audio.flush_apu_registers(bus);
        require(bus.restarted(channel),"Ordinary scene articulation suppressed");
        audio.configure_maze_turn_audio(false);bus.note(channel,6);audio.flush_apu_registers(bus,AudioSceneActivity::MazeViewRefresh);
        require(bus.restarted(channel),"Off changed original driver writes");
        audio.configure_maze_turn_audio(true);bus.note(channel,6);audio.flush_apu_registers(bus,AudioSceneActivity::MazeViewRefresh);
        require(bus.restarted(channel),"Toggle retained stale history");
    }
}
}
int main(){try{checks();std::cout<<"Native pulse restore filtering, articulation, context, toggle and snapshot continuity passed\n";}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
