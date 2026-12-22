#include "cyc_maze_audio.hpp"
#include "maze_turn_audio.hpp"
#ifndef GOLGO_LOW_POWER
#include "cyc_fm_audio.hpp"
#endif
#include "cpu6502.h"
#include "hw_internal.h"
#include <cstdio>
#include <cstdint>
#include <cstdlib>
namespace golgo::host {
namespace {
FILE* trace=nullptr;
FILE* sound_trace=nullptr;
MazeTurnAudio correction;
bool enabled=false;
std::uint64_t corrected=0;
std::uint8_t (*previous)(std::uint16_t,std::uint16_t,std::uint8_t)=nullptr;
std::uint8_t observe(std::uint16_t pc,std::uint16_t address,std::uint8_t value) {
#ifndef GOLGO_LOW_POWER
    observe_fm_audio(pc,address,value);
#endif
    // Optional native-driver evidence, distinct from the turn register trace.
    // $A046 consumes the command queue; seeing an ID here proves that the
    // original sound driver received it, rather than merely a host request.
    if(sound_trace && hw.ram[0xfb]==5 && pc==0xa046 && address>=0x6e1 && address<0x700 && value) {
        std::fprintf(sound_trace,"%llu %02x %02x %u %u %u\n",static_cast<unsigned long long>(hw.cycles),value,hw.ram[0x500],hw.ram[0x501],hw.ram[0x518],hw.ram[0x519]);
        std::fflush(sound_trace);
    }
    if (trace && pc==0xA3C7 && address==0xF5 && hw.ram[0x14]==0x20) {
        std::fprintf(trace,"%llu %02x %02x %02x ",static_cast<unsigned long long>(hw.cycles),hw.ram[0x500],hw.ram[0x51a],value);
        for (unsigned i=0;i<16;++i) std::fprintf(trace,"%02x",hw.ram[0x6d0+i]);
        std::fprintf(trace," ");for (unsigned i=0;i<8;++i) std::fprintf(trace,"%02x%02x%02x%02x",hw.ram[0x700+24*i],hw.ram[0x701+24*i],hw.ram[0x703+24*i],hw.ram[0x704+24*i]);
        std::fprintf(trace,"\n");std::fflush(trace);
    }
    value=previous ? previous(pc,address,value) : value;
    // $A3D6: LDA $06D0,X in bank five's APU flush. Bit $20 is
    // a software request, cleared by the ROM before writing control/volume.
    if (hw.ram[0xfb]==5 && pc==0xA3D6 && (address==0x6d0 || address==0x6d4)) {
        const unsigned channel=(address-0x6d0)/4;
        const auto phase=hw.ram[0x500];
        const bool turn=hw.ram[0x14]==0x20 && (phase==9 || phase==10 || phase==11 || phase==6 || phase==7);
        const bool restore=turn && (hw.ram[0xf5]&(0x10u<<channel)) && !hw.ram[0x760+24*channel];
        const auto result=correction.control(channel,{value,hw.ram[address+1],hw.ram[address+2],hw.ram[address+3]},
            (hw.ram[0xf5]&(1u<<channel))!=0,restore,enabled,
            static_cast<std::uint16_t>(hw.ram[0x703+24*channel]|(hw.ram[0x704+24*channel]<<8)),hw.ram[0x701+24*channel]);
        if (result!=value) ++corrected;
        return result;
    }
    return value;
}
}
void initialize_maze_audio_trace() {if (const auto* path=std::getenv("GOLGO13_AUDIO_TRACE")) trace=std::fopen(path,"w");if (const auto* path=std::getenv("GOLGO13_SOUND_TRACE")) sound_trace=std::fopen(path,"w");previous=cyc_cpu_ram_read_policy;cyc_cpu_ram_read_policy=observe;}
void set_maze_audio_correction(bool value) {enabled=value;correction.reset();}
void reset_maze_audio_correction() {correction.reset();}
std::uint64_t maze_audio_corrected_restarts() {return corrected;}
void shutdown_maze_audio_trace() {if (cyc_cpu_ram_read_policy==observe) cyc_cpu_ram_read_policy=previous;if (trace) std::fclose(trace);if(sound_trace)std::fclose(sound_trace);trace=sound_trace=nullptr;}
}
