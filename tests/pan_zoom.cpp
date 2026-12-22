#include "scene_controller.hpp"
#include "native_session.hpp"
#include "native_memory_bus.hpp"
#include "native_controller_ports.hpp"
#include "native_ppu_memory.hpp"
#include "native_ppu_registers.hpp"
#include "gameplay.hpp"
#include "frame_flow.hpp"
#include "banked_preview_bus.hpp"
#include "encounter.hpp"
#include "encounter_data_bus.hpp"
#include "encounter_script_dispatch.hpp"
#include "scene_ppu_dispatch.hpp"
#include "pan_zoom_room_tables.hpp"
#include "opening_frame_dispatch.hpp"
#include "captured_ppu_bus.hpp"
#include "ppu_stream_oracle.hpp"
#include "ppu_stream.hpp"
#include "scene_effect_assets.hpp"
#include "room_assets.hpp"
#include "room_tile_assets.hpp"
#include "panorama_assets.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <iostream>

using namespace golgo13::decomp;
namespace {
void expect_at(bool value, int line) {
    if (!value) throw std::runtime_error("pan/zoom fixture failed at line " + std::to_string(line));
}
#define expect(value) expect_at((value), __LINE__)
class MemoryBus : public BootBus {
public:
    ExecutionContract helper_contract = ExecutionContract::AtomicAdmission;
    ExecutionContract execution_contract() const noexcept override {return helper_contract;}
    const SceneEffectAssets* owned_scene_effects = nullptr;
    const RoomAssets* owned_rooms = nullptr;
    const RoomTileAssets* owned_room_tiles = nullptr;
    const PanoramaAssets* owned_panoramas = nullptr;
    bool trace_program_reads = false;
    unsigned program_reads = 0;
    mutable unsigned program_view_reads = 0;
    const SceneEffectAssets* scene_effect_assets() const noexcept override { return owned_scene_effects; }
    const RoomAssets* room_assets(std::uint8_t bank) const noexcept override { return mapped == bank ? owned_rooms : nullptr; }
    const RoomTileAssets* room_tile_assets(std::uint8_t bank) const noexcept override { return mapped == bank ? owned_room_tiles : nullptr; }
    const PanoramaAssets* panorama_assets(std::uint8_t bank) const noexcept override { return mapped == bank ? owned_panoramas : nullptr; }
    std::array<std::uint8_t,65536> memory{};
    std::array<std::uint8_t,16384> bank_one{}, bank_two{}, bank_four{}, bank_five{}, bank_six{};
    std::shared_ptr<const std::array<std::uint8_t,16384>> bank_zero, bank_three;
    std::vector<std::pair<std::uint16_t,std::uint8_t>> writes;
    std::uint8_t mapped = 2, serial = 0, bits = 0;
    unsigned hardware_reads = 0;
    unsigned sprite_waits = 0, elapsed_cycles = 0;
    bool use_controller_samples = false;
    bool mirror_cpu_ram = false;
    bool trace_unsafe_sources = false;
    unsigned unsafe_source_reads = 0;
    std::array<std::array<std::uint8_t,8>,2> controller_samples{};
    std::array<unsigned,2> controller_cursors{};
    unsigned controller_reads = 0;
    bool expose_prg_banks = true;
    std::optional<std::uint16_t> unavailable_prg_address;
    std::optional<std::uint8_t> observed_x;
    std::uint8_t read(std::uint16_t address) override {
        if (trace_program_reads && address >= 0x8000) ++program_reads;
        if (trace_unsafe_sources && ((address>=0x2000 && address<0x6000) ||
                (address<0x2000 && (address&0x7FF)>=0x100 && (address&0x7FF)<0x200)))
            ++unsafe_source_reads;
        if (mirror_cpu_ram && address < 0x2000) return memory[address & 0x7FF];
        if (address == 0x4016 || address == 0x4017) {
            ++controller_reads;
            if (use_controller_samples) {
                const unsigned port = address - 0x4016;
                return controller_samples[port][controller_cursors[port]++ & 7];
            }
        }
        if (address >= 0x8000 && address < 0xC000 && mapped==0 && bank_zero)
            return (*bank_zero)[address-0x8000];
        if (address >= 0x8000 && address < 0xC000 && mapped==3 && bank_three)
            return (*bank_three)[address-0x8000];
        if (address >= 0x8000 && address < 0xC000)
            return (mapped == 6 ? bank_six : mapped == 5 ? bank_five : mapped == 4 ? bank_four : mapped == 1 ? bank_one : bank_two)[address-0x8000];
        if (address >= 0x2000 && address < 0x4000) ++hardware_reads;
        return memory[address];
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        writes.emplace_back(address,value);
        if (mirror_cpu_ram && address < 0x2000) { memory[address & 0x7FF]=value; return; }
        if (use_controller_samples && address == 0x4016 && value == 1) controller_cursors = {};
        if (address == 0xFFFF) {
            serial |= (value & 1) << bits;
            if (++bits == 5) { mapped = serial & 15; serial = bits = 0; }
        } else memory[address] = value;
    }
    void wait_for_vblank() override {}
    void wait_for_sprite_zero_hit() override { ++sprite_waits; }
    void elapse_cpu_cycles(std::uint16_t cycles) override { elapsed_cycles += cycles; }
    std::optional<std::uint8_t> cpu_x() const override { return observed_x; }
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank, std::uint16_t address) const override {
        if (trace_program_reads) ++program_view_reads;
        if (!expose_prg_banks || unavailable_prg_address==address || address<0x8000 || address>=0xC000)
            return std::nullopt;
        if (bank==1) return bank_one[address-0x8000];
        if (bank==0 && bank_zero) return (*bank_zero)[address-0x8000];
        if (bank==3 && bank_three) return (*bank_three)[address-0x8000];
        if (bank==2) return bank_two[address-0x8000];
        if (bank==4) return bank_four[address-0x8000];
        if (bank==5) return bank_five[address-0x8000];
        if (bank==6) return bank_six[address-0x8000];
        return std::nullopt;
    }
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};
class ReadbackMemoryBus final : public MemoryBus {
public:
    explicit ReadbackMemoryBus(const MemoryBus& source) : MemoryBus(source) {}
    std::array<std::uint8_t,0x4000> vram{};
    std::uint16_t ppu_address = 0;
    std::uint8_t ppu_buffer = 0xEF;
    bool high_next = true;
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t address) const override {
        return vram[address & 0x3FFF];
    }
    std::uint8_t read(std::uint16_t address) override {
        const auto value = MemoryBus::read(address);
        if (address == 0x2002) high_next = true;
        if (address != 0x2007) return value;
        const auto result = ppu_buffer;
        ppu_buffer = vram[ppu_address & 0x3FFF];
        ppu_address = static_cast<std::uint16_t>((ppu_address + ((memory[0x2000]&4) ? 32 : 1)) & 0x3FFF);
        return result;
    }
    void write(std::uint16_t address, std::uint8_t value) override {
        MemoryBus::write(address,value);
        if (address == 0x2006) {
            ppu_address = high_next ? static_cast<std::uint16_t>((value & 63) << 8) :
                static_cast<std::uint16_t>((ppu_address & 0x3F00) | value);
            high_next = !high_next;
        } else if (address == 0x2007) {
            vram[ppu_address & 0x3FFF] = value;
            ppu_address = static_cast<std::uint16_t>((ppu_address + ((memory[0x2000]&4) ? 32 : 1)) & 0x3FFF);
        }
    }
};

struct NoAudioCalls final : AudioCall {
    unsigned count = 0;
    void call(BootBus&,std::uint16_t) override { ++count; }
};
struct NoGameplayCalls final : GameplayCall {
    unsigned count = 0;
    void call(BootBus&,std::uint16_t) override { ++count; }
};
void load_rom(MemoryBus& bus, const char* path) {
    std::ifstream rom(path,std::ios::binary); expect(bool(rom));
    auto bank_zero=std::make_shared<std::array<std::uint8_t,16384>>();
    auto bank_three=std::make_shared<std::array<std::uint8_t,16384>>();
    rom.seekg(16); rom.read(reinterpret_cast<char*>(bank_zero->data()),16384);
    rom.seekg(16+3*16384); rom.read(reinterpret_cast<char*>(bank_three->data()),16384);
    bus.bank_zero=bank_zero; bus.bank_three=bank_three;
    rom.seekg(16+1*16384); rom.read(reinterpret_cast<char*>(bus.bank_one.data()),16384);
    rom.seekg(16+2*16384); rom.read(reinterpret_cast<char*>(bus.bank_two.data()),16384);
    rom.seekg(16+5*16384); rom.read(reinterpret_cast<char*>(bus.bank_five.data()),16384);
    rom.seekg(16+4*16384); rom.read(reinterpret_cast<char*>(bus.bank_four.data()),16384);
    rom.seekg(16+6*16384); rom.read(reinterpret_cast<char*>(bus.bank_six.data()),16384);
    rom.seekg(16+7*16384); rom.read(reinterpret_cast<char*>(bus.memory.data()+0xC000),16384);
    expect(bool(rom));
}
// Small instruction oracle, sharing the maze fixture's instruction semantics.
// Palette lookup, PPU packet parsing and audio use independently tested
// primitives; bank-two descriptor, decoder and setup control flow execute
// original instructions. Nested HUD calls use the translated helper; the
// --hud-rom test enters $C929 directly to check it independently.
// CPU-stack bookkeeping is excluded.
void run_rom(BootBus& bus, std::uint16_t entry = 0x8B2D,
                          std::vector<std::uint16_t>* delay_counts = nullptr, std::uint8_t* final_x = nullptr,
                          std::uint8_t initial_x = 0, std::uint16_t* live_tail_stop = nullptr,
                          std::uint16_t stop_pc = 0, bool* ended_interrupt = nullptr,
                          bool bank_five_frame = false, bool pause_frame = false,
                          bool bank_three_frame = false, unsigned instruction_limit = 200000,
                          bool independent_audio = false, bool* dispatch_cycle = nullptr,
                          unsigned* unsafe_metadata_reads = nullptr,
                          unsigned* unsafe_stream_reads = nullptr,
                          bool stop_on_unsafe = false,
                          unsigned* unsafe_stack_accesses = nullptr,
                          std::vector<std::uint16_t>* observed_stack_writes = nullptr,
                          std::uint16_t* final_pc = nullptr,
                          unsigned* unsafe_bound_voice_accesses = nullptr,
                          unsigned stop_dispatch_after = 0,
                          bool* unknown_maze_event_target = nullptr,
                          bool* unknown_maze_attack_target = nullptr) {
    std::uint16_t pc = entry;
    std::uint8_t a = 0, x = initial_x, y = 0;
    bool carry = false, zero = false, negative = false, overflow = false, measuring_delay = false;
    unsigned elapsed_delay = 0;
    std::vector<std::uint16_t> returns;
    std::vector<std::size_t> return_data_depths;
    std::vector<std::uint8_t> pushed_values; // PHA/PLA, excluding CPU-stack bookkeeping.
    std::set<std::vector<std::uint8_t>> dispatch_states;
    unsigned dispatch_samples = 0;
    unsigned inline_dispatch_visits = 0;
    const auto fetch = [&]() { return bus.read(pc++); };
    const auto word = [&]() {
        const auto lo = fetch();
        return static_cast<std::uint16_t>(lo | (fetch() << 8));
    };
    const auto indirect = [&](std::uint8_t zp) {
        return static_cast<std::uint16_t>(bus.read(zp) |
            (bus.read(static_cast<std::uint8_t>(zp + 1)) << 8));
    };
    const auto branch = [&](bool take) {
        const int offset = fetch();
        const auto before = pc;
        if (take) pc = static_cast<std::uint16_t>(pc + (offset < 128 ? offset : offset - 256));
        if (measuring_delay)
            elapsed_delay += take ? 3 + ((before & 0xFF00) != (pc & 0xFF00)) : 2;
    };
    const auto load = [&](std::uint8_t value) {
        a = value; zero = a == 0; negative = (a & 0x80) != 0;
    };
    const auto add = [&](std::uint8_t value) {
        const unsigned sum = unsigned(a) + value + carry;
        carry = sum > 255;
        load(static_cast<std::uint8_t>(sum));
    };
    const auto subtract = [&](std::uint8_t value) {
        const int difference = int(a) - value - !carry;
        carry = difference >= 0;
        load(static_cast<std::uint8_t>(difference));
    };
    for (unsigned steps = 0; steps < instruction_limit; ++steps) {
        if (unknown_maze_attack_target && entry==0x8D25 && pc==0x8E33) {
            const auto target=static_cast<std::uint16_t>(bus.read(0x6D)|(bus.read(0x6E)<<8));
            switch (target) {
            case 0x8E90: case 0x8E92: case 0x8E9C:
            case 0x8EA8: case 0x8EB4: case 0x8EBE: break;
            default: *unknown_maze_attack_target=true; return;
            }
        }
        if (dispatch_cycle && entry==0x8D25 && pc==0x8D9A) {
            // The ROM back edge repeats the load without TAX. Witness
            // identical original CPU contexts independently of admission.
            const std::vector<std::uint8_t> key{a,x,y,static_cast<std::uint8_t>(carry),
                static_cast<std::uint8_t>(zero),static_cast<std::uint8_t>(negative)};
            if (!dispatch_states.insert(key).second) { *dispatch_cycle=true; return; }
        }
        if (unknown_maze_event_target && pc==0x85B4 && (entry==0x96EA || entry==0x9603)) {
            const auto target=static_cast<std::uint16_t>(bus.read(0x6D)|(bus.read(0x6E)<<8));
            switch (target) {
            case 0x85D3: case 0x85D8: case 0x85DF: case 0x85E6: case 0x85ED:
            case 0x85F4: case 0x860D: case 0x861D: case 0x8629: case 0x8657:
            case 0x866A: case 0x8680: case 0x86AB: case 0x86B4: break;
            default: *unknown_maze_event_target=true; return;
            }
        }
        if (dispatch_cycle && pc==0x971A && (entry==0x96EA || entry==0x9603)) {
            const std::vector<std::uint8_t> key{a,x,y,static_cast<std::uint8_t>(carry),
                static_cast<std::uint8_t>(zero),static_cast<std::uint8_t>(negative)};
            if (!dispatch_states.insert(key).second) { *dispatch_cycle=true; return; }
        }
        if (dispatch_cycle && entry==0x8AD3 && pc==0x8B09) {
            // The original search writes nothing between visits. Record
            // original CPU contexts to witness a byte-Y search cycle.
            const std::vector<std::uint8_t> key{a,x,y,static_cast<std::uint8_t>(carry),
                static_cast<std::uint8_t>(zero),static_cast<std::uint8_t>(negative)};
            if (!dispatch_states.insert(key).second) { *dispatch_cycle=true; return; }
        }
        if (dispatch_cycle && entry==0x9975 && pc==0x9982) {
            // Original $9975 writes only PPU ports and reads immutable PRG.
            // A repeated CPU command-boundary context proves a control-flow
            // cycle independently of the native decoder's visited-Y plan.
            const std::vector<std::uint8_t> key{a,x,y,static_cast<std::uint8_t>(carry),
                static_cast<std::uint8_t>(zero),static_cast<std::uint8_t>(negative)};
            if (!dispatch_states.insert(key).second) { *dispatch_cycle=true; return; }
        }
        if (dispatch_cycle && ((entry==0xA000 || entry==0xC0E6) ? pc==0xA019 : entry == 0xA0C9 ? (pc==0xA105 || pc==0xA237) : entry == 0xA044 ? pc==0xA07C : entry == 0x8010 ?
                (pc == 0x826E || pc == 0x80E2 || pc == 0x80FF) : pc == 0x8D8B) &&
            (entry != 0x8010 || (++dispatch_samples & 15) == 0)) {
            // Independent instruction-level cycle witness, including CPU
            // flags and both abstract stacks. Never used as native admission.
            // Bank-six snapshots sample every 16 visits. A repeated sampled
            // full state is still an exact witness; every finite cycle will
            // eventually repeat at that sampling phase as well.
            std::vector<std::uint8_t> key;
            key.push_back(static_cast<std::uint8_t>(pc));
            key.push_back(static_cast<std::uint8_t>(pc >> 8));
            for (unsigned address = 0; address < 2048; ++address)
                key.push_back(bus.read(static_cast<std::uint16_t>(address)));
            for (const auto value : {a, x, y, static_cast<std::uint8_t>(carry),
                    static_cast<std::uint8_t>(zero), static_cast<std::uint8_t>(negative),
                    static_cast<std::uint8_t>(overflow)}) key.push_back(value);
            key.push_back(static_cast<std::uint8_t>(returns.size()));
            for (const auto address : returns) {
                key.push_back(static_cast<std::uint8_t>(address));
                key.push_back(static_cast<std::uint8_t>(address >> 8));
            }
            for (const auto depth : return_data_depths) {
                key.push_back(static_cast<std::uint8_t>(depth));
                key.push_back(static_cast<std::uint8_t>(depth >> 8));
            }
            key.insert(key.end(), pushed_values.begin(), pushed_values.end());
            if (!dispatch_states.insert(std::move(key)).second) {
                *dispatch_cycle = true; return;
            }
        }
        if (entry==0xC081 && delay_counts && pc==0x805F) {
            bus.wait_for_sprite_zero_hit(); pc=0x8069;
            overflow=true; negative=false; zero=(a & 0x40)==0;
        }
        if (bank_five_frame && pc==0xC000) {
            const auto reset=reset_entry(bus);
            if (final_x) *final_x=reset.cpu_x;
            return; // Bootstrap primitive has separate tests.
        }
        if ((bank_five_frame || pause_frame) && bus.read(pc)==0x2C && bus.read(pc+1)==2 &&
            bus.read(pc+2)==0x20 && bus.read(pc+3)==0x70 && bus.read(pc+4)==0xFB &&
            bus.read(pc+5)==0x2C && bus.read(pc+6)==2 && bus.read(pc+7)==0x20 &&
            bus.read(pc+8)==0x50 && bus.read(pc+9)==0xFB) {
            bus.wait_for_sprite_zero_hit(); pc=static_cast<std::uint16_t>(pc+10);
            overflow=true; negative=false; zero=(a & 0x40)==0;
        }
        if (stop_dispatch_after!=0 && pc==0xA476 && ++inline_dispatch_visits==stop_dispatch_after) {
            if (final_pc) *final_pc=pc;
            return; // Observe the loaded target before executing unknown code.
        }
        if (stop_pc!=0 && pc==stop_pc) {
            if (final_x!=nullptr) *final_x=x;
            if (final_pc) *final_pc=pc;
            return;
        }
        if (live_tail_stop != nullptr && (pc == 0x811B || pc == 0x815F)) {
            *live_tail_stop = pc;
            if (final_x != nullptr) *final_x = x;
            return;
        }
        if (pc == 0x813F && !pause_frame && !bank_three_frame) { elapsed_delay = 0; measuring_delay = true; }
        if (pause_frame && (pc==0x8021 || pc==0x8094)) {
            elapsed_delay=0; measuring_delay=true;
        }
        if (pause_frame && measuring_delay && (pc==0x8026 || pc==0x809E)) {
            bus.elapse_cpu_cycles(static_cast<std::uint16_t>(elapsed_delay)); measuring_delay=false;
        }
        if (bank_five_frame && (pc==0x85E9 || pc==0x847D)) {
            elapsed_delay=0; measuring_delay=true;
        }
        if (bank_five_frame && measuring_delay && (pc==0x85F3 || pc==0x8482)) {
            bus.elapse_cpu_cycles(static_cast<std::uint16_t>(elapsed_delay)); measuring_delay=false;
        }
        if (pc == 0x8144 && measuring_delay) {
            bus.elapse_cpu_cycles(static_cast<std::uint16_t>(elapsed_delay)); measuring_delay = false;
        }
        if (pc == 0xC596) {
            // The $9F7C RAM program tail-jumps to the already-tested MMC1
            // primitive. Run that primitive, then return to its host caller.
            write_mmc1_prg_bank(bus, bus.read(0x00FB));
            if (returns.empty()) return;
            pc = returns.back(); returns.pop_back(); return_data_depths.pop_back();
            continue;
        }
        if (delay_counts != nullptr && (pc == 0x8075 || pc == 0x808A)) {
            elapsed_delay = 0;
            measuring_delay = true;
        }
        if (measuring_delay && (pc == 0x807F || pc == 0x808F)) {
            delay_counts->push_back(static_cast<std::uint16_t>(elapsed_delay));
            measuring_delay = false;
        }
        const auto opcode = fetch();
        if (measuring_delay) {
            if (opcode == 0xA2 || opcode == 0xA0 || opcode == 0x88 || opcode == 0xCA)
                elapsed_delay += 2;
            else
                expect(opcode == 0xD0); // Branch cycles are counted when resolved.
        }
        switch (opcode) {
        case 0x78: bus.set_interrupts_enabled(false); break; // SEI
        case 0x58: bus.set_interrupts_enabled(true); break; // CLI
        case 0x9A: bus.set_stack_pointer(x); break; // TXS
        case 0xD8: break; // CLD; arithmetic in this NES oracle is already binary.
        case 0xEA: break; // NOP
        case 0x48: pushed_values.push_back(a); break;
        case 0x68:
            if (!returns.empty() && pushed_values.size()==return_data_depths.back()) {
                // A return word is above A/X saved by an outer interrupt.
                // Direct-timer/stop handlers discard their immediate JSR
                // word, not those older saved register values.
                const auto address=static_cast<std::uint16_t>(returns.back()-1);
                returns.pop_back(); return_data_depths.pop_back();
                pushed_values.push_back(static_cast<std::uint8_t>(address >> 8));
                pushed_values.push_back(static_cast<std::uint8_t>(address));
            }
            expect(!pushed_values.empty()); load(pushed_values.back()); pushed_values.pop_back(); break;
        case 0xAD: load(bus.read(word())); break;
        case 0xA5: load(bus.read(fetch())); break;
        case 0xB5: load(bus.read(static_cast<std::uint8_t>(fetch()+x))); break;
        case 0xA9: load(fetch()); break;
        case 0xB1: {
            const auto pointer = fetch();
            const auto address = static_cast<std::uint16_t>(indirect(pointer) + y);
            if (unsafe_bound_voice_accesses && (pointer==2 || pointer==4 || pointer==8 || pointer==0xF0 || pointer==0x0A ||
                    (entry==0x8AD3 && (pointer==0x60 || pointer==0x62 || pointer==0x64)) ||
                    ((entry==0x96EA || entry==0x9603) && (pointer==0x60 || pointer==0x62 || pointer==0x64)) ||
                    (entry==0x9868 && pointer==0x60) ||
                    ((entry==0xC711 || entry==0xC77C || entry==0xCFC2 || entry==0xD042) &&
                     (pointer==0x2C || pointer==0x20 || pointer==0x22 || pointer==0xF6))) &&
                ((address>=0x2000 && address<0x6000) ||
                 (address<0x2000 && (address&0x7FF)>=0x100 && (address&0x7FF)<0x200))) {
                ++*unsafe_bound_voice_accesses; return;
            }
            if (unsafe_stack_accesses && (pointer == 2 || pointer == 4 || pointer == 8 || pointer == 0xF0 || pointer == 0x0A) &&
                ((address >= 0x2000 && address < 0x6000) ||
                 (address < 0x2000 && (address & 0x7FF) >= 0x100 && (address & 0x7FF) < 0x200))) {
                ++*unsafe_stack_accesses; return;
            }
            if (stop_on_unsafe && (pointer == 0 || pointer == 2) &&
                ((address >= 0x2000 && address < 0x6000) ||
                 (address < 0x2000 && (address & 0x7FF) >= 0x100 && (address & 0x7FF) < 0x200))) {
                if (pointer == 2 && unsafe_metadata_reads) ++*unsafe_metadata_reads;
                if (pointer == 0 && unsafe_stream_reads) ++*unsafe_stream_reads;
                return;
            }
            if (unsafe_metadata_reads && pointer == 2 &&
                ((address >= 0x2000 && address < 0x6000) ||
                 (address < 0x2000 && (address & 0x7FF) >= 0x100 && (address & 0x7FF) < 0x200)))
                ++*unsafe_metadata_reads;
            if (unsafe_stream_reads && pointer == 0 &&
                ((address >= 0x2000 && address < 0x6000) ||
                 (address < 0x2000 && (address & 0x7FF) >= 0x100 && (address & 0x7FF) < 0x200)))
                ++*unsafe_stream_reads;
            load(bus.read(address)); break;
        }
        case 0xBD: {
            const auto address=static_cast<std::uint16_t>(word()+x);
            if (unsafe_bound_voice_accesses && entry==0xCF13 &&
                (pc==0xCF22 || pc==0xCF27) && address>=0x180 && address<0x200) {
                ++*unsafe_bound_voice_accesses; return;
            }
            load(bus.read(address)); break;
        }
        case 0xB9: load(bus.read(static_cast<std::uint16_t>(word() + y))); break;
        case 0x85: bus.write(fetch(), a); break;
        case 0x86: bus.write(fetch(), x); break;
        case 0x84: bus.write(fetch(), y); break;
        case 0x95: bus.write(static_cast<std::uint8_t>(fetch() + x), a); break;
        case 0x9D: bus.write(static_cast<std::uint16_t>(word() + x), a); break;
        case 0x99: bus.write(static_cast<std::uint16_t>(word() + y), a); break;
        case 0x8D: bus.write(word(), a); break;
        case 0x8E: bus.write(word(), x); break;
        case 0x8C: bus.write(word(), y); break;
        case 0x81: { const auto zp = static_cast<std::uint8_t>(fetch()+x); bus.write(indirect(zp), a); break; }
        case 0x91: {
            const auto pointer = fetch();
            const auto address = static_cast<std::uint16_t>(indirect(pointer) + y);
            if (unsafe_bound_voice_accesses && (pointer==0xF0 || pointer==8) &&
                (address>=0x2000 || ((address&0x7FF)>=0x100 && (address&0x7FF)<0x200))) {
                ++*unsafe_bound_voice_accesses; return;
            }
            if (unsafe_stack_accesses && pointer == 8 &&
                (address >= 0x2000 || ((address & 0x7FF) >= 0x100 && (address & 0x7FF) < 0x200))) {
                ++*unsafe_stack_accesses; return;
            }
            if (observed_stack_writes && pointer == 8) observed_stack_writes->push_back(address);
            bus.write(address,a); break;
        }
        case 0xA0: y = fetch(); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xA4: y = bus.read(fetch()); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xB4: y = bus.read(static_cast<std::uint8_t>(fetch()+x)); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xA2: x = fetch(); zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xAE: x = bus.read(word()); zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xA6: x = bus.read(fetch()); zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xAC: y = bus.read(word()); zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xBC: y = bus.read(static_cast<std::uint16_t>(word()+x));
            zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xBE: x = bus.read(static_cast<std::uint16_t>(word()+y));
            zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xAA: x = a; zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0x98: load(y); break;
        case 0x8A: load(x); break;
        case 0xA8: y = a; zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0x29: load(static_cast<std::uint8_t>(a & fetch())); break;
        case 0x25: load(static_cast<std::uint8_t>(a & bus.read(fetch()))); break;
        case 0x06: { const auto address=fetch(); const auto value=bus.read(address);
            carry=(value & 0x80)!=0;
            const auto shifted=static_cast<std::uint8_t>(value << 1); bus.write(address,shifted);
            zero=shifted==0; negative=(shifted & 0x80)!=0; break; }
        case 0x2D: load(static_cast<std::uint8_t>(a & bus.read(word()))); break;
        case 0x05: load(static_cast<std::uint8_t>(a | bus.read(fetch()))); break;
        case 0x15: load(static_cast<std::uint8_t>(a | bus.read(static_cast<std::uint8_t>(fetch()+x)))); break;
        case 0x49: load(static_cast<std::uint8_t>(a ^ fetch())); break;
        case 0x45: load(static_cast<std::uint8_t>(a ^ bus.read(fetch()))); break;
        case 0x09: load(static_cast<std::uint8_t>(a | fetch())); break;
        case 0x11: { const auto pointer=fetch();
            const auto address=static_cast<std::uint16_t>(bus.read(pointer) |
                (bus.read(static_cast<std::uint8_t>(pointer+1)) << 8));
            const auto effective=static_cast<std::uint16_t>(address+y);
            if (unsafe_bound_voice_accesses && ((effective>=0x2000 && effective<0x6000) ||
                    (effective<0x2000 && (effective&0x7FF)>=0x100 && (effective&0x7FF)<0x200))) {
                ++*unsafe_bound_voice_accesses; return;
            }
            load(static_cast<std::uint8_t>(a | bus.read(static_cast<std::uint16_t>(address+y)))); break; }
        case 0x0D: load(static_cast<std::uint8_t>(a | bus.read(word()))); break;
        case 0x1D: load(static_cast<std::uint8_t>(a | bus.read(static_cast<std::uint16_t>(word()+x)))); break;
        case 0x19: load(static_cast<std::uint8_t>(a | bus.read(static_cast<std::uint16_t>(word()+y)))); break;
        case 0x24: { const auto value=bus.read(fetch());
            zero=(a & value)==0; overflow=(value & 0x40)!=0; negative=(value & 0x80)!=0; break; }
        case 0x2C: { const auto value = bus.read(word());
            zero = (a & value) == 0; overflow = (value & 0x40) != 0; negative=(value & 0x80)!=0; break; }
        case 0xC9: { const auto value = fetch(); carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xC5: { const auto value = bus.read(fetch()); carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xCD: { const auto value = bus.read(word()); carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xD1: {
            const auto address=static_cast<std::uint16_t>(indirect(fetch())+y);
            if (unsafe_bound_voice_accesses && ((address>=0x2000 && address<0x6000) ||
                    (address<0x2000 && (address&0x7FF)>=0x100 && (address&0x7FF)<0x200))) {
                ++*unsafe_bound_voice_accesses; return;
            }
            const auto value = bus.read(address);
            carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xDD: { const auto value = bus.read(static_cast<std::uint16_t>(word()+x));
            carry = a >= value; zero = a == value;
            negative = (static_cast<std::uint8_t>(a-value) & 0x80) != 0; break; }
        case 0xE0: { const auto value = fetch(); carry = x >= value; zero = x == value;
            negative = (static_cast<std::uint8_t>(x-value) & 0x80) != 0; break; }
        case 0xEC: { const auto value = bus.read(word()); carry = x >= value; zero = x == value;
            negative = (static_cast<std::uint8_t>(x-value) & 0x80) != 0; break; }
        case 0xC0: { const auto value = fetch(); carry = y >= value; zero = y == value;
            negative = (static_cast<std::uint8_t>(y-value) & 0x80) != 0; break; }
        case 0xCC: { const auto value = bus.read(word()); carry = y >= value; zero = y == value;
            negative = (static_cast<std::uint8_t>(y-value) & 0x80) != 0; break; }
        case 0x0A: carry = (a & 0x80) != 0; load(static_cast<std::uint8_t>(a << 1)); break;
        case 0x2A: { const bool old_carry = carry; carry = (a & 0x80) != 0;
            load(static_cast<std::uint8_t>((a << 1) | old_carry)); break; }
        case 0x26:
        case 0x2E: { const auto address=opcode==0x26 ? std::uint16_t(fetch()) : word();
            const auto value=bus.read(address);
            const auto shifted=static_cast<std::uint8_t>((value << 1) | carry);
            carry=(value & 0x80)!=0; bus.write(address,shifted);
            zero=shifted==0; negative=(shifted & 0x80)!=0; break; }
        case 0x16: { const auto address = static_cast<std::uint8_t>(fetch()+x);
            const auto value = bus.read(address); carry = (value & 0x80) != 0;
            const auto result = static_cast<std::uint8_t>(value << 1); bus.write(address, result);
            zero = result == 0; negative = (result & 0x80) != 0; break; }
        case 0x4A: carry = (a & 1) != 0; load(static_cast<std::uint8_t>(a >> 1)); break;
        case 0x6A: { const bool old_carry=carry; carry=(a & 1)!=0;
            load(static_cast<std::uint8_t>((a >> 1) | (old_carry ? 0x80 : 0))); break; }
        case 0x7E: { const auto address=static_cast<std::uint16_t>(word()+x);
            const auto value=bus.read(address);
            const auto rotated=static_cast<std::uint8_t>((value >> 1) | (carry ? 0x80 : 0));
            carry=(value & 1)!=0; bus.write(address,rotated);
            zero=rotated==0; negative=(rotated & 0x80)!=0; break; }
        case 0x66: { const auto address=fetch(); const auto value=bus.read(address);
            const auto rotated=static_cast<std::uint8_t>((value >> 1) | (carry ? 0x80 : 0));
            carry=(value & 1)!=0; bus.write(address,rotated);
            zero=rotated==0; negative=(rotated & 0x80)!=0; break; }
        case 0x46: { const auto address=fetch(); const auto value=bus.read(address);
            carry=(value & 1)!=0;
            const auto shifted=static_cast<std::uint8_t>(value >> 1);
            bus.write(address,shifted); zero=shifted==0; negative=false; break; }
        case 0x65: add(bus.read(fetch())); break;
        case 0x75: add(bus.read(static_cast<std::uint8_t>(fetch()+x))); break;
        case 0x6D: add(bus.read(word())); break;
        case 0x71: add(bus.read(static_cast<std::uint16_t>(indirect(fetch()) + y))); break;
        case 0x7D: add(bus.read(static_cast<std::uint16_t>(word()+x))); break;
        case 0x79: add(bus.read(static_cast<std::uint16_t>(word()+y))); break;
        case 0x69: add(fetch()); break;
        case 0xE5: subtract(bus.read(fetch())); break;
        case 0xE9: subtract(fetch()); break;
        case 0xED: subtract(bus.read(word())); break;
        case 0xF9: subtract(bus.read(static_cast<std::uint16_t>(word()+y))); break;
        case 0xF1: subtract(bus.read(static_cast<std::uint16_t>(indirect(fetch())+y))); break;
        case 0x38: carry = true; break;
        case 0x18: carry = false; break;
        case 0xC8: ++y; zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0x88: --y; zero = y == 0; negative = (y & 0x80) != 0; break;
        case 0xCA: --x; zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xE8: ++x; zero = x == 0; negative = (x & 0x80) != 0; break;
        case 0xCE: { const auto address = word(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) - 1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xC6: { const auto address = fetch(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) - 1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xE6: { const auto address = fetch(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) + 1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xF6: { const auto address = static_cast<std::uint8_t>(fetch()+x);
            const auto value = static_cast<std::uint8_t>(bus.read(address)+1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xEE: { const auto address = word(); const auto value =
            static_cast<std::uint8_t>(bus.read(address) + 1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xDE: { const auto address = static_cast<std::uint16_t>(word()+x);
            const auto value = static_cast<std::uint8_t>(bus.read(address)-1);
            bus.write(address, value); zero = value == 0; negative = (value & 0x80) != 0; break; }
        case 0xF0: branch(zero); break;
        case 0xD0: branch(!zero); break;
        case 0xB0: branch(carry); break;
        case 0x90: branch(!carry); break;
        case 0x10: branch(!negative); break;
        case 0x30: branch(negative); break;
        case 0x70: branch(overflow); break;
        case 0x50: branch(!overflow); break;
        case 0x4C: pc = word(); break;
        case 0x6C: { const auto pointer = word();
            if (pointer==0x304) {
                // $8D9F pushes a synthetic RTS address before its JMP.
                // Keep that return on the oracle's host call stack.
                expect(pushed_values.size()>=2);
                const auto low=pushed_values.back(); pushed_values.pop_back();
                const auto high=pushed_values.back(); pushed_values.pop_back();
                returns.push_back(static_cast<std::uint16_t>((low | (high << 8))+1));
                return_data_depths.push_back(pushed_values.size());
            }
            pc = static_cast<std::uint16_t>(bus.read(pointer) |
                (bus.read(static_cast<std::uint16_t>((pointer & 0xFF00) |
                    ((pointer + 1) & 0xFF))) << 8)); break; }
        case 0x20: {
            const auto target = word();
            if (target == 0xC929) {
                HudManager hud; hud.import_legacy_state(bus);
                hud.advance(bus, bus.read(0x14), bus.read(0x10), static_cast<std::uint16_t>(bus.read(0x3A) | (bus.read(0x3B) << 8)));
                if (bus.read(0x14) != 7) x = (bus.read(0x10) & 1) ? 0x10 : 0;
            } else if (target == 0xC294) {
                bus.wait_for_sprite_zero_hit();
            } else if (target == 0xC0E6 && !independent_audio) {
                AudioSequenceManager audio; audio.import_legacy_state(bus); NoAudioCalls calls;
                expect(audio.advance_mapped_tick(bus, bank_five_frame || pause_frame || bank_three_frame || entry==0xC081 || entry==0xC9F9 || entry==0x568 ? bus.read(0xFB) : 2, calls)==AudioTickResult::Complete);
                expect(calls.count == 0);
                x = 0x10; // Separately checked against actual $A3C7 below.
            } else if (bank_five_frame && target==0x8467) {
                const bool waits=bus.read(0xFB)!=0 && (bus.read(0xFE) & 0x18)==0x18;
                OpeningEngineManager opening; opening.import_legacy_state(bus);
                opening.advance_title_sprite_split(bus);
                if (waits) { x=0; load(0); }
            } else if (target == 0xC100) {
                // Lower-level PPU packet parsing is independently tested;
                // this fixture proves ROM control flow between those calls.
                std::uint8_t final_packet_x=x;
                const bool effect_stream=pc==0x0008 || pc==0xD8FE;
                const bool pause_stream=pause_frame && (pc==0x83D8 || pc==0x8405 || pc==0x840A);
                const bool opening_stream=bank_five_frame && (pc==0x0521 || pc==0x90D6 ||
                    pc==0x8AC1 || pc==0x97A9 || pc==0x94AF || pc==0x9A62 || pc==0x9DA4 ||
                    pc==0x9D28 || pc==0x899A || pc==0x9D66 || pc==0x9DDC);
                const bool maze_stream=bus.read(0xFB)==4 && (pc==0x9077 || pc==0x907D ||
                    pc==0x90AD || pc==0x0523 || pc==0xA117 || pc==0xA147 || pc==0x9027 ||
                    pc==0x9A2F || pc==0x9F42 || pc==0x9F53 || pc==0x9F68 || pc==0x9F79 ||
                    pc==0xBD83 || pc==0xBD8F || pc==0xBD95 || pc==0xBF2D || pc==0xAD36 ||
                    pc==0xA6F9 || pc==0xA820 || pc==0xA825);
                if (entry==0x87BA || entry==0x87FF || entry==0x8EE9 || entry==0x9A73 || entry==0x9963 || effect_stream || pause_stream || opening_stream || maze_stream)
                    final_packet_x=golgo13::test::run_original_ppu(bus,pc,0xC100,effect_stream || pause_stream || opening_stream || maze_stream);
                else upload_ppu_command_stream(bus, pc,&final_packet_x);
                if (bank_five_frame || pause_frame || bank_three_frame || entry==0xC081 || entry==0x9A73 || entry==0x9963 || maze_stream) x=final_packet_x;
                pc = static_cast<std::uint16_t>(pc + 2);
            } else if (target == 0xA464) {
                // This inline dispatcher consumes its JSR word even when
                // the surrounding interrupt has saved A/X with PHA.
                const auto address=static_cast<std::uint16_t>(pc-1);
                pushed_values.push_back(static_cast<std::uint8_t>(address>>8));
                pushed_values.push_back(static_cast<std::uint8_t>(address));
                pc=target;
            } else if (target == 0xC598) {
                write_mmc1_prg_bank(bus, a);
                load(static_cast<std::uint8_t>(a >> 4));
            } else {
                returns.push_back(pc); return_data_depths.push_back(pushed_values.size()); pc = target;
            }
            break;
        }
        case 0x60:
            if (returns.empty()) {
                if (final_pc) *final_pc=static_cast<std::uint16_t>(pc-1);
                if (final_x) *final_x = x;
                if (ended_interrupt) *ended_interrupt = false;
                return;
            }
            pc = returns.back(); returns.pop_back(); return_data_depths.pop_back(); break;
        case 0x40:
            if (final_pc) *final_pc=static_cast<std::uint16_t>(pc-1);
            if (final_x != nullptr) *final_x=x;
            if (ended_interrupt) *ended_interrupt = true;
            return; // Fixture ends before CPU stack/PC restoration.
        default: throw std::runtime_error("unexpected opcode " + std::to_string(opcode) +
            " at decimal address " + std::to_string(pc-1) + " in maze fixture oracle");
        }
    }
    throw std::runtime_error("maze fixture ROM oracle did not terminate at "+std::to_string(pc));
}

void compare(const MemoryBus& native, const MemoryBus& reference, const std::string& label) {
    if (native.memory != reference.memory || native.writes != reference.writes || native.mapped != reference.mapped ||
        native.sprite_waits != reference.sprite_waits || native.elapsed_cycles != reference.elapsed_cycles ||
        native.controller_reads != reference.controller_reads) {
        unsigned address=0, index=0;
        while (address<65536 && native.memory[address]==reference.memory[address]) ++address;
        while (index<native.writes.size() && index<reference.writes.size() && native.writes[index]==reference.writes[index]) ++index;
        std::string trace;
        for (unsigned i=index; i<index+8; ++i) {
            trace+=" ["+std::to_string(i)+":";
            if (i<native.writes.size()) trace+=std::to_string(native.writes[i].first)+"="+std::to_string(native.writes[i].second);
            trace+="/";
            if (i<reference.writes.size()) trace+=std::to_string(reference.writes[i].first)+"="+std::to_string(reference.writes[i].second);
            trace+="]";
        }
        throw std::runtime_error(label+" mismatch at memory/write "+std::to_string(address)+"/"+std::to_string(index)+
            (index<native.writes.size() && index<reference.writes.size() ?
                " native/reference "+std::to_string(native.writes[index].first)+":"+std::to_string(native.writes[index].second)+
                "/"+std::to_string(reference.writes[index].first)+":"+std::to_string(reference.writes[index].second) : "")+trace);
    }
}
}
void check_camera_helpers(const MemoryBus& seed) {
    const auto compare_motion = [&](MemoryBus& native) {
        auto reference = std::make_unique<MemoryBus>(native);
        PanZoomManager pan; pan.import_legacy_state(native);
        pan.move_camera(native, native.memory[0x10B]);
        run_rom(*reference, 0xC5FF);
        compare(native, *reference, "camera motion");
    };
    for (const std::uint8_t coarse : {0,3,0xFF})
    for (unsigned fine = 0; fine < 256; ++fine)
    for (unsigned buttons = 0; buttons < 16; ++buttons)
    for (const std::uint8_t speed : {0,1}) {
        auto native = std::make_unique<MemoryBus>(seed);
        native->memory[0x18]=coarse; native->memory[0x19]=static_cast<std::uint8_t>(fine);
        native->memory[0x238]=0x40; native->memory[0x101]=speed;
        native->memory[0x10B]=static_cast<std::uint8_t>((buttons << 4) | 0x0F);
        compare_motion(*native);
    }
    for (unsigned vertical = 0; vertical < 256; ++vertical)
    for (const std::uint8_t y : {0,0x17,0x18,0x87,0x88,0xFF})
    for (const std::uint8_t buttons : {0x10,0x20,0x30})
    for (const std::uint8_t speed : {0,0x80}) {
        auto native = std::make_unique<MemoryBus>(seed);
        native->memory[0x1A]=static_cast<std::uint8_t>(vertical);
        native->memory[0x238]=y; native->memory[0x101]=speed; native->memory[0x10B]=buttons;
        compare_motion(*native);
    }
    for (const std::uint8_t coarse : {0,1,2,3,4,0xFE,0xFF})
    for (unsigned fine = 0; fine < 256; ++fine) {
        auto native = std::make_unique<MemoryBus>(seed);
        native->memory[0x18]=coarse; native->memory[0x19]=static_cast<std::uint8_t>(fine);
        auto reference = std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native); pan.update_scroll_indicators(*native);
        run_rom(*reference, 0xC85F); compare(*native, *reference, "scroll indicators");
    }
    for (unsigned request = 0; request < 256; ++request)
    for (const std::uint8_t code : {0,1,0x20,0xEB,0xFF}) {
        auto native = std::make_unique<MemoryBus>(seed);
        if ((request & 15) != 8) native->memory[0x4A0+(request & 15)] = code;
        native->memory[0x4A8]=static_cast<std::uint8_t>(request);
        auto reference = std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native); pan.advance_target_hud(*native);
        run_rom(*reference, 0x90B0); compare(*native, *reference, "target HUD request");
        auto exported = std::make_unique<MemoryBus>(); pan.export_legacy_state(*exported);
        for (unsigned address=0x4A0; address<0x4B0; ++address)
            expect(exported->memory[address] == native->memory[address]);
    }
}

void check_scroll_cache(const MemoryBus& seed) {
    for (unsigned room=0x50; room<=0x69; ++room)
    for (const std::uint8_t coarse : {0,1,3,0xFF})
    for (unsigned band=0; band<16; ++band)
    for (const std::uint8_t marker : {1,2})
    for (unsigned family=0; family<3; ++family) {
        auto native=std::make_unique<MemoryBus>(seed);
        const unsigned descriptor=0x1150+4*(room-0x50);
        const auto stream=static_cast<std::uint16_t>(native->bank_two[descriptor] | (native->bank_two[descriptor+1] << 8));
        native->memory[0x2C]=static_cast<std::uint8_t>(stream);
        native->memory[0x2D]=static_cast<std::uint8_t>(stream >> 8);
        native->memory[0x18]=coarse; native->memory[0x19]=static_cast<std::uint8_t>(band << 4);
        native->memory[0x15]=marker; native->memory[0x111]=static_cast<std::uint8_t>(family);
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomPaletteManager palette; palette.import_legacy_state(*native);
        palette.prepare_pan_zoom_tile_lookup(*native,stream,coarse,native->memory[0x19],static_cast<std::uint8_t>(family));
        run_rom(*reference,0xC711); compare(*native,*reference,"pan/zoom column lookup");
    }
    for (unsigned pattern=0; pattern<256; ++pattern) {
        for (unsigned selector=0; selector<13; ++selector) {
            auto native=std::make_unique<MemoryBus>(seed);
            native->memory[0x20]=0; native->memory[0x21]=0x90;
            native->memory[0x22]=0x10; native->memory[0x23]=0x90;
            native->memory[0x112]=static_cast<std::uint8_t>(selector);
            for (unsigned i=0;i<24;++i) native->bank_two[0x1000+i]=static_cast<std::uint8_t>(pattern+i*31);
            auto reference=std::make_unique<MemoryBus>(*native);
            RoomPaletteManager palette; palette.import_legacy_state(*native);
            palette.decode_pan_zoom_tile_rows(*native,static_cast<std::uint8_t>(selector));
            run_rom(*reference,0xC77C); compare(*native,*reference,"pan/zoom tile decoder");
        }
        for (const std::uint8_t fine : {0,0x10}) {
            auto native=std::make_unique<MemoryBus>(seed);
            native->memory[0x20]=0; native->memory[0x21]=0x90;
            native->memory[0x22]=0x10; native->memory[0x23]=0x90; native->memory[0x19]=fine;
            for (unsigned i=0;i<24;++i) native->bank_two[0x1000+i]=static_cast<std::uint8_t>(pattern+i*31);
            auto reference=std::make_unique<MemoryBus>(*native);
            RoomPaletteManager palette; palette.import_legacy_state(*native);
            palette.merge_scroll_band_attributes(*native,fine);
            run_rom(*reference,0xC7F6); compare(*native,*reference,"pan/zoom attributes");
        }
    }
    // Execute the actual bank-five flush, proving the continuation X=$10
    // used by activation, independently of the full-driver fixture hook.
    for (unsigned pattern=0; pattern<256; ++pattern) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=5;
        for (unsigned i=0;i<16;++i) native->memory[0x6D0+i]=static_cast<std::uint8_t>(pattern+i*19);
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native); audio.flush_apu_registers(*native);
        std::uint8_t final_x=0; run_rom(*reference,0xA3C7,nullptr,&final_x);
        compare(*native,*reference,"audio flush continuation"); expect(final_x==0x10);
    }
}

void check_live_vitals(const MemoryBus& seed) {
    const auto damage = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneController scene;
        const auto x=scene.advance_bank_two_object_damage(native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0x83C7,nullptr,&expected_x,0xA7);
        compare(native,*reference,"object damage"); expect(*x==expected_x);
        expect(scene.vitals().state().health == (native.memory[0x38] | (native.memory[0x39] << 8)));
    };
    for (unsigned room=0x50;room<=0x69;++room)
    for (unsigned region=0;region<3;++region)
    for (unsigned health=0;health<256;++health)
    for (const std::uint8_t high : {0,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x14]=0x13; native->memory[0x17]=static_cast<std::uint8_t>(room);
        native->memory[0x301]=1; native->memory[0x310]=0xC1;
        native->memory[0x312]=region==0 ? 0x80 : 0;
        native->memory[0x317]=0; native->memory[0x31E]=region==2 ? 0x80 : 0;
        native->memory[0x38]=static_cast<std::uint8_t>(health); native->memory[0x39]=high;
        damage(*native);
    }
    for (unsigned position=0;position<256;++position) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        native->memory[0x301]=1; native->memory[0x310]=0xC1;
        native->memory[0x312]=static_cast<std::uint8_t>(position);
        native->memory[0x317]=0; native->memory[0x31E]=0;
        damage(*native);
    }
    for (unsigned value=0;value<256;++value)
    for (const std::uint8_t count : {0,1,15})
    for (const std::uint8_t type : {0xC0,0xC1}) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x14]=0x13; native->memory[0x17]=static_cast<std::uint8_t>(value);
        native->memory[0x301]=count;
        for (unsigned slot=0;slot<count;++slot) {
            native->memory[0x310+16*slot]=type;
            native->memory[0x312+16*slot]=static_cast<std::uint8_t>(value+slot);
            native->memory[0x317+16*slot]=static_cast<std::uint8_t>(value);
            native->memory[0x31E + 16*slot]=static_cast<std::uint8_t>(value*7);
        }
        damage(*native);
    }
    for (unsigned health=0;health<256;++health)
    for (const std::uint8_t high : {0,1,0xFF})
    for (const std::uint8_t latch : {0,1,0x80,0xFF})
    for (const std::uint8_t x : {0,0xFF})
    for (const std::uint8_t queue : {0,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x38]=static_cast<std::uint8_t>(health); native->memory[0x39]=high;
        native->memory[0x4A9]=latch; native->memory[0x6E0]=queue;
        auto reference=std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        GameplayVitalsManager vitals; vitals.import_legacy_state(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        pan.advance_health_warning(*native,vitals,audio,x);
        run_rom(*reference,0x8882,nullptr,nullptr,x); compare(*native,*reference,"health warning");
    }
}

void check_special_countdown(const MemoryBus& seed) {
    const auto countdown = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneController scene;
        const auto x=scene.advance_bank_two_special_countdown(native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0x8938,nullptr,&expected_x,0xA7);
        compare(native,*reference,"special countdown"); expect(*x==expected_x);
    };
    for (unsigned value=0;value<256;++value)
    for (const std::uint8_t status : {0,1,0x80})
    for (const std::uint8_t remaining : {0,1,0xFF})
    for (const std::uint8_t variant : {0,6,0x86,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x497]=status; native->memory[0x49A]=static_cast<std::uint8_t>(value);
        native->memory[0x49B]=static_cast<std::uint8_t>(value*3);
        native->memory[0x49C]=static_cast<std::uint8_t>(value*7);
        native->memory[0x49D]=static_cast<std::uint8_t>(value*11);
        native->memory[0x49E]=remaining; native->memory[0x4AA]=variant;
        countdown(*native);
    }
    for (unsigned value=0;value<256;++value)
    for (const std::uint8_t ones : {0,1})
    for (const std::uint8_t high : {0,1,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x497]=0; native->memory[0x49A]=59;
        native->memory[0x49B]=ones; native->memory[0x49C]=static_cast<std::uint8_t>(value);
        native->memory[0x49D]=high; native->memory[0x49E]=1; native->memory[0x4AA]=1;
        countdown(*native);
    }
}

void check_failure_tail(const MemoryBus& seed) {
    for (const std::uint8_t room : {0x50,0x69})
    for (const std::uint8_t status : {0,1,0x80,0xFF})
    for (unsigned timer=0;timer<256;++timer)
    for (const std::uint16_t health : {0,1,0x100,0x1FF})
    for (const std::uint8_t remaining : {0,1})
    for (const std::uint8_t variant : {6,0x86}) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x14]=0x13; native->memory[0x17]=room; native->memory[0x497]=status;
        native->memory[0x498]=static_cast<std::uint8_t>(timer);
        native->memory[0x38]=static_cast<std::uint8_t>(health); native->memory[0x39]=static_cast<std::uint8_t>(health >> 8);
        native->memory[0x49E]=remaining; native->memory[0x4AA]=variant;
        native->memory[0x10]=static_cast<std::uint8_t>(timer);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene;
        const auto x=scene.advance_bank_two_health_tail(*native,0xAB);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0x8882,nullptr,nullptr,0xAB);
        run_rom(*reference,0x88AA,nullptr,&expected_x,0xAB);
        compare(*native,*reference,"health/failure tail"); expect(*x==expected_x);
    }
}

std::uint8_t compare_oam_allocation_prefix(MemoryBus& native, bool snapshot=false) {
    auto reference=std::make_unique<MemoryBus>(native);
    SceneController scene;
    const auto result=scene.allocate_pan_zoom_object_oam(native);
    expect(result.has_value());
    std::uint8_t expected_x=0;
    // Execute the unchanged prefix, stopping before the object dispatcher.
    run_rom(*reference,0x8D00,nullptr,&expected_x,0xA7,nullptr,0x8D81);
    compare(native,*reference,"byte-count OAM allocation");
    expect(*result==expected_x && native.hardware_reads==0 && native.controller_reads==0);
    const auto& state=scene.pan_zoom().state();
    expect(state.source==0x310 && state.destination==(native.memory[2] | native.memory[3]<<8) &&
        state.object_list_work==native.memory[0x303] && state.object_count==native.memory[0x301]);
    for (unsigned offset=0;offset<16;++offset)
        expect(state.overflow_record.byte(offset)==native.memory[0x400+offset]);
    if (snapshot) {
        SceneController restored; restored.restore(scene.snapshot());
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        for (unsigned address=0x300;address<0x410;++address)
            expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0;address<4;++address)
            expect(exported->memory[address]==native.memory[address]);
    }
    return *result;
}

void check_oam_allocation_bytes(const MemoryBus& seed, bool dispatch_only = false, bool exclusive = false) {
    unsigned compared=0, rejected=0, dispatches=0;
    const auto prepare = [&](std::uint8_t count,std::uint8_t rotor,std::uint8_t cursor) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        if(exclusive)native->helper_contract=ExecutionContract::ExclusiveUpdate;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x300]=2; native->memory[0x301]=count; native->memory[0x303]=rotor;
        native->memory[0xC34B]=cursor;
        for (unsigned record=0;record<16;++record) {
            const unsigned base=0x310+16*record;
            for (unsigned offset=0;offset<16;++offset) native->memory[base+offset]=0;
            native->memory[base+3]=0xA7; // Record sixteen is not part of the fifteen-slot clear.
        }
        return native;
    };
    if (!dispatch_only) {
    for (unsigned count=0;count<256;++count)
    for (unsigned rotor=0;rotor<256;++rotor)
    for (unsigned pattern=0;pattern<2;++pattern) {
        auto native=prepare(static_cast<std::uint8_t>(count),static_cast<std::uint8_t>(rotor),
            static_cast<std::uint8_t>(count+17*rotor));
        for (unsigned record=0;record<16;++record) {
            constexpr std::uint8_t flags[]{0,1,0x0F,0x10,0xFF};
            const unsigned base=0x310+16*record;
            native->memory[base]=pattern==0 || (record & 1)==0 ? 0x40 : 0xC0;
            native->memory[base+4]=pattern==0 ? 0x10 : flags[(record+count)%5];
            native->memory[base+5]=static_cast<std::uint8_t>((record+rotor)%3);
        }
        const bool snapshot=(count==0 || count==15 || count==16 || count==255) &&
            (rotor==0 || rotor==15 || rotor==16 || rotor==254 || rotor==255);
        compare_oam_allocation_prefix(*native,snapshot); ++compared;
    }
    for (const std::uint8_t raw_record : {0,15,16,31,32,127,128,254})
    for (const std::uint8_t cursor : {0,1,0x3F,0xFC,0xFF})
    for (unsigned flags=0;flags<256;++flags)
    for (const std::uint8_t graphic : {0,0x80})
    for (const std::uint8_t type : {0x40,0xC0}) {
        auto native=prepare(255,static_cast<std::uint8_t>(raw_record-1),cursor);
        for (unsigned record=0;record<16;++record) native->memory[0x310+16*record]=0x40;
        const auto selected=0x310+16*(raw_record & 15);
        native->memory[selected]=type;
        native->memory[selected+4]=static_cast<std::uint8_t>(flags);
        native->memory[selected+5]=graphic;
        compare_oam_allocation_prefix(*native,flags==0xFF && cursor==0xFF); ++compared;
    }
    for (unsigned render=0;render<256;++render)
    for (const std::uint8_t count : {0,16,31,255})
    for (const std::uint8_t rotor : {0,15,16,254,255}) {
        auto native=prepare(count,rotor,0x20);
        native->memory[0x300]=static_cast<std::uint8_t>(render);
        for (unsigned record=0;record<16;++record) {
            native->memory[0x310+16*record]=0xC0;
            native->memory[0x314+16*record]=2;
            native->memory[0x315+16*record]=1;
        }
        compare_oam_allocation_prefix(*native); ++compared;
    }
    }
    for (const std::uint8_t count : {16,31,255}) {
        auto native=prepare(count,0,0x20);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene;
        const auto result=scene.advance_pan_zoom_objects(*native);
        std::uint8_t expected_x=0; run_rom(*reference,0x8D00,nullptr,&expected_x);
        expect(result && *result==expected_x);
        compare(*native,*reference,"formerly rejected wrapped object dispatch");
        ++dispatches;
        // Count alone is supported. Keep an independent atomic negative
        // case whose wrapped header selects the actual non-ROM target $00FF.
        native=prepare(count,0,0x20); native->memory[0x300]=0xCB;
        const auto memory=native->memory;
        expect(!scene.advance_pan_zoom_objects(*native));
        expect((exclusive ? !native->writes.empty() : native->memory==memory && native->writes.empty()) && native->mapped==1 &&
            native->hardware_reads==0 && native->controller_reads==0);
        ++rejected;
    }
    std::cout << compared << " byte-count OAM allocation prefixes matched ROM; " << rejected
              << (exclusive ? " unknown-header rejections propagate partial failure; " : " unknown-header rejections remain atomic; ")
              << dispatches << " wrapped dispatches matched ROM\n";
}

void check_bank_one_allocation(const MemoryBus& seed) {
    const auto compare_allocation = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        // Stop at the real allocation pass's dispatch boundary; object
        // handlers are tested/translated separately, not replaced with NOPs.
        const auto saved=reference->bank_one[0xD81]; reference->bank_one[0xD81]=0x60;
        SceneController scene; const auto x=scene.allocate_pan_zoom_object_oam(native);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0x8D00,nullptr,&expected_x);
        reference->bank_one[0xD81]=saved;
        compare(native,*reference,"bank-one OAM allocation"); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
        for (unsigned address=0x300;address<0x400;++address)
            // $0306-$030F are not owned by PanZoomState. The full ROM
            // comparison above still checks that they remain untouched.
            if (address<0x306 || address>=0x310)
            expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0;address<4;++address) expect(exported->memory[address]==native.memory[address]);
    };
    for (unsigned count=0;count<=15;++count)
    for (unsigned rotor=0;rotor<256;++rotor)
    for (const std::uint8_t flags : {0,1,0x0F,0x10,0xFF})
    for (const std::uint8_t type : {0x40,0xC0}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x300]=2; native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x303]=static_cast<std::uint8_t>(rotor);
        for (unsigned slot=0;slot<15;++slot) {
            native->memory[0x310+16*slot]=type; native->memory[0x314+16*slot]=flags;
        }
        compare_allocation(*native);
    }
    for (unsigned cursor=0;cursor<256;++cursor)
    for (unsigned sprites=0;sprites<16;++sprites)
    for (const std::uint8_t count : {1,15})
    for (const std::uint8_t type : {0x40,0xC0}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x300]=2; native->memory[0x301]=count; native->memory[0x303]=0;
        native->memory[0xC34B]=static_cast<std::uint8_t>(cursor);
        for (unsigned slot=0;slot<15;++slot) {
            native->memory[0x310+16*slot]=type;
            native->memory[0x314+16*slot]=static_cast<std::uint8_t>(sprites);
        }
        compare_allocation(*native);
    }
}

void check_bank_one_projection(const MemoryBus& seed) {
    const auto compare_projection = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneController scene; const auto x=scene.project_pan_zoom_object(native);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xAA03,nullptr,&expected_x);
        compare(native,*reference,"bank-one screen projection"); expect(*x==expected_x);
    };
    const auto prepare = [&](unsigned slot) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0]=static_cast<std::uint8_t>(0x10+16*slot); native->memory[1]=3;
        native->memory[0x310+16*slot]=0x84; native->memory[0x315+16*slot]=0;
        return native;
    };
    for (unsigned fine=0;fine<256;++fine)
    for (const std::uint8_t world_x : {0,1,0x7F,0x80,0xFE,0xFF})
    for (unsigned page=0;page<4;++page)
    for (const std::uint8_t coarse : {0,1,2,3,4,0xFF}) {
        const unsigned slot=(fine >> 4)%15;
        auto native=prepare(slot);
        native->memory[0x18]=coarse; native->memory[0x19]=static_cast<std::uint8_t>(fine);
        native->memory[0x1A]=0x20;
        native->memory[0x319+16*slot]=static_cast<std::uint8_t>(page | 0xFC);
        native->memory[0x31A+16*slot]=world_x; native->memory[0x31B+16*slot]=0x60;
        compare_projection(*native);
    }
    for (unsigned world_y=0;world_y<256;++world_y)
    for (unsigned vertical=0;vertical<256;++vertical) {
        auto native=prepare(0);
        native->memory[0x18]=0; native->memory[0x19]=0; native->memory[0x1A]=static_cast<std::uint8_t>(vertical);
        native->memory[0x319]=0; native->memory[0x31A]=0x40;
        native->memory[0x31B]=static_cast<std::uint8_t>(world_y);
        compare_projection(*native);
    }
    for (unsigned flags=0;flags<256;++flags)
    for (const std::uint8_t oam : {0,1,0xFC,0xFF}) {
        auto native=prepare(0);
        native->memory[0x313]=oam; native->bank_one[0x338C]=static_cast<std::uint8_t>(flags);
        compare_projection(*native);
    }
}

void compare_hit_marking(MemoryBus& native, bool snapshot=false) {
    const auto count=native.memory[0x301];
    auto reference=std::make_unique<MemoryBus>(native);
    SceneController scene; const auto x=scene.mark_pan_zoom_object_hits(native);
    expect(x.has_value()); std::uint8_t expected_x=0xA7;
    run_rom(*reference,0xAD82,nullptr,&expected_x,0xA7);
    compare(native,*reference,"byte-count hit marking "+std::to_string(count));
    expect(*x==0 && expected_x==0 && native.hardware_reads==0 && native.controller_reads==0);
    const auto& state=scene.pan_zoom().state();
    expect(state.object_count==count && native.memory[0x301]==count);
    expect(state.source==(0x300 | static_cast<std::uint8_t>(0x10+16*unsigned(count))));
    expect(state.object_handler==(native.memory[0x304] | (native.memory[0x305]<<8)));
    if (snapshot) {
        SceneController resumed; resumed.restore(scene.snapshot());
        auto exported=std::make_unique<MemoryBus>(); resumed.export_legacy_state(*exported);
        for (unsigned i=0;i<10;++i) expect(exported->memory[i]==native.memory[i]);
        for (unsigned i=0x300;i<0x410;++i) expect(exported->memory[i]==native.memory[i]);
    }
}

void check_hit_marking_bytes(const MemoryBus& seed) {
    unsigned compared=0;
    const auto prepare = [&](std::uint8_t count, std::uint8_t mask) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=1;
        bus->memory[0xFB]=1; bus->memory[0x14]=0x13;
        bus->memory[0x301]=count; bus->memory[0x119]=mask;
        bus->memory[0x11A]=static_cast<std::uint8_t>(count+mask);
        bus->memory[0x11B]=static_cast<std::uint8_t>(mask*3);
        bus->memory[0x11C]=static_cast<std::uint8_t>(count^mask);
        return bus;
    };
    for (unsigned count=0;count<256;++count)
    for (unsigned mask=0;mask<256;++mask) {
        auto native=prepare(static_cast<std::uint8_t>(count),static_cast<std::uint8_t>(mask));
        constexpr std::array<std::uint8_t,6> types{{0,0x40,0x80,0xC0,0xC1,0xFF}};
        for (unsigned record=0;record<16;++record) {
            const unsigned address=0x300+16*record;
            native->memory[address]=types[(record+count+mask)%types.size()];
            if (record!=0) native->memory[address+1]=static_cast<std::uint8_t>(count+7*record);
            native->memory[address+2]=static_cast<std::uint8_t>(mask+13*record);
            native->memory[address+4]=static_cast<std::uint8_t>(mask^record);
            native->memory[address+15]=static_cast<std::uint8_t>(count+mask+record);
        }
        compare_hit_marking(*native,(mask==0 || mask==255) && (count%16==0 || count==255));
        ++compared;
    }
    // Every header type, including visibility bits, with repeated header visits.
    for (const std::uint8_t count : {0,16,17,31,32,255})
    for (unsigned type=0;type<256;++type)
    for (const std::uint8_t extent : {0,1,0xF0,0xFF})
    for (const std::uint8_t mask : {0,0x80,0xFF}) {
        auto native=prepare(count,mask);
        for (unsigned slot=0;slot<15;++slot) native->memory[0x310+16*slot]=0;
        native->memory[0x300]=static_cast<std::uint8_t>(type);
        native->memory[0x302]=0x40; native->memory[0x304]=0xFF; native->memory[0x30F]=extent;
        compare_hit_marking(*native,type==0xFF && extent==0xFF); ++compared;
    }
    for (const std::uint8_t count : {0,16,255})
    for (unsigned extent=0;extent<256;++extent)
    for (const std::uint8_t coordinate : {0,1,0x3F,0xFC,0xFF})
    for (const std::uint8_t mask : {0,0x80,0xFF}) {
        auto native=prepare(count,mask);
        for (unsigned record=0;record<16;++record) {
            const unsigned address=0x300+16*record;
            native->memory[address]=0xC1;
            if (record!=0) native->memory[address+1]=coordinate;
            native->memory[address+2]=coordinate;
            native->memory[address+15]=static_cast<std::uint8_t>(extent);
        }
        native->memory[0x11A]=native->memory[0x11B]=coordinate;
        native->memory[0x11C]=static_cast<std::uint8_t>(extent);
        compare_hit_marking(*native); ++compared;
    }
    std::printf("%u byte-count hit-marking executions matched original ROM\n",compared);
}

void check_bank_one_hits(const MemoryBus& seed) {
    const auto prepare = [&]() {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x301]=1;
        native->memory[0x310]=0xC1; native->memory[0x311]=0x40; native->memory[0x312]=0x60;
        native->memory[0x314]=0xFF; native->memory[0x31F]=0x42;
        native->memory[0x119]=0x80; native->memory[0x11A]=0x3F; native->memory[0x11B]=0x61;
        native->memory[0x11C]=0x2F;
        return native;
    };
    const auto compare_hits = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneController scene; const auto x=scene.mark_pan_zoom_object_hits(native);
        expect(x.has_value()); std::uint8_t expected_x=0xA7;
        run_rom(*reference,0xAD82,nullptr,&expected_x,0xA7);
        compare(native,*reference,"bank-one hit boxes"); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>();
        SceneController resumed; resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned address=0;address<10;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x119;address<0x11D;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x310;address<0x400;++address) expect(exported->memory[address]==native.memory[address]);
    };
    // Query endpoints cross every byte boundary around a fixed object.
    for (unsigned y=0;y<256;++y)
    for (unsigned x=0;x<256;++x) {
        auto native=prepare(); native->memory[0x11A]=static_cast<std::uint8_t>(y);
        native->memory[0x11B]=static_cast<std::uint8_t>(x); compare_hits(*native);
    }
    // Both object-bound carries, zero extents, eligibility and arbitrary masks.
    for (unsigned extent=0;extent<256;++extent)
    for (const std::uint8_t y : {0,0x7F,0xE0,0xFF})
    for (const std::uint8_t x : {0,0x60,0xFF})
    for (const std::uint8_t query_extent : {0,0x11,0xFF})
    for (const std::uint8_t type : {0,0x40,0x80,0xC0,0xFF}) {
        auto native=prepare(); native->memory[0x310]=type;
        native->memory[0x311]=y; native->memory[0x312]=x;
        native->memory[0x31F]=static_cast<std::uint8_t>(extent);
        native->memory[0x11C]=query_extent;
        native->memory[0x119]=static_cast<std::uint8_t>(extent); compare_hits(*native);
    }
    for (unsigned count=1;count<=15;++count)
    for (unsigned mask=0;mask<256;++mask) {
        auto native=prepare(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x119]=static_cast<std::uint8_t>(mask);
        for (unsigned slot=0;slot<count;++slot) {
            native->memory[0x310+16*slot]=slot%2 ? 0xC1 : 0x41;
            native->memory[0x311+16*slot]=0x40; native->memory[0x312+16*slot]=0x60;
            native->memory[0x31F+16*slot]=0x22;
        }
        compare_hits(*native);
    }
}

void check_bank_one_guards_and_shot_lifecycle(const MemoryBus& seed) {
    const auto prepare = [&]() {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x17]=0x50; native->memory[0x301]=4;
        native->memory[0]=0x10; native->memory[1]=3;
        return native;
    };
    for (unsigned invalid=0;invalid<7;++invalid) {
        auto native=prepare(); SceneController scene;
        std::optional<std::uint8_t> result;
        if (invalid==0) { native->memory[0xFB]=0; result=scene.allocate_pan_zoom_object_oam(*native); }
        if (invalid==1) { native->memory[0x14]=3; result=scene.allocate_pan_zoom_object_oam(*native); }
        if (invalid==2) { native->memory[0]=0x11; result=scene.project_pan_zoom_object(*native); }
        if (invalid==3) {
            native->memory[0x310]=4; native->bank_one[0x3208]=0; native->bank_one[0x3209]=0x20;
            result=scene.project_pan_zoom_object(*native);
        }
        if (invalid==4) {
            native->memory[0x490]=1; native->memory[0x491]=0x83; native->memory[0x492]=1;
            native->bank_one[0x3152]=0; native->bank_one[0x3153]=0x20;
            result=scene.advance_pan_zoom_shot_animation(*native,0);
        }
        if (invalid==5) { native->memory[0xFB]=2; result=scene.mark_pan_zoom_object_hits(*native); }
        if (invalid==6) { native->memory[0x14]=3; result=scene.mark_pan_zoom_object_hits(*native); }
        expect(!result && native->writes.empty() && native->hardware_reads==0);
    }
    auto native=prepare(); native->memory[0x490]=0; native->memory[0x497]=0;
    native->memory[0x3A]=1; native->memory[0x3B]=1;
    native->memory[0x10D]=1;
    auto reference=std::make_unique<MemoryBus>(*native);
    SceneController scene;
    unsigned ticks=0;
    do {
        native->writes.clear(); reference->writes.clear();
        const auto incoming=static_cast<std::uint8_t>(ticks*13);
        const auto x=scene.advance_pan_zoom_shot_animation(*native,incoming);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xB013,nullptr,&expected_x,incoming);
        compare(*native,*reference,"connected shot animation"); expect(*x==expected_x);
        native->memory[0x10D]=reference->memory[0x10D]=0;
        expect(++ticks<100);
    } while (native->memory[0x490]!=0);
    expect(ticks>4 && native->memory[0x491]==4 && native->memory[0x3A]==0);
    for (unsigned address=0x250;address<=0x260;address+=4) expect(native->memory[address]==0xF0);
}

void check_bank_one_shot(const MemoryBus& seed) {
    const auto compare_shot = [](MemoryBus& native, std::uint8_t incoming) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneController scene; const auto x=scene.advance_pan_zoom_shot_animation(native,incoming);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xB013,nullptr,&expected_x,incoming);
        compare(native,*reference,"bank-one shot animation"); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
        for (unsigned address=0x200;address<0x300;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x490;address<0x495;++address) expect(exported->memory[address]==native.memory[address]);
        expect(exported->memory[0x3A]==native.memory[0x3A] && exported->memory[0x3B]==native.memory[0x3B]);
    };
    for (unsigned room=0x50;room<=0x69;++room)
    for (const std::uint8_t pressed : {0,1,0xFF})
    for (const std::uint16_t ammo : {0,1,0x100,0xFFFF})
    for (const std::uint8_t failed : {0,1,0x80})
    for (const std::uint8_t variant : {0,6,0x86})
    for (const std::uint8_t incoming : {0,0xA7}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=static_cast<std::uint8_t>(room);
        native->memory[0x490]=0; native->memory[0x10D]=pressed;
        native->memory[0x3A]=static_cast<std::uint8_t>(ammo); native->memory[0x3B]=static_cast<std::uint8_t>(ammo >> 8);
        native->memory[0x497]=failed; native->memory[0x4AA]=variant;
        compare_shot(*native,incoming);
    }
    for (const std::uint8_t stage : {0,1,2,3,0x80,0x81,0x82,0x83,0x7F,0xFF})
    for (unsigned duration=0;duration<256;++duration)
    for (const std::uint8_t active : {1,2,0xFF}) {
        if (stage==0x83 && duration==1) continue; // Next table word is not a ROM stream.
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x490]=active; native->memory[0x491]=stage;
        native->memory[0x492]=static_cast<std::uint8_t>(duration);
        native->memory[0x493]=static_cast<std::uint8_t>(duration*3);
        native->memory[0x494]=static_cast<std::uint8_t>(duration*7);
        compare_shot(*native,0xA7);
    }
}

std::unique_ptr<MemoryBus> room_interrupt_fixture(const MemoryBus& seed,
    std::uint8_t phase, std::uint8_t hold, std::uint8_t ppu_state) {
    auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=0;
    for (unsigned a=0;a<0x800;++a) bus->memory[a]=0;
    bus->memory[0x14]=phase;
    bus->memory[0x17]=phase==4 ? 9 : phase==5 ? 0x0A : phase==3 ? 1 : 0;
    bus->memory[0x13]=phase-3; bus->memory[0x19]=7; bus->memory[0x35]=hold;
    bus->memory[0x36]=1; bus->memory[0x38]=0xC8; bus->memory[0x3A]=0x10; bus->memory[0x3C]=1;
    bus->memory[0x421]=ppu_state; bus->memory[0x238]=0x80; bus->memory[0x23B]=0x78;
    bus->memory[0xFF]=0xB0; bus->memory[0xFE]=0x1E;
    return bus;
}

std::uint8_t compare_room_interrupt(MemoryBus& native, SceneController& scene,
    std::uint8_t incoming_x, const std::string& label) {
    auto reference=std::make_unique<MemoryBus>(native);
    NoGameplayCalls calls;
    const auto result=scene.try_advance_room_interrupt(native,calls,incoming_x);
    if (!result) throw std::runtime_error(label+" rejected");
    std::uint8_t expected_x=0;
    run_rom(*reference,0xC9F9,nullptr,&expected_x,incoming_x);
    compare(native,*reference,label);
    if (calls.count!=0 || *result!=expected_x || native.hardware_reads!=reference->hardware_reads)
        throw std::runtime_error(label+" calls/X/hardware "+std::to_string(calls.count)+"/"+
            std::to_string(*result)+":"+std::to_string(expected_x)+"/"+
            std::to_string(native.hardware_reads)+":"+std::to_string(reference->hardware_reads));
    return *result;
}

std::unique_ptr<MemoryBus> scene_program_fixture(const MemoryBus& seed, std::uint8_t phase) {
    auto bus=room_interrupt_fixture(seed,phase,0,7);
    bus->mapped=5; bus->memory[0xFB]=5; bus->memory[0x600]=0x60;
    bus->memory[0x541]=0xB0; bus->memory[0x542]=6;
    bus->memory[0x10B]=0x81; bus->memory[0x10C]=0x42; bus->memory[0x10D]=1;
    bus->memory[0x13]=phase>=3 && phase<=7 ? phase-3 : 4;
    bus->memory[0x2C]=9; bus->memory[0x2D]=0x80;
    for (unsigned i=0;i<75;++i) bus->memory[0x568+i]=bus->bank_five[0xEEF+i];
    return bus;
}

SceneProgramResult compare_scene_program(MemoryBus& native, SceneController& scene,
    std::uint8_t incoming_x, const std::string& label) {
    auto reference=std::make_unique<MemoryBus>(native);
    NoGameplayCalls calls;
    const auto result=scene.try_advance_scene_ram_program(native,calls,incoming_x);
    if (!result) throw std::runtime_error(label+" rejected");
    std::uint8_t expected_x=0; bool ended_interrupt=false;
    run_rom(*reference,0x568,nullptr,&expected_x,incoming_x,nullptr,0,&ended_interrupt);
    compare(native,*reference,label);
    expect(calls.count==0 && result->cpu_x==expected_x &&
        (result->route==SceneProgramReturn::Interrupt)==ended_interrupt &&
        native.hardware_reads==reference->hardware_reads);
    return *result;
}

std::unique_ptr<MemoryBus> audio_voice_fixture(const MemoryBus& seed, std::uint8_t voice) {
    auto native=std::make_unique<MemoryBus>(seed); native->mapped=5;
    native->mirror_cpu_ram=true;
    for (unsigned i=0;i<0x800;++i) native->memory[i]=0;
    const unsigned base=0x700+24*voice;
    native->memory[0xFB]=5; native->memory[0xF4]=voice;
    native->memory[0xF0]=static_cast<std::uint8_t>(base); native->memory[0xF1]=7;
    native->memory[base]=1; native->memory[base+1]=1; native->memory[base+2]=1;
    native->memory[base+3]=0; native->memory[base+4]=0x60;
    native->memory[base+5]=0x6C; native->memory[base+6]=0xA7;
    native->memory[base+11]=0xC0; native->memory[base+12]=7; native->memory[base+14]=2;
    return native;
}

void compare_audio_voice(MemoryBus& native, std::uint8_t voice, const std::string& label) {
    auto reference=std::make_unique<MemoryBus>(native);
    AudioSequenceManager audio; audio.import_legacy_state(native);
    const auto before=native.memory; const auto state=audio.snapshot();
    unsigned unsafe=0;
    run_rom(*reference,0xA0C9,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,
        200000,false,nullptr,nullptr,nullptr,false,nullptr,nullptr,nullptr,&unsafe);
    const bool accepted=audio.advance_voice_countdown(native,voice) || audio.advance_voice_stream_boundary(native,voice);
    if (unsafe!=0) {
        expect(!accepted && native.memory==before && native.writes.empty() && audio.state()==state);
        return;
    }
    if (!accepted)
        throw std::runtime_error(label+" rejected");
    compare(native,*reference,label);
}

std::unique_ptr<MemoryBus> pause_fixture(const MemoryBus& seed, std::uint8_t frame) {
    auto bus=std::make_unique<MemoryBus>(seed);
    for (unsigned i=0;i<0x800;++i) bus->memory[i]=0;
    bus->mapped=1; bus->memory[0xFB]=1; bus->memory[0x14]=3; bus->memory[0x17]=3;
    bus->memory[0x500]=frame;
    const std::array<std::uint8_t,8> saved{{0x1F,0x10,7,1,0,0x58,0x18,0x10}};
    for (unsigned i=0;i<saved.size();++i) {
        bus->memory[0x510+i]=saved[i]; bus->memory[0xF8+i]=saved[i];
    }
    bus->memory[0x550]=0x2A; bus->memory[0x551]=0x33; bus->memory[0x553]=0x40;
    return bus;
}

void compare_pause_interrupt(MemoryBus& native, SceneController& scene, const std::string& label) {
    auto reference=std::make_unique<MemoryBus>(native);
    NoGameplayCalls calls;
    if (!scene.try_advance_bank_one_pause_interrupt(native,calls))
        throw std::runtime_error(label+" rejected");
    try { run_rom(*reference,0x8010,nullptr,nullptr,0xA7,nullptr,0,nullptr,false,true); }
    catch (const std::exception& error) { throw std::runtime_error(label+": "+error.what()); }
    compare(native,*reference,label); expect(calls.count==0 && native.hardware_reads==reference->hardware_reads);
}

void check_pause_frame_targets(const MemoryBus& seed) {
    // Independent list of ROM entries: four original frame bodies, their
    // pause helpers, and fixed-bank primitives reachable by a table word.
    const std::set<std::uint16_t> targets{
        0x8049,0x8054,0x805D,0x80A5,0x804F,0x80D1,0x80DC,0x80FD,
        0x812B,0x8146,0x85A0,0x85AC,0x85B8,0xC0E6,0xC203,0xC24E,
        0xC2D9,0xC554,0xC580};
    unsigned prefixes=0, frames=0, unknown=0, rejected=0, originals=0;
    const auto fixture = [&](std::uint8_t raw, std::uint16_t target, unsigned profile) {
        auto bus=pause_fixture(seed,raw);
        constexpr unsigned timers[]{0,1,0xFF,0x100,0x101,0x3300,0x332A,0xFFFF};
        constexpr std::uint8_t presses[]{0,8,0xFF,4}, counts[]{0,0xC7,0xC8,0xFF};
        bus->memory[0x550]=static_cast<std::uint8_t>(timers[profile]);
        bus->memory[0x551]=static_cast<std::uint8_t>(timers[profile] >> 8);
        bus->memory[0x552]=counts[profile%4]; bus->memory[0x553]=(profile&1) ? 4 : 0;
        bus->memory[0x10D]=presses[profile%4];
        bus->memory[0x2002]=static_cast<std::uint8_t>(profile*37);
        bus->use_controller_samples=true;
        for (unsigned bit=0;bit<8;++bit) {
            bus->controller_samples[0][bit]=static_cast<std::uint8_t>(((profile+1) >> bit)&1);
            bus->controller_samples[1][bit]=static_cast<std::uint8_t>(((profile^0xAA) >> bit)&1);
        }
        bus->controller_samples[0][0]|=static_cast<std::uint8_t>((profile&1) ? 4 : 0);
        const auto offset=0x41+static_cast<std::uint8_t>(raw<<1);
        bus->bank_one[offset]=static_cast<std::uint8_t>(target);
        bus->bank_one[offset+1]=static_cast<std::uint8_t>(target>>8);
        return bus;
    };
    const auto prefix = [&](MemoryBus& native, const std::string& label) {
        auto reference=std::make_unique<MemoryBus>(native);
        PauseOverlayManager pause; pause.import_legacy_state(native);
        SceneInputManager input; input.import_legacy_state(native);
        AudioSequenceManager audio; NoAudioCalls calls;
        expect(pause.supports_frame(native));
        expect(pause.advance_frame(native,input,audio,calls));
        run_rom(*reference,0x802F,nullptr,nullptr,0xA7,nullptr,0,nullptr,false,true);
        compare(native,*reference,label);
        expect(calls.count==0 && native.hardware_reads==reference->hardware_reads &&
            native.controller_reads==reference->controller_reads && native.elapsed_cycles==reference->elapsed_cycles);
        auto exported=std::make_unique<MemoryBus>(native);
        PauseOverlayManager restored; restored.restore(pause.snapshot());
        restored.export_legacy_state(*exported);
        expect(exported->memory==native.memory); ++prefixes;
    };
    // Only these four table slots are data. Later slots overlap code.
    for (const std::uint8_t raw : {0,1,2,3,0x80,0x81,0x82,0x83})
    for (const auto target : targets)
    for (unsigned profile=0;profile<8;++profile) {
        auto native=fixture(raw,target,profile);
        const auto label="pause target/raw/profile "+std::to_string(target)+"/"+
            std::to_string(raw)+"/"+std::to_string(profile);
        prefix(*native,label);
        for (const std::uint16_t entry : {0x8010,0xC081}) {
            auto frame=fixture(raw,target,profile);
            auto reference=std::make_unique<MemoryBus>(*frame);
            SceneController scene; NoGameplayCalls calls;
            if (entry==0x8010) {
                if (!scene.try_advance_bank_one_pause_interrupt(*frame,calls))
                    throw std::runtime_error(label+" complete frame rejected");
            } else {
                const auto result=scene.try_advance_interrupt(*frame,calls,0xA7);
                expect(result.has_value() && result->cpu_x==0x10);
            }
            run_rom(*reference,entry,nullptr,nullptr,0xA7,nullptr,0,nullptr,false,true);
            compare(*frame,*reference,label+" entry "+std::to_string(entry));
            expect(calls.count==0 && frame->hardware_reads==reference->hardware_reads &&
                frame->controller_reads==reference->controller_reads && frame->elapsed_cycles==reference->elapsed_cycles);
            ++frames;
        }
    }
    // A bound audio record can place its duration at the pause timer's low
    // byte. The outer countdown must observe the inner tick's live result.
    for (const std::uint16_t target : {0xC0E6,0x80DC}) {
        auto native=fixture(0,target,0);
        const auto voice=audio_voice_fixture(seed,0);
        for (unsigned i=0;i<24;++i) native->memory[0x54F+i]=voice->memory[0x700+i];
        native->bank_five[0x2444]=0x4F; native->bank_five[0x2445]=5;
        native->memory[0x550]=target==0x80DC ? 3 : 2;
        prefix(*native,"pause audio aliases countdown");
        for (const std::uint16_t entry : {0x8010,0xC081}) {
            auto frame=fixture(0,target,0);
            for (unsigned i=0;i<24;++i) frame->memory[0x54F+i]=voice->memory[0x700+i];
            frame->bank_five[0x2444]=0x4F; frame->bank_five[0x2445]=5;
            frame->memory[0x550]=target==0x80DC ? 3 : 2;
            auto reference=std::make_unique<MemoryBus>(*frame);
            SceneController scene; NoGameplayCalls calls;
            if (entry==0x8010) expect(scene.try_advance_bank_one_pause_interrupt(*frame,calls));
            else expect(scene.try_advance_interrupt(*frame,calls,0xA7).has_value());
            run_rom(*reference,entry,nullptr,nullptr,0xA7,nullptr,0,nullptr,false,true);
            compare(*frame,*reference,"pause inner audio / outer countdown");
            expect(calls.count==0 && scene.pause().state().remaining_ticks==
                static_cast<std::uint16_t>(frame->memory[0x550] | (frame->memory[0x551]<<8)));
            ++frames;
        }
    }
    // Unused RTS stubs are not admission dependencies for other targets.
    for (const auto target : targets) {
        if (target==0x805D) continue;
        for (const unsigned stub : {0x146u,0x5B8u}) {
            if (target==0x8000+stub) continue; // The selected idle entry executes this byte.
            auto native=fixture(0,target,0); native->bank_one[stub]=0;
            SceneController scene;
            compare_pause_interrupt(*native,scene,"pause unused RTS dependency"); ++frames;
        }
    }
    for (const unsigned timer : {0,2,0x100,0xFF}) {
        auto native=fixture(0,0x805D,0); native->bank_one[0x5B8]=0;
        native->memory[0x550]=static_cast<std::uint8_t>(timer);
        native->memory[0x551]=static_cast<std::uint8_t>(timer>>8);
        SceneController scene;
        compare_pause_interrupt(*native,scene,"pause live unused countdown-one stub"); ++frames;
    }
    // Preserve adjacent instruction bytes while checking original raw routes.
    for (unsigned raw=0;raw<256;++raw) {
        const auto offset=0x41+static_cast<std::uint8_t>(raw<<1);
        const auto target=static_cast<std::uint16_t>(seed.bank_one[offset] | (seed.bank_one[offset+1]<<8));
        auto native=fixture(static_cast<std::uint8_t>(raw),target,1);
        if (targets.count(target)!=0) { prefix(*native,"original pause raw route"); ++originals; }
        else {
            PauseOverlayManager pause; pause.import_legacy_state(*native);
            expect(!pause.supports_frame(*native));
        }
    }
    // At these raw indices the patched word is $813F/$8140. These four
    // handlers never execute those bytes, so byte-overflow tests are safe.
    for (const std::uint8_t raw : {0x7F,0xFF})
    for (const std::uint16_t target : {0x8049,0x80D1,0x8146,0x85B8}) {
        auto native=fixture(raw,target,1); prefix(*native,"pause raw increment wrap");
    }
    // Every unknown word is rejected without publishing scratch or polling.
    for (unsigned address=0;address<65536;++address) {
        if (targets.count(static_cast<std::uint16_t>(address))!=0) continue;
        auto native=fixture(0,static_cast<std::uint16_t>(address),0);
        const auto before=native->memory;
        PauseOverlayManager pause; pause.import_legacy_state(*native);
        SceneInputManager input; input.import_legacy_state(*native);
        AudioSequenceManager audio; NoAudioCalls calls;
        expect(!pause.supports_frame(*native));
        expect(!pause.advance_frame(*native,input,audio,calls));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0); ++unknown;
    }
    struct Buttons final : InputSource {
        unsigned count=0; InputFrame sample() override { ++count; return {8,0,8}; }
    };
    struct Peripheral final : PausePeripheralSource {
        unsigned count=0; std::uint8_t sample_port_one() override { ++count; return 4; }
    };
    for (const std::uint8_t raw : {0,3,0x80,0x83})
    for (const std::uint16_t target : {0,0x04A9,0x2005,0x804A,0x8147,0xFFFF}) {
        auto native=fixture(raw,target,1); const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons; Peripheral peripheral;
        expect(!scene.try_advance_bank_one_pause_interrupt(*native,calls,&buttons,&peripheral));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0 && buttons.count==0 && peripheral.count==0); ++rejected;
    }
    for (const unsigned stub : {0x146u,0x5B8u})
    for (const bool direct : {false,true}) {
        auto native=fixture(0,direct ? static_cast<std::uint16_t>(0x8000+stub) : 0x805D,1);
        native->bank_one[stub]=0;
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons; Peripheral peripheral;
        expect(!scene.try_advance_bank_one_pause_interrupt(*native,calls,&buttons,&peripheral));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0 && buttons.count==0 && peripheral.count==0); ++rejected;
    }
    std::cout << prefixes << " pause target prefixes (" << originals << " original raw routes); " <<
        frames << " complete interrupts; " << unknown << " atomic unknown words; " <<
        rejected << " atomic unknown frames\n";
}

void check_pause_interrupts(const MemoryBus& seed) {
    unsigned compared=0;
    for (const std::uint8_t frame : {0,1,2,3,0x80,0x81,0x82,0x83})
    for (const unsigned timer : {0,1,0xFF,0x100,0x101,0x3300,0x332A,0xFFFF})
    for (const std::uint8_t pressed : {0,8,0xFF})
    for (const std::uint8_t status : {0,0x40,0x80,0xFF}) {
        auto native=pause_fixture(seed,frame); SceneController scene;
        native->memory[0x550]=static_cast<std::uint8_t>(timer);
        native->memory[0x551]=static_cast<std::uint8_t>(timer >> 8);
        native->memory[0x10D]=pressed; native->memory[0x2002]=status;
        native->use_controller_samples=true;
        for (unsigned i=0;i<8;++i) {
            native->controller_samples[0][i]=(pressed >> i) & 1;
            native->controller_samples[1][i]=((pressed ^ 0xAA) >> i) & 1;
        }
        compare_pause_interrupt(*native,scene,"pause frame/timer/input/status "+std::to_string(frame)+"/"+
            std::to_string(timer)+"/"+std::to_string(pressed)+"/"+std::to_string(status)); ++compared;
    }
    for (const std::uint8_t high : {0,1,0x33,0xFF})
    for (unsigned low=0;low<256;++low) {
        auto native=pause_fixture(seed,0); SceneController scene;
        native->memory[0x550]=static_cast<std::uint8_t>(low); native->memory[0x551]=high;
        compare_pause_interrupt(*native,scene,"pause countdown "+std::to_string(high)+"/"+
            std::to_string(low)); ++compared;
    }
    for (unsigned sample=0;sample<256;++sample)
    for (const std::uint8_t previous : {0,4,0xFF})
    for (const std::uint8_t count : {0,0xC7,0xC8,0xFF})
    for (const unsigned timer : {0,1,0x100}) {
        auto native=pause_fixture(seed,2); SceneController scene;
        native->memory[0x550]=static_cast<std::uint8_t>(timer);
        native->memory[0x551]=static_cast<std::uint8_t>(timer >> 8);
        native->memory[0x552]=count; native->memory[0x553]=previous;
        native->use_controller_samples=true;
        native->controller_samples[0][0]=static_cast<std::uint8_t>(sample);
        compare_pause_interrupt(*native,scene,"pause peripheral "+std::to_string(sample)+"/"+
            std::to_string(previous)+"/"+std::to_string(count)+"/"+std::to_string(timer)); ++compared;
    }
    // Enter through the existing fixed-bank Start gate, then compare every
    // pause frame through the delayed Start edge and physical-bank-one exit.
    {
        auto native=pause_fixture(seed,0); native->mapped=0; native->memory[0xFB]=0;
        native->memory[0x10D]=8; native->memory[0x2002]=0;
        SceneController scene; scene.import_legacy_state(*native);
        scene.advance_overlay_transition(*native);
        expect(scene.pause().state().frame_index==0 && native->memory[0xFB]==1);
        expect(dispatch_interrupt(*native)==InterruptTarget::Banked8010 && native->mapped==1);
        native->use_controller_samples=true;
        for (unsigned tick=0;tick<8;++tick) {
            native->writes.clear(); native->controller_samples={};
            if (tick==5) native->controller_samples[0][3]=1; // Fresh Start.
            compare_pause_interrupt(*native,scene,"pause connected tick "+std::to_string(tick)); ++compared;
            if (tick==5) expect(native->memory[0x500]==2 && native->memory[0x10D]==8);
            if (tick==6) expect(native->memory[0x500]==3);
        }
        expect(native->memory[0xFB]==0 && native->mapped==1 && native->memory[0x10D]==8);
        expect(dispatch_interrupt(*native)==InterruptTarget::FixedC0E3 && native->mapped==0);
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {8,0xAA,8}; }
    };
    struct Peripheral final : PausePeripheralSource {
        unsigned samples=0;
        std::uint8_t sample_port_one() override { ++samples; return 4; }
    };
    for (unsigned invalid=0;invalid<10;++invalid) {
        auto native=pause_fixture(seed,2);
        if (invalid==0) native->memory[0xFB]=0;
        if (invalid==1) native->bank_one[0x10]=0;
        if (invalid==2) native->bank_one[0x1B]=0;
        if (invalid==3) native->bank_one[0x45]=0;
        if (invalid==4) native->memory[0x500]=4;
        if (invalid==5) native->memory[0x500]=0x84;
        if (invalid==6) native->bank_one[0x146]=0;
        if (invalid==7) {
            native->bank_one[0x5B8]=0;
            native->memory[0x550]=1; native->memory[0x551]=0; // This live frame actually calls $85B8.
        }
        if (invalid==8) native->expose_prg_banks=false;
        if (invalid==9) {
            native->memory[0x700]=1; native->memory[0x701]=1;
            native->memory[0x704]=0x50;
        }
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons; Peripheral peripheral;
        if (scene.try_advance_bank_one_pause_interrupt(*native,calls,&buttons,&peripheral))
            throw std::runtime_error("pause rejection admitted "+std::to_string(invalid));
        expect(native->memory==before && native->writes.empty() && native->mapped==1 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 &&
            buttons.samples==0 && peripheral.samples==0 && scene.phase()==GameplayPhase::Setup &&
            scene.pause().state().frame_index==0 && scene.pause().state().remaining_ticks==0);
    }
    {
        auto native=pause_fixture(seed,2);
        native->memory[0x550]=2; native->memory[0x551]=0; native->memory[0x553]=0;
        SceneController scene; NoGameplayCalls calls; Buttons buttons; Peripheral peripheral;
        expect(scene.try_advance_bank_one_pause_interrupt(*native,calls,&buttons,&peripheral));
        expect(buttons.samples==1 && peripheral.samples==1 && native->controller_reads==0 && calls.count==0 &&
            scene.pause().state().auxiliary_edge_count==1 && scene.pause().state().previous_port_sample==4 &&
            scene.pause().state().remaining_ticks==1 && scene.pause().state().frame_index==2);
        const auto snapshot=scene.snapshot(); SceneController restored; restored.restore(snapshot);
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        expect(restored.pause().state().saved_video.bytes()==scene.pause().state().saved_video.bytes());
        for (unsigned i=0;i<8;++i) {
            expect(exported->memory[0x510+i]==native->memory[0x510+i]);
            expect(exported->memory[0x550+i]==native->memory[0x550+i]);
        }
        expect(exported->memory[0x500]==native->memory[0x500]);
    }
    std::cout << compared << " pause interrupts matched ROM\n";
}

std::unique_ptr<MemoryBus> encounter_fixture(const MemoryBus& seed, unsigned route, unsigned stage) {
    auto native=std::make_unique<MemoryBus>(seed); native->mapped=3;
    for (unsigned i=0;i<0x800;++i) native->memory[i]=0;
    native->memory[0xFB]=3; native->memory[0x402]=route==0 ? 2 : 1;
    native->memory[0x410]=static_cast<std::uint8_t>(route==0 ? stage : 0);
    native->memory[0x421]=static_cast<std::uint8_t>(route==0 ? 0 : stage);
    native->memory[0x5D]=6; native->memory[0xFF]=0xB0;
    if (route==0 && stage==3) native->memory[0x411]=0x0B;
    return native;
}

void compare_encounter_interrupt(MemoryBus& native, SceneController& scene, const std::string& label) {
    auto reference=std::make_unique<MemoryBus>(native);
    scene.import_legacy_state(native); NoGameplayCalls calls;
    if (scene.advance_bank_three_frame(native,calls)!=EncounterFrameResult::Complete)
        throw std::runtime_error(label+" admission rejected");
    std::uint8_t final_x=0;
    try { run_rom(*reference,0x8010,nullptr,&final_x,0xA7,nullptr,0,nullptr,false,false,true); }
    catch (const std::exception& e) { throw std::runtime_error(label+": "+e.what()); }
    compare(native,*reference,label); expect(calls.count==0 && final_x==0xA7 &&
        native.hardware_reads==reference->hardware_reads);
}

void check_encounter_interrupts(const MemoryBus& seed) {
    unsigned compared=0;
    for (unsigned route=0;route<2;++route)
    for (unsigned stage=0;stage<(route==0 ? 5u : 11u);++stage) {
        auto native=encounter_fixture(seed,route,stage); SceneController scene;
        const auto label="encounter route/stage "+std::to_string(route)+"/"+std::to_string(stage);
        compare_encounter_interrupt(*native,scene,label); ++compared;
    }
    for (unsigned scroll=0;scroll<256;++scroll) {
        auto native=encounter_fixture(seed,0,0); SceneController scene;
        native->memory[0xFD]=static_cast<std::uint8_t>(scroll);
        compare_encounter_interrupt(*native,scene,"encounter capture scroll "+std::to_string(scroll)); ++compared;
    }
    for (unsigned offset=0;offset<256;++offset)
    for (const std::uint8_t countdown : {0,1})
    for (const std::uint8_t pattern : {0,0x37,0x55,0xAA,0xFF}) {
        auto native=encounter_fixture(seed,0,2); SceneController scene;
        native->memory[0x414]=static_cast<std::uint8_t>(offset); native->memory[0x411]=countdown;
        native->memory[0xFD]=static_cast<std::uint8_t>(offset+7);
        for (unsigned i=0;i<128;++i) native->memory[0x60+i]=static_cast<std::uint8_t>(i*pattern+pattern);
        compare_encounter_interrupt(*native,scene,"encounter transform "+std::to_string(offset)+"/"+
            std::to_string(countdown)+"/"+std::to_string(pattern)); ++compared;
    }
    for (unsigned id=0;id<49;++id)
    for (const std::uint8_t scroll : {0,8,0x80,0xFF}) {
        auto native=encounter_fixture(seed,0,4); SceneController scene;
        native->memory[0x400]=static_cast<std::uint8_t>(id); native->memory[0xFD]=scroll;
        compare_encounter_interrupt(*native,scene,"encounter initialize ID/scroll "+std::to_string(id)+"/"+
            std::to_string(scroll)); ++compared;
    }
    unsigned connected=0;
    for (unsigned id=0;id<49;++id) {
        auto native=encounter_fixture(seed,0,0); SceneController scene;
        native->memory[0x400]=static_cast<std::uint8_t>(id);
        native->memory[0xFD]=static_cast<std::uint8_t>(id*7);
        native->use_controller_samples=true;
        for (unsigned tick=0;tick<16384 && native->memory[0xFB]==3;++tick) {
            native->writes.clear(); native->controller_samples={};
            if ((tick & 7)==0) native->controller_samples[0][(native->memory[0x418] & 0x0F)==3 ? 1 : 0]=1;
            compare_encounter_interrupt(*native,scene,"encounter lifecycle ID/tick "+std::to_string(id)+"/"+
                std::to_string(tick)+" state "+std::to_string(native->memory[0x418])+" clear "+
                std::to_string(native->memory[0x41C])+" tile "+std::to_string(native->memory[0x412])); ++connected;
        }
        if (native->memory[0xFB]!=0) throw std::runtime_error("encounter did not exit ID "+std::to_string(id)+
            " state "+std::to_string(native->memory[0x418]));
    }
    {
        auto native=encounter_fixture(seed,1,0); SceneController scene;
        for (unsigned tick=0;tick<2048 && native->memory[0xFB]==3;++tick) {
            native->writes.clear();
            compare_encounter_interrupt(*native,scene,"nametable lifecycle tick "+std::to_string(tick)); ++connected;
        }
        expect(native->memory[0xFB]==0);
    }
    struct LogicalInput final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {2,0xAA,2}; }
    };
    for (unsigned invalid=0;invalid<16;++invalid) {
        auto native=encounter_fixture(seed,0,4);
        if (invalid==0) native->memory[0xFB]=0;
        if (invalid==1) {
            auto changed=std::make_shared<std::array<std::uint8_t,16384>>(*native->bank_three);
            (*changed)[0x10]=0; native->bank_three=changed;
        }
        if (invalid==2) native->expose_prg_banks=false;
        if (invalid==3) { native->memory[0x5C]=0xF0; native->memory[0x5D]=7; }
        if (invalid==4) native->memory[0x41C]=4;
        if (invalid==5) {
            // The old cursor-29 rejection is now a complete native frame.
            native->memory[0x411]=1; native->memory[0x418]=6; native->memory[0x409]=29;
            native->memory[0x408]=0xFF;
            SceneController supported;
            compare_encounter_interrupt(*native,supported,"encounter fade cursor 29"); ++compared;
            continue;
        }
        if (invalid==6) { native->memory[0x411]=1; native->memory[0x418]=7; }
        if (invalid==7) {
            native->memory[0x411]=1; native->memory[0x6F]=0x50;
            SceneController supported;
            compare_encounter_interrupt(*native,supported,"encounter delayed unused program pointer"); ++compared;
            continue;
        }
        if (invalid==8) { native->memory[0x700]=1; native->memory[0x701]=1; native->memory[0x704]=0x50; }
        if (invalid==9 || invalid==10) {
            native->memory[0x402]=1;
            native->memory[0x421]=invalid==9 ? 1 : 9;
            native->memory[0x422]=49; native->memory[0x42E]=8;
            SceneController supported;
            compare_encounter_interrupt(*native,supported,"encounter full capture/attribute cursor"); ++compared;
            continue;
        }
        if (invalid==11) { native->memory[0x402]=1; native->memory[0x421]=11; }
        if (invalid==12) {
            native->memory[0x411]=1; native->memory[0x10]=1; native->memory[0x71]=0x60;
            native->memory[0x408]=0xFF; // All-zero visual durations cycle forever.
        }
        if (invalid==13) {
            native->memory[0x402]=1; native->memory[0x421]=3; native->memory[0x422]=1;
            native->memory[0x41F]=4; native->memory[0x57]=0x60;
            for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0xFF;
        }
        if (invalid==14) {
            native->memory[0x411]=1; native->memory[0x41D]=2; native->memory[0x6F]=0x60;
            for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0x40;
        }
        if (invalid==15) {
            native->memory[0x402]=1;
            auto changed=std::make_shared<std::array<std::uint8_t,16384>>(*native->bank_three);
            (*changed)[0x2C8]=0; native->bank_three=changed;
        }
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; LogicalInput input;
        if (scene.advance_bank_three_frame(*native,calls,&input)!=EncounterFrameResult::Unsupported)
            throw std::runtime_error("encounter rejection admitted "+std::to_string(invalid));
        expect(native->memory==before && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && input.samples==0 &&
            scene.phase()==GameplayPhase::Setup && scene.encounters().state().frame_stage==0);
    }
    {
        auto native=encounter_fixture(seed,0,4); SceneController scene;
        native->memory[0x411]=1; native->memory[0x418]=3;
        NoGameplayCalls calls; LogicalInput input;
        expect(scene.advance_bank_three_frame(*native,calls,&input)==EncounterFrameResult::Complete);
        expect(input.samples==1 && calls.count==0 && native->controller_reads==0 && native->memory[0xFB]==0);
    }
    {
        struct OriginalFrame final : GameplayCall {
            unsigned count=0; std::uint16_t target=0;
            void call(BootBus&,std::uint16_t address) override { ++count; target=address; }
        } calls;
        auto native=encounter_fixture(seed,1,11); SceneController scene; LogicalInput input;
        expect(scene.advance_bank_three_frame(*native,calls,&input)==EncounterFrameResult::Unsupported);
        expect(calls.count==0 && calls.target==0 && native->writes.empty() &&
            native->hardware_reads==0 && input.samples==0);
    }
    std::cout << compared << " encounter interrupts and " << connected << " connected frames matched ROM\n";
}

void check_encounter_frame_results(const MemoryBus& seed) {
    unsigned frames=0, snapshots=0, rejects=0;
    // The ROM compares stage values 0..4 and then falls through to the
    // conditional audio tail. All other byte values still perform sprite DMA.
    for (unsigned stage=0;stage<256;++stage)
    for (const std::uint8_t route : {0,2,3,0xFF})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto native=encounter_fixture(seed,0,stage);
        native->memory[0x402]=route;
        native->memory[0x400]=1;
        native->memory[0x10]=static_cast<std::uint8_t>(stage);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(scene.advance_bank_three_frame(*native,calls)==EncounterFrameResult::Complete);
        std::uint8_t final_x=0;
        run_rom(*reference,0x8010,nullptr,&final_x,incoming_x,nullptr,0,nullptr,false,false,true);
        compare(*native,*reference,"typed encounter frame stage "+std::to_string(stage));
        expect(calls.count==0 && final_x==incoming_x &&
            native->hardware_reads==reference->hardware_reads &&
            native->controller_reads==reference->controller_reads);
        ++frames;
        if (route==2 && incoming_x==0) {
            SceneController restored; restored.restore(scene.snapshot());
            auto left=std::make_unique<MemoryBus>(), right=std::make_unique<MemoryBus>();
            scene.export_legacy_state(*left); restored.export_legacy_state(*right);
            expect(left->memory==right->memory); ++snapshots;
        }
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {3,0xFF,3}; }
    };
    // Missing physical ROM used to enter an unchecked compatibility body.
    // Both missing ROM and positively unclassified work now reject through
    // the public result API without reaching a callback or sampling input.
    for (unsigned reason=0;reason<8;++reason)
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto native=encounter_fixture(seed,0,4);
        native->observed_x=incoming_x;
        if (reason==0) native->expose_prg_banks=false;
        if (reason==1) native->memory[0xFB]=0;
        if (reason==2) {
            auto changed=std::make_shared<std::array<std::uint8_t,16384>>(*native->bank_three);
            (*changed)[0x10]=0; native->bank_three=changed;
        }
        if (reason==3) { native->memory[0x402]=1; native->memory[0x421]=11; }
        if (reason==4) { native->memory[0x5C]=0xF0; native->memory[0x5D]=7; }
        if (reason==5) native->memory[0x41C]=4;
        if (reason==6) { native->memory[0x411]=1; native->memory[0x418]=7; }
        if (reason==7) {
            native->memory[0x700]=1; native->memory[0x701]=1; native->memory[0x704]=0x50;
        }
        const auto before=native->memory;
        SceneController scene;
        // A failed entry must preserve a previously live manager as well.
        auto previous=encounter_fixture(seed,0,2);
        previous->memory[0x414]=0x28;
        scene.import_legacy_state(*previous);
        auto owner_before=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_before);
        NoGameplayCalls calls; Buttons buttons;
        expect(scene.advance_bank_three_frame(*native,calls,&buttons)==EncounterFrameResult::Unsupported);
        auto owner_after=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_after);
        expect(native->memory==before && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 &&
            buttons.samples==0 && owner_before->memory==owner_after->memory);
        ++rejects; ++snapshots;
    }
    std::cout<<frames<<" typed encounter frame ROM comparisons; "<<snapshots
        <<" owner snapshots; "<<rejects<<" atomic public-entry rejects\n";
}

void check_encounter_palette(const MemoryBus& seed) {
    unsigned direct=0, frames=0, restored_bytes=0, continuations=0, zero_spills=0;
    for (unsigned cursor=0; cursor<256; ++cursor)
    for (unsigned threshold=0; threshold<256; ++threshold)
    for (unsigned pattern=0; pattern<2; ++pattern) {
        auto native=encounter_fixture(seed,0,4);
        for (unsigned i=0; i<259; ++i)
            native->memory[0x440+i]=pattern==0 ?
                static_cast<std::uint8_t>(i*37+cursor+threshold) :
                static_cast<std::uint8_t>((threshold & 0xF0) | ((i+cursor) & 0x0F));
        native->memory[0x411]=1; native->memory[0x418]=6;
        native->memory[0x409]=static_cast<std::uint8_t>(cursor);
        native->memory[0x40B]=static_cast<std::uint8_t>(threshold);
        constexpr std::array<std::uint8_t,4> seconds{{0,58,59,255}};
        native->memory[0x11]=seconds[(cursor+threshold) & 3];
        auto reference=std::make_unique<MemoryBus>(*native);
        EncounterManager manager; manager.import_legacy_state(*native);
        manager.advance_palette_completion(*native,native->memory[0x11]);
        run_rom(*reference,0x8DF3);
        compare(*native,*reference,"encounter palette cursor/threshold "+
            std::to_string(cursor)+"/"+std::to_string(threshold));
        expect(native->hardware_reads==reference->hardware_reads);
        // Derive the expected retained addresses from ROM writes, including
        // writes of zero. Poisoned RAM detects missing snapshot ownership.
        EncounterManager restored; restored.restore(manager.state());
        auto exported=std::make_unique<MemoryBus>(); exported->memory.fill(0xA5);
        restored.export_legacy_state(*exported);
        for (const auto& write : reference->writes)
            if (write.first>=0x460 && write.first<=0x542) {
                expect(exported->memory[write.first]==reference->memory[write.first]);
                if (write.second==0) ++zero_spills;
                ++restored_bytes;
            }
        restored.state().palette_fade_spill.for_each_byte(
            [&](std::uint16_t address, std::uint8_t value) {
                expect(value==native->memory[address]);
            });
        ++direct;
    }
    for (unsigned cursor=0; cursor<256; ++cursor)
    for (const std::uint8_t threshold : {0,0x10,0x30,0xF0}) {
        auto native=encounter_fixture(seed,0,4); SceneController scene;
        for (unsigned i=0; i<259; ++i) native->memory[0x440+i]=static_cast<std::uint8_t>(i*13+cursor);
        native->memory[0x411]=1; native->memory[0x418]=6;
        native->memory[0x408]=0xFF; // Keep the unrelated visual stream dormant.
        native->memory[0x409]=static_cast<std::uint8_t>(cursor);
        native->memory[0x40B]=threshold;
        native->memory[0x11]=(cursor & 1) ? 59 : 58;
        compare_encounter_interrupt(*native,scene,"encounter palette complete frame "+
            std::to_string(cursor)+"/"+std::to_string(threshold)); ++frames;
    }
    for (const std::uint8_t cursor : {29,31,32,63,127,252,253,254,255})
    for (const std::uint8_t threshold : {0,0x10,0x30,0xF0})
    for (const std::uint8_t second : {0,59}) {
        auto native=encounter_fixture(seed,0,4);
        for (unsigned i=0; i<259; ++i) native->memory[0x440+i]=static_cast<std::uint8_t>(i*13);
        native->memory[0x411]=1; native->memory[0x418]=6;
        native->memory[0x409]=cursor; native->memory[0x40B]=threshold; native->memory[0x11]=second;
        auto reference=std::make_unique<MemoryBus>(*native);
        EncounterManager manager; manager.import_legacy_state(*native);
        std::array<bool,227> footprint{};
        for (unsigned tick=0; tick<40; ++tick) {
            native->writes.clear(); reference->writes.clear();
            EncounterManager restored; restored.restore(manager.state());
            restored.advance_palette_completion(*native,second);
            run_rom(*reference,0x8DF3);
            compare(*native,*reference,"encounter palette restored continuation");
            for (const auto& write : reference->writes)
                if (write.first>=0x460 && write.first<=0x542) footprint[write.first-0x460]=true;
            manager.restore(restored.state());
            auto exported=std::make_unique<MemoryBus>(); exported->memory.fill(0xA5);
            manager.export_legacy_state(*exported);
            for (unsigned i=0; i<footprint.size(); ++i)
                expect(exported->memory[0x460+i]==(footprint[i] ? reference->memory[0x460+i] : 0xA5));
            ++continuations;
        }
    }
    expect(zero_spills!=0);
    std::cout << direct << " encounter palette prefixes and " << frames <<
        " complete interrupts matched ROM; " << restored_bytes << " spill writes restored (" <<
        zero_spills << " zero writes); " << continuations << " restored continuation steps\n";
}

void check_encounter_object_mirrors(const MemoryBus& seed) {
    unsigned contracts=0, starts=0, initialized=0, exited=0, frames=0, nmis=0, connected=0, rejected=0;
    const auto word = [](MemoryBus& bus, unsigned address, std::uint16_t value) {
        bus.memory[address]=static_cast<std::uint8_t>(value);
        bus.memory[address+1]=static_cast<std::uint8_t>(value>>8);
    };
    for (unsigned address=0;address<65536;++address) {
        const bool expected=address<8192 && address%2048>=512 && address%2048+48<=2048;
        expect(EncounterObjectAddress(static_cast<std::uint16_t>(address)).supported()==expected);
        starts+=expected;
    }
    {
        auto source=encounter_fixture(seed,0,4);
        for (unsigned i=0;i<0x800;++i) source->memory[i]=static_cast<std::uint8_t>(i*37+11);
        for (unsigned i=0x800;i<0x2000;++i) source->memory[i]=0x5C;
        const auto before=source->memory;
        detail::BankedPreviewBus preview(*source,3);
        for (unsigned address=0;address<2048;++address) {
            auto expected=before[address];
            for (unsigned mirror=0;mirror<4;++mirror) {
                const auto cpu=static_cast<std::uint16_t>(address+2048*mirror);
                expect(preview.read(cpu)==expected);
                expected=static_cast<std::uint8_t>(address+37*mirror);
                preview.write(cpu,expected);
                for (unsigned alias=0;alias<4;++alias)
                    expect(preview.read(static_cast<std::uint16_t>(address+2048*alias))==expected);
                ++contracts;
            }
        }
        expect(preview.valid() && source->memory==before && source->writes.empty() && source->hardware_reads==0);
    }
    const auto fixture = [&](std::uint16_t object) {
        auto bus=encounter_fixture(seed,0,4); bus->mirror_cpu_ram=true;
        for (unsigned i=0x800;i<0x2000;++i) bus->memory[i]=0x5C;
        word(*bus,0x5C,object);
        return bus;
    };
    const auto snapshot = [&](const EncounterManager& manager, const MemoryBus& bus) {
        const auto& object=manager.state().object;
        expect(object.valid() && object.address==(bus.memory[0x5C] | (bus.memory[0x5D]<<8)));
        const unsigned physical=object.address&0x7FF;
        auto exported=std::make_unique<MemoryBus>(bus);
        for (unsigned i=0;i<48;++i) exported->memory[physical+i]=0xA5;
        EncounterManager restored; restored.restore(manager.state());
        restored.export_legacy_state(*exported);
        expect(exported->memory==bus.memory);
        for (unsigned i=0;i<12;++i) {
            const auto& sprite=restored.state().object.sprites[i];
            expect(sprite.y==bus.memory[physical+4*i] && sprite.tile==bus.memory[physical+4*i+1] &&
                sprite.attributes==bus.memory[physical+4*i+2] && sprite.x==bus.memory[physical+4*i+3]);
        }
    };
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (unsigned physical=0x200;physical<=0x7D0;++physical)
    for (unsigned variant=0;variant<4;++variant) {
        auto bus=fixture(static_cast<std::uint16_t>(physical+mirror));
        for (unsigned i=0x200;i<0x800;++i) bus->memory[i]=static_cast<std::uint8_t>(i*37+variant);
        bus->memory[0x402]=2; bus->memory[0x403]=variant;
        bus->memory[0x410]=4; bus->memory[0x414]=static_cast<std::uint8_t>(physical*13+variant);
        bus->memory[0xFF]=static_cast<std::uint8_t>(variant*0x55);
        auto reference=std::make_unique<MemoryBus>(*bus);
        EncounterManager manager; manager.import_legacy_state(*bus);
        expect(manager.leave_current_encounter(*bus));
        run_rom(*reference,0x8CA1,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
        compare(*bus,*reference,"typed mirrored encounter exit"); snapshot(manager,*bus); ++exited;
    }
    for (const unsigned mirror : {0x800u,0x1000u,0x1800u})
    for (unsigned physical=0x200;physical<=0x7D0;++physical)
    for (const std::uint8_t id : {1,2,48}) {
        auto bus=fixture(static_cast<std::uint16_t>(physical+mirror));
        bus->memory[0x400]=id; bus->memory[0xFD]=static_cast<std::uint8_t>(physical*13+id);
        auto reference=std::make_unique<MemoryBus>(*bus);
        EncounterManager manager; manager.import_legacy_state(*bus);
        expect(manager.initialize_active_encounter(*bus));
        run_rom(*reference,0x88B5,nullptr,nullptr,0,nullptr,0x88F9,nullptr,false,false,true);
        compare(*bus,*reference,"typed mirrored encounter initialization"); snapshot(manager,*bus); ++initialized;
    }
    for (const unsigned mirror : {0x800u,0x1000u,0x1800u})
    for (const unsigned physical : {0x200u,0x28Cu,0x600u,0x7D0u})
    for (unsigned id=0;id<49;++id)
    for (const std::uint8_t scroll : {0,1,0x7F,0xFF}) {
        auto bus=fixture(static_cast<std::uint16_t>(physical+mirror));
        bus->memory[0x400]=static_cast<std::uint8_t>(id); bus->memory[0xFD]=scroll;
        SceneController scene;
        compare_encounter_interrupt(*bus,scene,"mirrored object initialization complete frame"); ++frames;
    }
    for (const unsigned mirror : {0x800u,0x1000u,0x1800u})
    for (const unsigned physical : {0x200u,0x28Cu,0x3E3u,0x3E4u,0x3E5u,0x3EBu,0x3EFu,0x3F0u,0x400u,0x600u,0x7D0u})
    for (unsigned clear=1;clear<=3;++clear)
    for (unsigned alias=0;alias<8;++alias)
    for (const std::uint16_t entry : {0x8010,0xC081})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto bus=fixture(static_cast<std::uint16_t>(physical+mirror));
        bus->memory[0x411]=1; bus->memory[0x41C]=static_cast<std::uint8_t>(clear+32*alias);
        word(*bus,0x70,0x9A2A); word(*bus,0x6E,0x6000); bus->memory[0x6000]=0x81;
        auto reference=std::make_unique<MemoryBus>(*bus);
        SceneController scene; NoGameplayCalls calls;
        if (entry==0x8010) expect(scene.try_advance_bank_three_interrupt(*bus,calls));
        else expect(scene.try_advance_interrupt(*bus,calls,incoming_x).has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,entry,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*bus,*reference,"mirrored object clearing complete interrupt");
        expect(calls.count==0 && bus->hardware_reads==reference->hardware_reads && expected_x==incoming_x);
        snapshot(scene.encounters(),*bus);
        if (entry==0xC081) ++nmis; else ++frames;
    }
    // Exercise the exit through both complete entries, including original
    // audio and the bank-zero mapper restore, not only the isolated prefix.
    for (const unsigned mirror : {0x800u,0x1000u,0x1800u})
    for (const unsigned physical : {0x200u,0x28Cu,0x600u,0x7D0u})
    for (const std::uint16_t entry : {0x8010,0xC081})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto bus=fixture(static_cast<std::uint16_t>(physical+mirror));
        bus->memory[0x411]=1; bus->memory[0x418]=4; bus->memory[0x41D]=0xB3;
        word(*bus,0x70,0x9A2A);
        auto reference=std::make_unique<MemoryBus>(*bus);
        SceneController scene; NoGameplayCalls calls;
        if (entry==0x8010) expect(scene.try_advance_bank_three_interrupt(*bus,calls));
        else expect(scene.try_advance_interrupt(*bus,calls,incoming_x).has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,entry,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*bus,*reference,"mirrored object timed exit complete interrupt");
        expect(calls.count==0 && bus->memory[0xFB]==0 && bus->hardware_reads==reference->hardware_reads && expected_x==incoming_x);
        snapshot(scene.encounters(),*bus);
        if (entry==0xC081) ++nmis; else ++frames;
    }
    for (const unsigned mirror : {0x800u,0x1000u,0x1800u})
    for (const std::uint8_t id : {2,6,0x0E}) {
        auto bus=fixture(static_cast<std::uint16_t>(0x28C+mirror));
        bus->memory[0x400]=id; bus->use_controller_samples=true;
        SceneController scene;
        for (unsigned tick=0;tick<16384 && bus->memory[0xFB]==3;++tick) {
            bus->writes.clear(); bus->controller_samples={};
            if ((tick&7)==0) bus->controller_samples[0][(bus->memory[0x418]&15)==3 ? 1 : 0]=1;
            compare_encounter_interrupt(*bus,scene,"mirrored dialogue lifecycle ID="+std::to_string(id));
            snapshot(scene.encounters(),*bus); ++connected;
        }
        expect(bus->memory[0xFB]==0);
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {1,0,1}; }
    };
    for (const std::uint16_t pointer : {0,0x100,0x7D1,0x800,0x900,0xFD1,0x1000,0x1100,0x17D1,0x1800,0x1900,0x1FD1,0x2000,0x4016,0x6000,0xFFFF})
    for (const bool nmi : {false,true}) {
        auto bus=fixture(pointer); const auto before=bus->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        expect(nmi ? !scene.try_advance_interrupt(*bus,calls,0xA7,&buttons) :
            !scene.try_advance_bank_three_interrupt(*bus,calls,&buttons));
        expect(bus->memory==before && bus->writes.empty() && bus->mapped==3 && bus->hardware_reads==0 &&
            bus->controller_reads==0 && calls.count==0 && buttons.samples==0); ++rejected;
    }
    std::cout << starts << " typed object starts; " << contracts << " isolated mirror contracts; " <<
        initialized << " initialization and " << exited << " exit prefixes matched ROM; " <<
        frames << " complete frames; " << nmis << " NMIs; " << connected << " connected dialogue frames; " <<
        rejected << " atomic invalid-span rejections\n";
}

void check_encounter_object(const MemoryBus& seed) {
    unsigned initialized=0, visuals=0, records=0, advances=0, frames=0, unused=0, nmis=0, rejected=0;
    const auto snapshot = [&](const EncounterManager& manager, const MemoryBus& native) {
        expect(manager.state().object.valid());
        EncounterManager restored; restored.restore(manager.state());
        auto exported=std::make_unique<MemoryBus>(native);
        const auto address=manager.state().object.address;
        for (unsigned i=0; i<48; ++i) exported->memory[address+i]=0xA5;
        for (const std::uint16_t field : {0x6A,0x6B,0x6C,0x6D,0x6E,0x6F,0x70,0x71,0x72,0x408,0x409,
                0x40A,0x40B,0x411,0x418,0x419,0x41B,0x41C,0x41E}) exported->memory[field]=0xA5;
        restored.export_legacy_state(*exported); expect(exported->memory==native.memory);
        for (unsigned i=0; i<12; ++i) {
            const auto& sprite=restored.state().object.sprites[i];
            expect(sprite.y==native.memory[address+4*i] && sprite.tile==native.memory[address+4*i+1] &&
                sprite.attributes==native.memory[address+4*i+2] && sprite.x==native.memory[address+4*i+3]);
        }
    };
    const auto prefix = [&](MemoryBus& native, unsigned operation) {
        auto reference=std::make_unique<MemoryBus>(native);
        // Record+4 can cross $07FF. Original CPU reads use the NES RAM
        // mirrors, independently of the native data-address wrapper.
        reference->mirror_cpu_ram=true;
        EncounterManager manager; manager.import_legacy_state(native);
        bool supported=false;
        if (operation==0) supported=manager.initialize_active_encounter(native);
        if (operation==1) supported=manager.load_encounter_visual(native);
        if (operation==2) supported=manager.load_current_encounter_record(native);
        expect(supported);
        run_rom(*reference,operation==0 ? 0x88B5 : operation==1 ? 0x8A69 : 0x88D4,
            nullptr,nullptr,0,nullptr,operation==1 ? 0 : 0x88F9,nullptr,false,false,true);
        compare(native,*reference,"typed encounter object prefix "+std::to_string(operation)+
            " record="+std::to_string(reference->memory[0x6C] | (reference->memory[0x6D]<<8)));
        snapshot(manager,native);
    };
    const auto fixture = [&](std::uint16_t object, std::uint16_t record, std::uint8_t scroll) {
        auto bus=encounter_fixture(seed,0,4);
        for (unsigned i=0x200; i<0x800; ++i) bus->memory[i]=static_cast<std::uint8_t>(i*37+11);
        bus->memory[0x400]=1; bus->memory[0x402]=2; bus->memory[0x410]=4; bus->memory[0x411]=1;
        bus->memory[0x5C]=static_cast<std::uint8_t>(object); bus->memory[0x5D]=static_cast<std::uint8_t>(object >> 8);
        bus->memory[0x6C]=static_cast<std::uint8_t>(record); bus->memory[0x6D]=static_cast<std::uint8_t>(record >> 8);
        bus->memory[0x70]=bus->memory[0x71]=0xFF; bus->memory[0xFD]=scroll;
        bus->memory[0x6000]=0x45; bus->memory[0x6001]=0x97;
        bus->memory[0x6002]=0xF9; bus->memory[0x6003]=2; bus->memory[0x6004]=0;
        return bus;
    };
    for (unsigned id=0; id<49; ++id)
    for (unsigned scroll=0; scroll<256; ++scroll)
    for (const std::uint16_t object : {0x200,0x258,0x2B0,0x300,0x3D3,0x3DF,0x3EB,0x3EF,0x400,0x410,0x600,0x7D0}) {
        auto bus=fixture(object,0x6000,static_cast<std::uint8_t>(scroll));
        bus->memory[0x400]=static_cast<std::uint8_t>(id);
        prefix(*bus,0); ++initialized;
    }
    for (unsigned parameter=0; parameter<256; ++parameter)
    for (unsigned scroll=0; scroll<256; ++scroll)
    for (unsigned cached=0; cached<2; ++cached) {
        auto bus=fixture(0x600,0x6000,static_cast<std::uint8_t>(scroll));
        bus->memory[0x6002]=static_cast<std::uint8_t>(parameter*13+7);
        bus->memory[0x6004]=static_cast<std::uint8_t>(parameter);
        if (cached) {
            const auto selected=static_cast<std::uint16_t>(0x9A2A+static_cast<std::uint8_t>(parameter*12));
            bus->memory[0x70]=static_cast<std::uint8_t>(selected); bus->memory[0x71]=static_cast<std::uint8_t>(selected >> 8);
        }
        prefix(*bus,1); ++visuals;
    }
    for (unsigned object=0x200; object<=0x7D0; ++object)
    for (const std::uint8_t parameter : {0,1,21,0x80,0xFF})
    for (const std::uint8_t scroll : {0,0xFD,0xFF}) {
        auto bus=fixture(static_cast<std::uint16_t>(object),static_cast<std::uint16_t>(object+9),scroll);
        // The parameter overlaps glyph slot three's tile. It must be read
        // after that tile is written, not eagerly cached with the record.
        bus->memory[object+11]=0xF9; bus->memory[object+12]=2; bus->memory[object+13]=parameter;
        prefix(*bus,1); ++visuals;
    }
    for (unsigned record=0; record<0x800; ++record) {
        auto bus=fixture(0x600,static_cast<std::uint16_t>(record),static_cast<std::uint8_t>(record));
        prefix(*bus,2); ++records;
    }
    for (unsigned record=0; record<0x800; ++record)
    for (const std::uint8_t held : {0,1})
    for (const bool has_tile : {false,true}) {
        auto bus=fixture(0x600,static_cast<std::uint16_t>(record-5),0x28);
        bus->memory[0x6E]=0; bus->memory[0x6F]=0x60;
        bus->memory[0x41B]=0; bus->memory[0x10B]=held;
        auto reference=std::make_unique<MemoryBus>(*bus);
        reference->mirror_cpu_ram=true;
        EncounterManager manager; manager.import_legacy_state(*bus);
        const auto result=manager.begin_next_record(*bus,has_tile); expect(manager.native_frame_supported());
        run_rom(*reference,has_tile ? 0x8985 : 0x8998,nullptr,nullptr,0,nullptr,0x89BA,nullptr,false,false,true);
        compare(*bus,*reference,"typed record advance alias"); snapshot(manager,*bus);
        const bool end=reference->memory[0x6E]==0xFF && reference->memory[0x6F]==0xFF;
        expect(result==(end ? EncounterRecordAdvance::EndOfList : held ? EncounterRecordAdvance::Ready : EncounterRecordAdvance::Waiting));
        ++advances;
    }
    for (unsigned id=0; id<49; ++id)
    for (const std::uint8_t scroll : {0,1,0x7F,0xFF}) {
        auto bus=encounter_fixture(seed,0,4); bus->memory[0x400]=static_cast<std::uint8_t>(id); bus->memory[0xFD]=scroll;
        SceneController scene;
        compare_encounter_interrupt(*bus,scene,"typed encounter initialization complete frame"); ++frames;
    }
    for (unsigned object=0; object<0x10000; ++object) {
        auto bus=encounter_fixture(seed,0,4);
        bus->memory[0x5C]=static_cast<std::uint8_t>(object); bus->memory[0x5D]=static_cast<std::uint8_t>(object >> 8);
        bus->memory[0x411]=1; bus->memory[0x412]=1; bus->memory[0x41C]=4; bus->memory[0x418]=7;
        bus->memory[0x6F]=bus->memory[0x71]=0x50;
        SceneController scene;
        compare_encounter_interrupt(*bus,scene,"queued clear frame ignores current object pointer"); ++unused;
    }
    for (const std::uint16_t object : {0,0x100,0x200,0x7D0,0x7D1,0x800,0x2000,0x4016,0x6000,0xFFFF}) {
        auto bus=encounter_fixture(seed,0,4);
        bus->memory[0x5C]=static_cast<std::uint8_t>(object); bus->memory[0x5D]=static_cast<std::uint8_t>(object >> 8);
        bus->memory[0x411]=2; bus->memory[0x412]=1; bus->memory[0x41C]=255; bus->memory[0x418]=255;
        auto reference=std::make_unique<MemoryBus>(*bus);
        SceneController scene; NoGameplayCalls calls;
        const auto result=scene.try_advance_interrupt(*bus,calls,0x37); expect(result.has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC081,nullptr,&expected_x,0x37,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*bus,*reference,"unused object complete NMI");
        expect(calls.count==0 && result->cpu_x==expected_x && bus->hardware_reads==reference->hardware_reads); ++nmis;
    }
    for (const std::uint16_t object : {0,0x100,0x7D1,0x800,0x2000,0x4016,0x6000,0xFFFF}) {
        auto bus=encounter_fixture(seed,0,4);
        bus->memory[0x5C]=static_cast<std::uint8_t>(object); bus->memory[0x5D]=static_cast<std::uint8_t>(object >> 8);
        const auto before=bus->memory; SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_bank_three_interrupt(*bus,calls) && bus->memory==before && bus->writes.empty() &&
            bus->hardware_reads==0 && bus->controller_reads==0 && calls.count==0); ++rejected;
    }
    std::cout << initialized << " typed object initializers, " << visuals << " visual loads, " << records <<
        " record reloads and " << advances << " record advances matched ROM; " << frames <<
        " initialization frames; " << unused << " unused-pointer frames; " << nmis << " NMIs; " <<
        rejected << " atomic unsafe-object rejections\n";
}

void check_encounter_dispatch(const MemoryBus& seed) {
    unsigned decodes=0, lookups=0, prefixes=0, cold=0, warm=0, nmis=0, rejected=0, rejected_nmis=0;
    const auto fixture = [&](std::uint8_t state, std::uint16_t unused, std::uint8_t delay) {
        auto bus=encounter_fixture(seed,0,4);
        bus->memory[0x411]=1; bus->memory[0x418]=state; bus->memory[0x41D]=delay;
        bus->memory[0x72]=0x77;
        bus->memory[0x6A]=bus->memory[0x6C]=0x26; bus->memory[0x6B]=bus->memory[0x6D]=0x96;
        for (const std::uint16_t pointer : {0x56,0x58,0x6E,0x70}) {
            bus->memory[pointer]=static_cast<std::uint8_t>(unused);
            bus->memory[pointer+1]=static_cast<std::uint8_t>(unused>>8);
        }
        if ((state & 15)==5) {
            bus->memory[0x56]=bus->memory[0x58]=0;
            bus->memory[0x57]=bus->memory[0x59]=0x60;
            bus->memory[0x6000]=0xFF; // Paired streams hold; unrelated pointers stay cold.
        }
        return bus;
    };
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {1,0,1}; }
    };
    const auto reject = [&](MemoryBus& bus, bool nmi) {
        const auto before=bus.memory;
        const auto before_writes=bus.writes;
        const auto before_hardware=bus.hardware_reads, before_controller=bus.controller_reads;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        const bool admitted=nmi ? scene.try_advance_interrupt(bus,calls,0x37,&buttons).has_value() :
            scene.try_advance_bank_three_interrupt(bus,calls,&buttons);
        if (admitted) throw std::runtime_error("encounter rejection admitted state="+std::to_string(before[0x418])+
            " delay="+std::to_string(before[0x41D])+" frame="+std::to_string(before[0x10])+
            " ptr56="+std::to_string(before[0x56] | (before[0x57]<<8))+
            " ptr58="+std::to_string(before[0x58] | (before[0x59]<<8))+
            " ptr6C="+std::to_string(before[0x6C] | (before[0x6D]<<8))+
            " ptr6E="+std::to_string(before[0x6E] | (before[0x6F]<<8))+
            " ptr70="+std::to_string(before[0x70] | (before[0x71]<<8)));
        if (!(bus.memory==before && bus.writes==before_writes && bus.hardware_reads==before_hardware &&
            bus.controller_reads==before_controller && bus.mapped==3 && calls.count==0 && buttons.samples==0))
            throw std::runtime_error("encounter rejection effects state="+std::to_string(before[0x418])+
                " delay="+std::to_string(before[0x41D])+" frame="+std::to_string(before[0x10])+
                " nmi="+std::to_string(nmi)+" ram="+std::to_string(bus.memory!=before)+
                " writes="+std::to_string(bus.writes.size()-before_writes.size())+
                " hardware="+std::to_string(bus.hardware_reads-before_hardware)+
                " controller="+std::to_string(bus.controller_reads-before_controller)+
                " bank="+std::to_string(bus.mapped)+" calls="+std::to_string(calls.count)+
                " samples="+std::to_string(buttons.samples));
        if (nmi) ++rejected_nmis; else ++rejected;
    };
    for (unsigned raw=0; raw<256; ++raw) {
        auto bus=fixture(static_cast<std::uint8_t>(raw),0x5000,0);
        const auto before=bus->memory;
        const auto dispatch=EncounterScriptDispatch::read(*bus,static_cast<std::uint8_t>(raw));
        expect(dispatch.has_value()==((raw & 15)<7));
        if (dispatch) {
            const auto entry=static_cast<std::uint16_t>(0x8CFE + 2*(raw & 15));
            expect(dispatch->cpu_address==(bus->read(entry) | (bus->read(entry+1)<<8)) &&
                static_cast<unsigned>(dispatch->handler)==(raw & 15));
        }
        expect(bus->memory==before && bus->writes.empty()); ++decodes;

        bus->memory[0x400]=static_cast<std::uint8_t>(raw);
        auto reference=std::make_unique<MemoryBus>(*bus);
        const auto address=encounter_program_list_address(*bus,static_cast<std::uint8_t>(raw));
        run_rom(*reference,0x88B5,nullptr,nullptr,0,nullptr,0x88CE,nullptr,false,false,true);
        expect(address==(reference->memory[0x6A] | (reference->memory[0x6B]<<8)) && bus->writes.empty()); ++lookups;
    }
    for (unsigned raw=0; raw<256; ++raw)
    for (const std::uint16_t source : {0x2000,0x2007,0x4016,0x5000,0x5FFF})
    for (const std::uint8_t clear : {4,33,255}) {
        auto bus=fixture(static_cast<std::uint8_t>(raw),source,0);
        bus->memory[0x412]=1; bus->memory[0x41C]=clear;
        bus->memory[0x6C]=static_cast<std::uint8_t>(source); bus->memory[0x6D]=static_cast<std::uint8_t>(source>>8);
        SceneController scene;
        compare_encounter_interrupt(*bus,scene,"encounter clearing ignores retained dispatch/data"); ++cold;
    }
    for (unsigned raw=0; raw<256; ++raw) {
        if ((raw & 15)>=7) continue;
        for (const std::uint16_t source : {0x2000,0x2007,0x4016,0x5000,0x5FFF})
        for (const std::uint8_t delay : {0,1}) {
            auto bus=fixture(static_cast<std::uint8_t>(raw),source,delay);
            bus->use_controller_samples=true;
            bus->controller_samples[0][0]=(raw>>4) & 1;
            bus->controller_samples[0][1]=(raw>>5) & 1;
            SceneController scene;
            compare_encounter_interrupt(*bus,scene,"encounter selected handler ignores unused data"); ++warm;
        }
        for (unsigned input=0; input<16; ++input) {
            auto bus=fixture(static_cast<std::uint8_t>(raw),0x5000,static_cast<std::uint8_t>(input & 1));
            bus->memory[0x10B]=static_cast<std::uint8_t>(input>>2);
            bus->memory[0x10D]=static_cast<std::uint8_t>(input & 3);
            auto reference=std::make_unique<MemoryBus>(*bus);
            EncounterManager manager; manager.import_legacy_state(*bus);
            manager.advance_active_script(*bus,1); expect(manager.native_frame_supported());
            reference->memory[0x10]=1; bus->memory[0x10]=1;
            run_rom(*reference,0x8866,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*bus,*reference,"encounter typed script dispatch prefix");
            EncounterManager restored; restored.restore(manager.state());
            auto exported=std::make_unique<MemoryBus>(*bus);
            for (const std::uint16_t address : {0x56,0x57,0x58,0x59,0x6A,0x6B,0x6C,0x6D,0x6E,0x6F,0x70,0x71,
                    0x72,0x408,0x409,0x40A,0x40B,0x411,0x412,0x418,0x419,0x41B,0x41C,0x41D,0x41E})
                exported->memory[address]=0xA5;
            restored.export_legacy_state(*exported); expect(exported->memory==bus->memory); ++prefixes;
        }
    }
    for (unsigned raw=0; raw<256; ++raw) if ((raw & 15)>=7) {
        auto bus=fixture(static_cast<std::uint8_t>(raw),0x5000,0); reject(*bus,false);
    }
    for (unsigned slot=0; slot<7; ++slot) {
        const auto raw=static_cast<std::uint8_t>(slot==0 ? 0x10 : slot);
        auto bus=fixture(raw,0x5000,0);
        auto changed=std::make_shared<std::array<std::uint8_t,16384>>(*bus->bank_three);
        const auto at=0xCFE + 2*slot, next=0xCFE + 2*((slot+1)%7);
        (*changed)[at]=(*changed)[next]; (*changed)[at+1]=(*changed)[next+1]; bus->bank_three=changed;
        reject(*bus,false);
        bus->memory[0x412]=1; bus->memory[0x41C]=4;
        SceneController scene;
        compare_encounter_interrupt(*bus,scene,"encounter unused changed handler word"); ++cold;
    }
    for (const std::uint16_t source : {0x2000,0x2007,0x4016,0x5000,0x5FFF})
    for (unsigned kind=0; kind<5; ++kind) {
        auto bus=fixture(kind==1 ? 0 : kind==2 ? 5 : kind==3 ? 0x15 : kind==4 ? 2 : 3,0x6000,2);
        bus->memory[0x6000]=0xFF;
        if (kind==0) bus->memory[0x10]=1; // Even frame consumes visual metadata.
        const auto pointer=kind==0 ? 0x70 : kind==1 ? 0x6E : kind==2 ? 0x56 : kind==3 ? 0x58 : 0x6C;
        bus->memory[pointer]=static_cast<std::uint8_t>(source);
        bus->memory[pointer+1]=static_cast<std::uint8_t>(source>>8);
        if (kind==4 && source==0x5FFF) {
            // $8A69 reads record+2..4. These are cartridge RAM, despite
            // the base lying in the I/O gap; held A actually takes the path.
            bus->use_controller_samples=true; bus->controller_samples[0][0]=1;
            auto nmi_bus=std::make_unique<MemoryBus>(*bus);
            SceneController frame_scene;
            compare_encounter_interrupt(*bus,frame_scene,"encounter record offsets cross into readable RAM"); ++warm;
            auto reference=std::make_unique<MemoryBus>(*nmi_bus);
            SceneController nmi_scene; NoGameplayCalls calls;
            const auto result=nmi_scene.try_advance_interrupt(*nmi_bus,calls,0x37); expect(result.has_value());
            std::uint8_t expected_x=0;
            run_rom(*reference,0xC081,nullptr,&expected_x,0x37,nullptr,0,nullptr,false,false,true,200000,true);
            compare(*nmi_bus,*reference,"encounter record boundary complete NMI");
            expect(calls.count==0 && result->cpu_x==expected_x && nmi_bus->hardware_reads==reference->hardware_reads); ++nmis;
            continue;
        }
        reject(*bus,false);
        if (kind==4) reject(*bus,true); // Held A must be covered before any production mapper/input work.
    }
    for (const std::uint8_t raw : {0,1,2,3,4,5,6,7,8,15,0x80,0x81,0x82,0x87,0xF6,0xFF})
    for (const std::uint16_t source : {0x2007,0x4016}) {
        auto bus=fixture(raw,source,0); bus->memory[0x412]=1; bus->memory[0x41C]=4;
        auto reference=std::make_unique<MemoryBus>(*bus);
        SceneController scene; NoGameplayCalls calls;
        const auto result=scene.try_advance_interrupt(*bus,calls,0x37); expect(result.has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC081,nullptr,&expected_x,0x37,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*bus,*reference,"encounter unused data complete NMI");
        expect(calls.count==0 && result->cpu_x==expected_x && bus->hardware_reads==reference->hardware_reads); ++nmis;
    }
    {
        auto bus=fixture(0,0x5000,0);
        bus->memory[0x70]=0x2A; bus->memory[0x71]=0x9A;
        SceneController scene;
        for (unsigned tick=0; tick<2; ++tick) {
            compare_encounter_interrupt(*bus,scene,"encounter delayed source remains unused"); ++warm;
        }
        reject(*bus,false);
    }
    std::cout << decodes << " typed encounter decodes, " << lookups << " original list selections and " <<
        prefixes << " dispatch prefixes matched ROM; " << cold << " clearing/cold-table frames; " <<
        warm << " cold-pointer handler frames; " << nmis << " NMIs; " << rejected <<
        " atomic frame rejections; " << rejected_nmis << " atomic NMI rejections\n";
}

void check_encounter_drawing(const MemoryBus& seed) {
    unsigned prefixes=0, frames=0, nmis=0, continuations=0, rejections=0;
    const auto check_video = [&](const ReadbackMemoryBus& native, const ReadbackMemoryBus& reference) {
        expect(native.vram==reference.vram && native.ppu_address==reference.ppu_address &&
            native.ppu_buffer==reference.ppu_buffer && native.high_next==reference.high_next &&
            native.hardware_reads==reference.hardware_reads);
    };
    const auto check_snapshot = [&](const EncounterManager& manager, const ReadbackMemoryBus& native) {
        EncounterManager restored; restored.restore(manager.state());
        auto exported=std::make_unique<ReadbackMemoryBus>(native);
        for (unsigned i=0; i<6; ++i) exported->memory[0x50+i]=0xA5;
        for (unsigned i=0; i<9; ++i) exported->memory[0x60+i]=0xA5;
        for (const std::uint16_t address : {0x410,0x411,0x412,0x416,0x417,0x41C}) exported->memory[address]=0xA5;
        restored.export_legacy_state(*exported);
        expect(exported->memory==native.memory);
    };
    const auto prefix = [&](ReadbackMemoryBus& native) {
        auto reference=std::make_unique<ReadbackMemoryBus>(native);
        EncounterManager manager; manager.import_legacy_state(native);
        expect(manager.advance_encounter_draw(native));
        run_rom(*reference,0x8EE9,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
        compare(native,*reference,"encounter typed drawing prefix");
        check_video(native,*reference); check_snapshot(manager,native); ++prefixes;
    };
    auto source=encounter_fixture(seed,0,3);
    auto base=std::make_unique<ReadbackMemoryBus>(*source);
    base->memory[0x411]=0x81;
    base->memory[0x60]=0x85; base->memory[0x61]=0x28;
    base->memory[0x62]=0xA4; base->memory[0x63]=0x28;
    base->memory[0x64]=0xF0; base->memory[0x65]=0xF2;
    base->memory[0x66]=0x58; base->memory[0x67]=0xFF; base->memory[0x68]=0xFF;
    base->memory[0x416]=base->memory[0x417]=15;
    for (unsigned i=0; i<6; ++i) base->memory[0x50+i]=static_cast<std::uint8_t>(i*37+11);
    constexpr std::array<std::uint8_t,4> highs{{0,0x28,0x3F,0xFF}};
    for (unsigned first=0; first<256; ++first)
    for (unsigned second=0; second<256; ++second) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x416]=static_cast<std::uint8_t>(first);
        native->memory[0x417]=static_cast<std::uint8_t>(second);
        native->memory[0x60]=static_cast<std::uint8_t>(first); native->memory[0x61]=highs[second & 3];
        native->memory[0x62]=static_cast<std::uint8_t>(second); native->memory[0x63]=highs[first & 3];
        prefix(*native);
    }
    for (const auto counts : {std::pair<unsigned,unsigned>{0,0},{5,12},{6,13},{1,1}})
    for (unsigned first_low=0; first_low<256; ++first_low)
    for (unsigned second_low=0; second_low<256; ++second_low) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x416]=static_cast<std::uint8_t>(counts.first);
        native->memory[0x417]=static_cast<std::uint8_t>(counts.second);
        native->memory[0x60]=static_cast<std::uint8_t>(first_low); native->memory[0x61]=0xFF;
        native->memory[0x62]=static_cast<std::uint8_t>(second_low); native->memory[0x63]=0xFF;
        prefix(*native);
    }
    for (unsigned countdown=0; countdown<256; ++countdown)
    for (unsigned low=0; low<256; ++low)
    for (const std::uint8_t high : {0x28,0xFE,0xFF}) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x411]=static_cast<std::uint8_t>(countdown);
        native->memory[0x64]=high; native->memory[0x65]=static_cast<std::uint8_t>(low);
        prefix(*native);
    }
    for (unsigned countdown=0; countdown<256; ++countdown)
    for (const std::uint8_t low : {0,0xDF,0xE0,0xFF}) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x411]=static_cast<std::uint8_t>(countdown);
        native->memory[0x64]=0x28; native->memory[0x65]=low;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(scene.try_advance_bank_three_interrupt(*native,calls));
        run_rom(*reference,0x8010,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"encounter drawing complete frame");
        check_video(*native,*reference); expect(calls.count==0); ++frames;
    }
    for (const std::uint8_t countdown : {0,1,2,0x0B,0x80,0x81,0x8B,0xFF})
    for (const std::uint8_t low : {0,0xDF,0xE0,0xFF}) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x411]=countdown; native->memory[0x64]=0x28; native->memory[0x65]=low;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        const auto result=scene.try_advance_interrupt(*native,calls,0x37); expect(result.has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC081,nullptr,&expected_x,0x37,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"encounter drawing complete NMI");
        check_video(*native,*reference); expect(calls.count==0 && result->cpu_x==expected_x); ++nmis;
    }
    for (unsigned countdown=0; countdown<256; ++countdown) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x411]=static_cast<std::uint8_t>(countdown);
        native->memory[0x64]=0x28; native->memory[0x65]=0xE0;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        EncounterManager manager; manager.import_legacy_state(*native);
        for (unsigned tick=0; tick<300 && native->memory[0x410]==3; ++tick) {
            native->writes.clear(); reference->writes.clear();
            EncounterManager restored; restored.restore(manager.state());
            expect(restored.advance_encounter_draw(*native));
            run_rom(*reference,0x8EE9,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"encounter drawing restored continuation");
            check_video(*native,*reference); check_snapshot(restored,*native);
            manager.restore(restored.state()); ++continuations;
        }
        expect(native->memory[0x410]==4);
    }
    for (const std::uint8_t countdown : {0,2,0x80,0x82}) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x411]=countdown;
        auto changed=std::make_shared<std::array<std::uint8_t,16384>>(*native->bank_three);
        (*changed)[0xF1D]=0; (*changed)[0xF1E]=0x20; native->bank_three=changed;
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_bank_three_interrupt(*native,calls) && native->memory==before &&
            native->writes.empty() && native->hardware_reads==0 && native->controller_reads==0 &&
            calls.count==0 && native->mapped==3); ++rejections;
    }
    std::cout << prefixes << " encounter drawing prefixes, " << frames << " complete interrupts and " <<
        nmis << " complete NMIs matched ROM; " << continuations << " restored drawing steps; " <<
        rejections << " atomic stream rejections\n";
}

void check_encounter_active_ppu(const MemoryBus& seed) {
    unsigned queued=0, clears=0, idle=0, frames=0, rejections=0,
        frame_rejections=0, nmis=0, continuations=0;
    const auto check_video = [&](const ReadbackMemoryBus& native, const ReadbackMemoryBus& reference) {
        expect(native.vram==reference.vram && native.ppu_address==reference.ppu_address &&
            native.ppu_buffer==reference.ppu_buffer && native.high_next==reference.high_next &&
            native.hardware_reads==reference.hardware_reads);
    };
    const auto prefix = [&](ReadbackMemoryBus& native) {
        auto reference=std::make_unique<ReadbackMemoryBus>(native);
        EncounterManager manager; manager.import_legacy_state(native);
        expect(manager.advance_active_ppu(native));
        run_rom(*reference,0x87BA,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
        compare(native,*reference,"encounter active PPU prefix"); check_video(native,*reference);
        EncounterManager restored; restored.restore(manager.state());
        auto exported=std::make_unique<MemoryBus>(); exported->memory.fill(0xA5);
        restored.export_legacy_state(*exported);
        for (const std::uint16_t address : {0x72,0x412,0x419,0x41C,0x418})
            expect(exported->memory[address]==reference->memory[address]);
    };
    auto source=encounter_fixture(seed,0,4);
    auto base=std::make_unique<ReadbackMemoryBus>(*source);
    base->memory[0x411]=1; base->memory[0x418]=3;
    for (unsigned request=1; request<256; ++request)
    for (unsigned offset=0; offset<256; ++offset) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x412]=static_cast<std::uint8_t>(request);
        native->memory[0x72]=static_cast<std::uint8_t>(offset);
        native->memory[0x41C]=static_cast<std::uint8_t>(request+offset);
        native->memory[0x419]=static_cast<std::uint8_t>(request ^ offset);
        prefix(*native); ++queued;
    }
    for (unsigned offset=0; offset<256; ++offset) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x72]=static_cast<std::uint8_t>(offset);
        prefix(*native); ++idle;
    }
    for (unsigned step=1; step<256; ++step) {
        if (((step-1) & 31)>=3) {
            auto native=std::make_unique<ReadbackMemoryBus>(*base);
            native->memory[0x41C]=static_cast<std::uint8_t>(step);
            EncounterManager manager; manager.import_legacy_state(*native);
            const auto before=native->memory;
            expect(!manager.advance_active_ppu(*native) && native->memory==before && native->writes.empty() &&
                manager.state().clearing_step==step && native->hardware_reads==0); ++rejections;
            SceneController scene; NoGameplayCalls calls;
            expect(!scene.try_advance_bank_three_interrupt(*native,calls) && native->memory==before &&
                native->writes.empty() && native->hardware_reads==0 && native->controller_reads==0 &&
                calls.count==0 && native->mapped==3); ++frame_rejections;
            continue;
        }
        // Every safe encounter-object start, including a marker that aliases
        // the clear counter ($03EF + $2D = $041C) and other state fields.
        for (unsigned object=0x200; object<=0x7D0; ++object) {
            auto native=std::make_unique<ReadbackMemoryBus>(*base);
            native->memory[0x41C]=static_cast<std::uint8_t>(step);
            native->memory[0x5C]=static_cast<std::uint8_t>(object);
            native->memory[0x5D]=static_cast<std::uint8_t>(object>>8);
            native->memory[0xFF]=(object & 1) ? 0xFF : 0xB4;
            prefix(*native); ++clears;
        }
    }
    for (unsigned step=0; step<256; ++step)
    for (const std::uint8_t request : {1,0x80,0xFF})
    for (const std::uint8_t offset : {0,0x35,0xFF}) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x412]=request; native->memory[0x41C]=static_cast<std::uint8_t>(step);
        native->memory[0x72]=offset; native->memory[0x419]=static_cast<std::uint8_t>(step ^ offset);
        native->memory[0x408]=0xFF;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(scene.try_advance_bank_three_interrupt(*native,calls));
        run_rom(*reference,0x8010,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"encounter queued tile full frame");
        check_video(*native,*reference); expect(calls.count==0); ++frames;
    }
    for (unsigned step=1; step<256; ++step) {
        if (((step-1) & 31)>=3) continue;
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x41C]=static_cast<std::uint8_t>(step);
        native->memory[0x408]=0xFF;
        native->memory[0x6F]=0x60; native->memory[0x6000]=0x25;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(scene.try_advance_bank_three_interrupt(*native,calls));
        run_rom(*reference,0x8010,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"encounter aliased clear full frame");
        check_video(*native,*reference); expect(calls.count==0); ++frames;
    }
    for (unsigned step=1; step<256; ++step) {
        if (((step-1) & 31)>=3) continue;
        const auto pointer=static_cast<unsigned>(0x820 + 8*((step-1) & 31));
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        auto changed=std::make_shared<std::array<std::uint8_t,16384>>(*native->bank_three);
        (*changed)[pointer]=0; (*changed)[pointer+1]=0x20; native->bank_three=changed;
        native->memory[0x41C]=static_cast<std::uint8_t>(step);
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_bank_three_interrupt(*native,calls) && native->memory==before &&
            native->writes.empty() && native->hardware_reads==0 && native->controller_reads==0 &&
            calls.count==0 && native->mapped==3); ++frame_rejections;
        // A pending tile never consults the invalid clear-stream pointer.
        native->memory[0x412]=1; native->memory[0x408]=0xFF;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        expect(scene.try_advance_bank_three_interrupt(*native,calls));
        run_rom(*reference,0x8010,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"encounter queued tile bypasses unsafe clear source");
        check_video(*native,*reference); expect(calls.count==0); ++frames;
    }
    for (unsigned step=1; step<256; ++step) {
        if (((step-1) & 31)>=3) continue;
        for (const std::uint8_t pending : {0,1}) {
            auto native=std::make_unique<ReadbackMemoryBus>(*base);
            native->memory[0x41C]=static_cast<std::uint8_t>(step);
            native->memory[0x412]=pending; native->memory[0x72]=0xFF;
            native->memory[0x408]=0xFF;
            native->memory[0x6F]=0x60; native->memory[0x6000]=0x25;
            auto reference=std::make_unique<ReadbackMemoryBus>(*native);
            SceneController scene; NoGameplayCalls calls;
            const auto result=scene.try_advance_interrupt(*native,calls,0x37);
            expect(result.has_value());
            std::uint8_t expected_x=0;
            run_rom(*reference,0xC081,nullptr,&expected_x,0x37,nullptr,0,nullptr,false,false,true,200000,true);
            compare(*native,*reference,"encounter active PPU complete NMI");
            check_video(*native,*reference); expect(calls.count==0 && result->cpu_x==expected_x); ++nmis;
        }
    }
    for (const std::uint8_t offset : {0,0x0F,0xF0,0xFF}) {
        auto native=std::make_unique<ReadbackMemoryBus>(*base);
        native->memory[0x418]=0; native->memory[0x72]=offset;
        native->memory[0x41D]=2; native->memory[0x10]=1;
        native->memory[0x6F]=0x60;
        for (unsigned i=0; i<256; ++i) native->memory[0x6000+i]=(i & 1) ?
            static_cast<std::uint8_t>(0x80 | (i & 0x7F)) : 0x40;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        EncounterManager manager; manager.import_legacy_state(*native);
        for (unsigned tick=0; tick<128; ++tick) {
            native->writes.clear(); reference->writes.clear();
            manager.advance_active_script(*native,1);
            run_rom(*reference,0x8866,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"encounter script-to-PPU typed cursor");
            native->writes.clear(); reference->writes.clear();
            expect(manager.advance_active_ppu(*native));
            run_rom(*reference,0x87BA,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"encounter restored glyph continuation");
            check_video(*native,*reference);
            EncounterManager restored; restored.restore(manager.state());
            auto exported=std::make_unique<ReadbackMemoryBus>(*native);
            for (const std::uint16_t address : {0x72,0x412,0x419,0x41C,0x418}) exported->memory[address]=0xA5;
            restored.export_legacy_state(*exported); expect(exported->memory==native->memory);
            native=std::move(exported); manager.restore(restored.state()); ++continuations;
        }
    }
    std::cout << queued << " queued tiles, " << clears << " clear prefixes and " << idle <<
        " idle prefixes matched ROM; " << frames << " complete interrupts; " <<
        rejections << " atomic unknown-dispatch rejections; " << frame_rejections <<
        " atomic frame rejections; " << nmis << " complete NMIs; " <<
        continuations << " restored script/glyph continuation pairs\n";
}

void check_encounter_transition_buffer(const MemoryBus& seed) {
    unsigned captures=0, attributes=0, replays=0, frames=0, snapshots=0, zeros=0,
        continuations=0, nmis=0;
    const auto check_video = [&](const ReadbackMemoryBus& native, const ReadbackMemoryBus& reference) {
        expect(native.vram==reference.vram && native.ppu_address==reference.ppu_address &&
            native.ppu_buffer==reference.ppu_buffer && native.high_next==reference.high_next &&
            native.hardware_reads==reference.hardware_reads);
    };
    const auto check_snapshot = [&](const EncounterManager& manager, const ReadbackMemoryBus& reference) {
        EncounterManager restored; restored.restore(manager.state());
        auto exported=std::make_unique<MemoryBus>(); exported->memory.fill(0xA5);
        restored.export_legacy_state(*exported);
        for (unsigned i=0; i<72; ++i) expect(exported->memory[0x440+i]==reference.memory[0x440+i]);
        std::array<bool,184> written{};
        for (const auto& write : reference.writes)
            if (write.first>=0x488 && write.first<=0x53F) {
                written[write.first-0x488]=true;
                if (write.second==0) ++zeros;
            }
        for (unsigned i=0; i<written.size(); ++i)
            expect(exported->memory[0x488+i]==(written[i] ? reference.memory[0x488+i] : 0xA5));
        restored.state().transition_capture_spill.for_each_byte(
            [&](std::uint16_t address, std::uint8_t value) { expect(value==reference.memory[address]); });
        ++snapshots;
    };
    for (unsigned pattern=0; pattern<2; ++pattern) {
        auto source=encounter_fixture(seed,1,1);
        auto base=std::make_unique<ReadbackMemoryBus>(*source);
        for (unsigned i=0; i<base->vram.size(); ++i)
            base->vram[i]=pattern==0 ? 0 : static_cast<std::uint8_t>(i*13+7);
        for (unsigned i=0; i<320; ++i) base->memory[0x440+i]=static_cast<std::uint8_t>(i*37+11);
        for (unsigned saved=0; saved<256; ++saved)
        for (unsigned cursor=0; cursor<256; ++cursor) {
            auto native=std::make_unique<ReadbackMemoryBus>(*base);
            native->memory[0x422]=static_cast<std::uint8_t>(saved);
            native->memory[0x425]=static_cast<std::uint8_t>(cursor);
            native->memory[0x426]=static_cast<std::uint8_t>(cursor+saved);
            native->memory[0x42D]=static_cast<std::uint8_t>(cursor ^ 0xF8);
            native->memory[0xFF]=pattern==0 ? 0xB0 : 0xB4;
            auto reference=std::make_unique<ReadbackMemoryBus>(*native);
            EncounterManager manager; manager.import_legacy_state(*native);
            manager.advance_scene_ppu_transition(*native);
            run_rom(*reference,0x8081,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"transition capture saved/cursor "+
                std::to_string(saved)+"/"+std::to_string(cursor));
            check_video(*native,*reference); check_snapshot(manager,*reference); ++captures;
        }
        for (unsigned index=0; index<256; ++index) {
            auto native=std::make_unique<ReadbackMemoryBus>(*base);
            native->memory[0x421]=9; native->memory[0x42E]=static_cast<std::uint8_t>(index);
            auto reference=std::make_unique<ReadbackMemoryBus>(*native);
            EncounterManager manager; manager.import_legacy_state(*native);
            manager.advance_scene_ppu_transition(*native);
            run_rom(*reference,0x8081,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"transition attribute raw index "+std::to_string(index));
            check_video(*native,*reference); ++attributes;
        }
        for (unsigned index=0; index<256; ++index)
        for (const std::uint8_t step : {1,0xFF}) {
            auto native=std::make_unique<ReadbackMemoryBus>(*base);
            native->memory[0x421]=10; native->memory[0x422]=3;
            native->memory[0x429]=static_cast<std::uint8_t>(index);
            native->memory[0x42A]=step; native->memory[0x42B]=step; native->memory[0x42C]=3;
            auto reference=std::make_unique<ReadbackMemoryBus>(*native);
            EncounterManager manager; manager.import_legacy_state(*native);
            manager.advance_scene_ppu_transition(*native);
            run_rom(*reference,0x8081,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"transition replay saved index "+std::to_string(index));
            check_video(*native,*reference); ++replays;
        }
        for (unsigned state : {1,9})
        for (unsigned index=0; index<256; ++index)
        for (const std::uint8_t cursor : {0,15,31,255}) {
            auto native=std::make_unique<ReadbackMemoryBus>(*base);
            native->memory[0x421]=static_cast<std::uint8_t>(state);
            native->memory[0x422]=static_cast<std::uint8_t>(index);
            native->memory[0x42E]=static_cast<std::uint8_t>(index);
            native->memory[0x425]=cursor;
            auto reference=std::make_unique<ReadbackMemoryBus>(*native);
            SceneController scene; NoGameplayCalls calls;
            expect(scene.try_advance_bank_three_interrupt(*native,calls));
            run_rom(*reference,0x8010,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true,200000,true);
            compare(*native,*reference,"transition complete buffer frame");
            check_video(*native,*reference); expect(calls.count==0); ++frames;
        }
    }
    // Restore after each capture. Derive cumulative destinations from the
    // ROM trace, poison them, then export the typed snapshot before resuming.
    for (unsigned pattern=0; pattern<2; ++pattern)
    for (unsigned saved=0; saved<256; ++saved) {
        auto source=encounter_fixture(seed,1,1);
        auto native=std::make_unique<ReadbackMemoryBus>(*source);
        for (unsigned i=0; i<native->vram.size(); ++i)
            native->vram[i]=pattern==0 ? 0 : static_cast<std::uint8_t>(i*17+19);
        native->memory[0x422]=static_cast<std::uint8_t>(saved);
        native->memory[0x425]=0xFF;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        EncounterManager manager; manager.import_legacy_state(*native);
        std::array<bool,184> footprint{};
        for (unsigned tick=0; tick<16 && native->memory[0x421]==1; ++tick) {
            native->writes.clear(); reference->writes.clear();
            manager.advance_scene_ppu_transition(*native);
            run_rom(*reference,0x8081,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"transition restored capture continuation");
            check_video(*native,*reference);
            for (const auto& write : reference->writes)
                if (write.first>=0x488 && write.first<=0x53F) footprint[write.first-0x488]=true;
            EncounterManager restored; restored.restore(manager.state());
            auto rehydrated=std::make_unique<ReadbackMemoryBus>(*native);
            for (unsigned i=0; i<72; ++i) rehydrated->memory[0x440+i]=0xA5;
            for (unsigned i=0; i<footprint.size(); ++i)
                if (footprint[i]) rehydrated->memory[0x488+i]=0xA5;
            restored.export_legacy_state(*rehydrated);
            expect(rehydrated->memory==native->memory);
            native=std::move(rehydrated); manager.restore(restored.state()); ++continuations;
        }
        // Enter attribute restore with captured spill retained. Its raw
        // first read can select those bytes; later reads use row indices.
        auto state=manager.state(); state.ppu_transition_state=9;
        state.ppu_attribute_index=static_cast<std::uint8_t>(saved);
        manager.restore(state);
        native->memory[0x421]=reference->memory[0x421]=9;
        native->memory[0x42E]=reference->memory[0x42E]=static_cast<std::uint8_t>(saved);
        native->writes.clear(); reference->writes.clear();
        manager.advance_scene_ppu_transition(*native);
        run_rom(*reference,0x8081,nullptr,nullptr,0,nullptr,0,nullptr,false,false,true);
        compare(*native,*reference,"transition capture-to-attribute continuation");
        check_video(*native,*reference); ++continuations;
    }
    for (unsigned state : {1,9})
    for (const std::uint8_t index : {8,49,63,64,71,72,240,255})
    for (const std::uint8_t cursor : {31,255})
    for (unsigned pattern=0; pattern<2; ++pattern) {
        auto source=encounter_fixture(seed,1,state);
        auto native=std::make_unique<ReadbackMemoryBus>(*source);
        for (unsigned i=0; i<native->vram.size(); ++i)
            native->vram[i]=pattern==0 ? 0 : static_cast<std::uint8_t>(i*13+7);
        for (unsigned i=0; i<320; ++i) native->memory[0x440+i]=static_cast<std::uint8_t>(i*37+11);
        native->memory[0x422]=index; native->memory[0x42E]=index; native->memory[0x425]=cursor;
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        const auto result=scene.try_advance_interrupt(*native,calls,0x37);
        expect(result.has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC081,nullptr,&expected_x,0x37,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"transition buffer complete NMI");
        check_video(*native,*reference); expect(calls.count==0 && result->cpu_x==expected_x); ++nmis;
    }
    expect(zeros!=0);
    std::cout << captures << " transition captures, " << attributes << " raw attribute restores, " <<
        replays << " tile replays and " << frames << " complete interrupts matched ROM; " <<
        snapshots << " snapshot checks with " << zeros << " zero spill writes; " <<
        continuations << " restored continuation steps; " << nmis << " complete NMIs\n";
}

std::unique_ptr<MemoryBus> interrupt_fixture(const MemoryBus& seed, unsigned bank) {
    if (bank==0) return room_interrupt_fixture(seed,3,0,7);
    if (bank==1) return pause_fixture(seed,2);
    if (bank==3) return encounter_fixture(seed,0,4);
    if (bank==5) {
        auto bus=scene_program_fixture(seed,3);
        bus->memory[0x600]=0; bus->memory[0x500]=7; bus->memory[0x526]=2;
        return bus;
    }
    if (bank==6) {
        auto bus=room_interrupt_fixture(seed,3,0,7); bus->memory[0xFB]=6; return bus;
    }
    auto bus=std::make_unique<MemoryBus>(seed);
    for (unsigned i=0;i<0x800;++i) bus->memory[i]=0;
    bus->memory[0xFB]=static_cast<std::uint8_t>(bank);
    bus->memory[0xFF]=0xB0; bus->memory[0xFE]=0x18;
    bus->memory[0x38]=0xC8; bus->memory[0x3A]=0x90; bus->memory[0x3B]=1;
    bus->memory[0x14]=bank==2 ? 0x10 : 0x20;
    bus->memory[0x17]=bank==2 ? 0x50 : 0x0B;
    if (bank==4) bus->memory[0x500]=6;
    return bus;
}

void check_readback_interrupts(const MemoryBus& seed) {
    unsigned compared = 0;
    for (const std::uint8_t control : {0x40,0x42,0x7F,0xC0,0xC2,0xFF})
    for (const std::uint8_t frame : {6,8})
    for (const std::uint8_t tile : {0x80,0xFF}) {
        auto source = interrupt_fixture(seed,4);
        auto native = std::make_unique<ReadbackMemoryBus>(*source);
        native->memory[0x500] = frame; native->memory[0x502] = 2;
        native->memory[0x54A] = 0x21; native->memory[0x54B] = 0xFE;
        native->memory[0x54C] = control;
        native->vram.fill(tile); native->use_controller_samples = true;
        auto reference = std::make_unique<ReadbackMemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        const auto result = scene.try_advance_interrupt(*native,calls,0x40);
        if (!result) throw std::runtime_error("readback NMI rejected control/frame " +
            std::to_string(control) + "/" + std::to_string(frame));
        std::vector<std::uint16_t> delays; std::uint8_t expected_x = 0;
        run_rom(*reference,0xC081,&delays,&expected_x,0x40);
        for (const auto delay : delays) reference->elapse_cpu_cycles(delay);
        compare(*native,*reference,"readback complete NMI");
        expect(calls.count == 0 && result->cpu_x == expected_x &&
            native->hardware_reads == reference->hardware_reads &&
            native->vram == reference->vram && native->ppu_buffer == reference->ppu_buffer &&
            native->ppu_address == reference->ppu_address && native->high_next == reference->high_next);
        ++compared;
    }
    std::printf("Known PPU readback complete interrupts matched ROM: %u\n",compared);
}

NativeInterruptResult compare_interrupt_dispatch(MemoryBus& native, SceneController& scene,
    std::uint8_t incoming_x, const std::string& label) {
        const auto bank=native.memory[0xFB];
        auto reference=std::make_unique<MemoryBus>(native);
        NoGameplayCalls calls;
        const auto result=scene.try_advance_interrupt(native,calls,incoming_x);
        if (!result) throw std::runtime_error(label+" rejected");
        std::uint8_t expected_x=0; std::vector<std::uint16_t> delays;
        try { run_rom(*reference,0xC081,bank==4 ? &delays : nullptr,&expected_x,incoming_x,
            nullptr,0,nullptr,bank==5,bank==1,bank==3); }
        catch (const std::exception& error) { throw std::runtime_error(label+": "+error.what()); }
        for (const auto delay : delays) reference->elapse_cpu_cycles(delay);
        compare(native,*reference,label);
        expect(calls.count==0 && static_cast<unsigned>(result->route)==bank && result->cpu_x==expected_x &&
            native.hardware_reads==reference->hardware_reads);
        return *result;
}

void check_interrupt_dispatch(const MemoryBus& seed) {
    unsigned compared=0,unavailable_sources=0;
    for (const std::uint8_t control : {0x40,0x42,0x7F,0xC0,0xC2,0xFF})
    for (const std::uint8_t tile : {0,0x20,0x40,0x7F,0x80,0xFE,0xFF})
    for (const std::uint8_t frame : {6,8}) {
        auto native=interrupt_fixture(seed,4); SceneController scene;
        native->memory[0x500]=frame; native->memory[0x502]=2;
        native->memory[0x54A]=0x21; native->memory[0x54B]=0xFE;
        native->memory[0x54C]=control; native->memory[0x2007]=tile;
        const unsigned count=(control&63)==0 ? 64 : control&63;
        for (unsigned i=0;i<68;++i) native->memory[0x54E + count+i]=0xFF;
        native->use_controller_samples=true;
        std::uint8_t cpu_x=0x40;
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,"maze symbolic readback "+
                std::to_string(control)+"/"+std::to_string(tile)+"/"+
                std::to_string(frame)+"/"+std::to_string(tick)).cpu_x;
            if (tick==0) expect(native->memory[0x54D]==tile && native->memory[0x54D+count]==0xFF);
            ++compared;
        }
    }
    for (const std::uint8_t control : {0x41,0xC1})
    for (const std::uint8_t tile : {0,0x20,0x40,0x7F,0x80,0xFE,0xFF})
    for (const std::uint8_t frame : {6,8}) {
        auto native=interrupt_fixture(seed,4); SceneController scene;
        native->memory[0x500]=frame; native->memory[0x502]=2;
        native->memory[0x54A]=0x21; native->memory[0x54B]=0xFE;
        native->memory[0x54C]=control; native->memory[0x2007]=tile;
        native->use_controller_samples=true;
        compare_interrupt_dispatch(*native,scene,0x40,"maze single-tile repeat readback "+
            std::to_string(control)+"/"+std::to_string(tile)+"/"+std::to_string(frame));
        expect(native->memory[0x54D]==tile && native->memory[0x54E]==0xFF);
        ++compared;
    }
    for (const unsigned packets : {257u,511u})
    for (const std::uint8_t frame : {6,8}) {
        auto native=interrupt_fixture(seed,4); SceneController scene;
        native->memory[0x500]=frame; native->memory[0x502]=4;
        native->memory[0x520]=0x20; native->memory[0x521]=0;
        native->memory[0x522]=0xC1; native->memory[0x525]=0x60;
        native->memory[0x523]=0; native->memory[0x524]=0x60;
        for (unsigned packet=0;packet<packets;++packet) {
            const auto address=0x6000+packet*4;
            native->memory[address]=0x20; native->memory[address+1]=0;
            native->memory[address+2]=0x41; native->memory[address+3]=0x33;
        }
        native->memory[0x6000+packets*4]=0xFF;
        native->use_controller_samples=true;
        compare_interrupt_dispatch(*native,scene,0x40,"maze long PPU stream "+
            std::to_string(packets)+"/"+std::to_string(frame)); ++compared;
    }
    for (const std::uint16_t stream : {0,0xFC,0x6000})
    for (const std::uint8_t frame : {6,8}) {
        auto native=interrupt_fixture(seed,4); SceneController scene;
        native->memory[0x500]=frame; native->memory[0x502]=4;
        native->memory[0x520]=0x20; native->memory[0x521]=0;
        native->memory[0x522]=0xC1; native->memory[0x525]=0x60;
        native->memory[0x523]=static_cast<std::uint8_t>(stream);
        native->memory[0x524]=static_cast<std::uint8_t>(stream>>8);
        native->memory[stream]=0x20; native->memory[stream+1]=0xEF;
        native->memory[stream+2]=stream==0xFC ? 0x81 : 1;
        native->memory[stream+3]=0x31; native->memory[stream+4]=0xFF;
        native->use_controller_samples=true;
        // Classify by the original parser's actual source reads, rather
        // than guessing from the starting pointer. $FC crosses into stack
        // data; a stream terminating before that boundary remains valid.
        auto observed=std::make_unique<MemoryBus>(*native); bool unavailable=false;
        try { std::vector<std::uint16_t> delays; run_rom(*observed,0xC081,&delays,nullptr,0x40); }
        catch (const std::runtime_error& error) {
            unavailable=std::string(error.what()).find("PPU oracle unsupported data source")!=std::string::npos;
            if (!unavailable) throw;
        }
        if (unavailable) {
            const auto before=native->memory; const auto mapped=native->mapped; NoGameplayCalls calls;
            auto owner_before=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_before);
            expect(!scene.try_advance_interrupt(*native,calls,0x40));
            auto owner_after=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_after);
            expect(native->memory==before && native->mapped==mapped && native->writes.empty() &&
                native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 &&
                owner_before->memory==owner_after->memory); ++unavailable_sources;
        } else {
            compare_interrupt_dispatch(*native,scene,0x40,"maze admitted PPU stream "+
                std::to_string(stream)+"/"+std::to_string(frame)); ++compared;
        }
    }
    for (unsigned enemy=0;enemy<4;++enemy)
    for (const std::uint8_t split : {0,0x18})
    for (const std::uint8_t oam : {0,0xE0,0xFC,0xFF}) {
        auto native=interrupt_fixture(seed,4); SceneController scene;
        native->memory[0x500]=8; native->memory[0xFE]=split;
        native->memory[0x300]=3; native->memory[0x301]=1;
        native->memory[0x303]=oam; native->memory[0x309]=0xC0;
        native->memory[0x30E]=static_cast<std::uint8_t>(enemy);
        native->memory[0x310]=enemy==3 ? 0xC6 : 0xCA;
        native->memory[0x318]=enemy==3 ? 7 : 21;
        native->memory[0x31B]=0x1E;
        // $956B's established palette packet must exist before a death
        // hit queues its next-frame palette restore.
        native->memory[0x526]=0x3F; native->memory[0x527]=0;
        native->memory[0x528]=0x20; native->memory[0x549]=0xFF;
        for (unsigned color=0;color<32;++color) native->memory[0x529+color]=0x0F;
        native->use_controller_samples=true;
        std::uint8_t cpu_x=0x40;
        // Carry the native memory and outgoing X through the next drawing
        // interrupt as well as the removal/hit interrupt itself.
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,
                "maze header hit "+std::to_string(enemy)+"/"+std::to_string(split)+"/"+
                std::to_string(oam)+"/"+std::to_string(tick)).cpu_x;
            ++compared;
        }
    }
    for (unsigned bank=0;bank<7;++bank)
    for (unsigned mapped=0;mapped<7;++mapped)
    for (const std::uint8_t incoming : {0,0xA7,0xFF})
    for (const std::uint8_t status : {0,0x40,0x80,0xFF})
    for (const std::uint8_t pressed : {0,1,2,8,0xFF}) {
        auto native=interrupt_fixture(seed,bank); SceneController scene;
        native->mapped=static_cast<std::uint8_t>(mapped);
        native->memory[0x2002]=status; native->memory[0x10D]=pressed;
        native->use_controller_samples=true;
        for (unsigned bit=0;bit<8;++bit) {
            native->controller_samples[0][bit]=(pressed >> bit) & 1;
            native->controller_samples[1][bit]=((pressed ^ 0xAA) >> bit) & 1;
        }
        compare_interrupt_dispatch(*native,scene,incoming,"shared bank/mapped/status/input "+std::to_string(bank)+"/"+
            std::to_string(mapped)+"/"+std::to_string(status)+"/"+std::to_string(pressed)); ++compared;
    }
    {
        auto native=std::make_unique<MemoryBus>(seed);
        reset_entry(*native);
        native->use_controller_samples=true;
        SceneController scene; std::uint8_t cpu_x=8;
        unsigned visited=0, tick=0;
        for (;tick<10000;++tick) {
            native->writes.clear(); native->controller_samples={};
            if ((tick & 7)==0) {
                const auto button=native->memory[0xFB]==5 ? 3 :
                    native->memory[0xFB]==3 && (native->memory[0x418] & 15)==3 ? 1 : 0;
                native->controller_samples[0][button]=1;
            }
            const auto result=compare_interrupt_dispatch(*native,scene,cpu_x,
                "boot interrupt tick "+std::to_string(tick)+" bank "+std::to_string(native->memory[0xFB])+
                " phase "+std::to_string(native->memory[0x14])+" frame "+std::to_string(native->memory[0x500]));
            cpu_x=result.cpu_x; visited |= 1u << static_cast<unsigned>(result.route); ++compared;
            if (native->memory[0xFB]==0 && native->memory[0x14]==3 && native->memory[0x17]==1) break;
        }
        if (tick==10000) throw std::runtime_error("boot never reached ground room: bank/phase/frame/room "+
            std::to_string(native->memory[0xFB])+"/"+std::to_string(native->memory[0x14])+"/"+
            std::to_string(native->memory[0x500])+"/"+std::to_string(native->memory[0x17]));
        expect((visited & ((1u << 0) | (1u << 3) | (1u << 5)))==((1u << 0) | (1u << 3) | (1u << 5)));
        std::cout << tick+1 << " boot-to-ground interrupts matched ROM\n";
        bool paused=false, resumed=false;
        for (unsigned pause_tick=0;pause_tick<32;++pause_tick) {
            native->writes.clear(); native->controller_samples={};
            if (pause_tick==0 || (native->memory[0xFB]==1 && native->memory[0x500]==2 &&
                native->memory[0x10D]==0)) native->controller_samples[0][3]=1;
            const auto result=compare_interrupt_dispatch(*native,scene,cpu_x,
                "connected pause/resume tick "+std::to_string(pause_tick));
            cpu_x=result.cpu_x; ++compared;
            paused |= result.route==InterruptRoute::Pause;
            resumed |= paused && native->memory[0xFB]==0;
            if (resumed && native->memory[0x13A]==0) break;
        }
        expect(paused && resumed && native->memory[0xFB]==0 && native->memory[0x13A]==0);
    }
    for (const std::uint8_t kind : {7,8})
    for (unsigned wait=0;wait<256;++wait) {
        auto native=interrupt_fixture(seed,5); native->mapped=5;
        native->memory[0x500]=0x27;
        native->memory[0x52C]=static_cast<std::uint8_t>(wait); native->memory[0x52D]=kind;
        for (unsigned color=0;color<32;++color) native->memory[0x140+color]=static_cast<std::uint8_t>(color*3);
        auto reference=std::make_unique<MemoryBus>(*native);
        struct Calls final : OpeningCall { unsigned count=0;
            void call(BootBus&,std::uint16_t) override { ++count; } } calls;
        OpeningEngineManager opening; AudioSequenceManager audio;
        opening.import_legacy_state(*native); opening.advance_state(*native,calls,audio);
        run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0,nullptr,true);
        compare(*native,*reference,"opening grouped palette "+std::to_string(kind)+"/"+std::to_string(wait));
        expect(calls.count==0);
        ++compared;
    }
    for (unsigned edge=0;edge<4;++edge) {
        auto native=interrupt_fixture(seed,5); SceneController scene;
        if (edge==0) { native->memory[0x500]=0x6B; native->memory[0x526]=1; }
        if (edge==1) { native->memory[0x600]=0x60; native->memory[0x13A]=2; }
        if (edge==2) { native->memory[0x600]=0x60; native->memory[0x541]=1; native->memory[0x542]=1; }
        if (edge==3) { native=interrupt_fixture(seed,4); native->memory[0xFE]=0; }
        native->mapped=0;
        compare_interrupt_dispatch(*native,scene,0xA7,"interrupt register edge "+std::to_string(edge)); ++compared;
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {8,0xAA,8}; }
    };
    struct Peripheral final : PausePeripheralSource {
        unsigned samples=0;
        std::uint8_t sample_port_one() override { ++samples; return 4; }
    };
    for (unsigned invalid=0;invalid<11;++invalid) {
        const unsigned bank=invalid<7 ? invalid : 0;
        auto native=interrupt_fixture(seed,bank);
        if (invalid==0) native->memory[0x600]=0x60;
        if (invalid==1) native->memory[0x500]=4;
        if (invalid==2) native->memory[0x17]=0xFF;
        if (invalid==3) {
            native->memory[0x411]=1; native->memory[0x6F]=0x50;
            auto delayed=std::make_unique<MemoryBus>(*native); delayed->mapped=5;
            SceneController supported;
            compare_interrupt_dispatch(*delayed,supported,0xA7,"shared delayed unused program source"); ++compared;
            native->memory[0x41D]=2; // The negative fixture must actually consume the I/O source.
        }
        if (invalid==4) native->memory[0x500]=0xFF;
        if (invalid==5) { native->memory[0x600]=0x60; native->memory[0x568]=0; }
        if (invalid==6) native->memory[0x600]=0x60;
        if (invalid==7) native->memory[0xFB]=7;
        if (invalid==8) native->memory[0xC081]=0;
        if (invalid==9) native->expose_prg_banks=false;
        if (invalid==10) { native->memory[0x700]=1; native->memory[0x701]=1; native->memory[0x704]=0x50; }
        native->mapped=5;
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons; Peripheral peripheral;
        if (scene.try_advance_interrupt(*native,calls,0xA7,&buttons,&peripheral))
            throw std::runtime_error("shared interrupt rejection admitted "+std::to_string(invalid));
        expect(native->memory==before && native->writes.empty() && native->mapped==5 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 &&
            buttons.samples==0 && peripheral.samples==0 && scene.phase()==GameplayPhase::Setup);
    }
    {
        auto native=interrupt_fixture(seed,1); native->mapped=5;
        native->memory[0x550]=2; native->memory[0x551]=0; native->memory[0x553]=0;
        SceneController scene; NoGameplayCalls calls; Buttons buttons; Peripheral peripheral;
        const auto result=scene.try_advance_interrupt(*native,calls,0xA7,&buttons,&peripheral);
        expect(result && result->cpu_x==0x10 && buttons.samples==1 && peripheral.samples==1 &&
            native->controller_reads==0 && calls.count==0 && scene.pause().state().auxiliary_edge_count==1);
    }
    std::cout << compared << " dispatcher/palette comparisons matched ROM; "
        <<unavailable_sources<<" observed stack-source interrupts rejected atomically\n";
}

void check_opening_scene_animation(const MemoryBus& seed) {
    struct Calls final : OpeningCall {
        unsigned count=0;
        void call(BootBus&,std::uint16_t) override { ++count; }
    };
    unsigned compared=0;
    for (unsigned previous=0;previous<256;++previous)
    for (const std::uint8_t initial_tile : {0,0x7F,0xFE,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=5;
        native->memory[0xFB]=5; native->memory[0x500]=0x1D;
        native->memory[0x52B]=static_cast<std::uint8_t>(previous);
        auto tick=static_cast<std::uint8_t>(previous+1);
        if (tick>=0x59) tick=0;
        if (tick>=0x14 && tick<0x39) {
            const auto layout=native->bank_five[0x919+tick-0x14];
            native->bank_five[0x93E + layout]=initial_tile;
        }
        auto reference=std::make_unique<MemoryBus>(*native);
        OpeningEngineManager opening; AudioSequenceManager audio; Calls calls;
        opening.import_legacy_state(*native); audio.import_legacy_state(*native);
        opening.advance_state(*native,calls,audio);
        run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0,nullptr,true);
        compare(*native,*reference,"opening animation "+std::to_string(previous)+"/"+
            std::to_string(initial_tile));
        expect(calls.count==0 && opening.state().scene_animation_frame==reference->memory[0x52B]);
        OpeningEngineManager restored; restored.restore(opening.snapshot());
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        expect(exported->memory[0x52B]==native->memory[0x52B]);
        for (unsigned address=0x200;address<0x300;++address)
            expect(exported->memory[address]==native->memory[address]);
        ++compared;
    }
    std::cout << compared << " opening animation states matched ROM\n";
}

void check_ground_projectile(const MemoryBus& seed) {
    auto native=std::make_unique<MemoryBus>(seed);
    auto reference=std::make_unique<MemoryBus>(seed);
    unsigned compared=0, snapshots=0;
    const auto compare_shot=[&](std::uint8_t incoming, bool snapshot) {
        reference->memory=native->memory;
        native->writes.clear(); reference->writes.clear();
        SpriteMotionManager sprites; AudioSequenceManager audio;
        sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        const auto result=sprites.fire_ground_projectile(*native,audio,incoming);
        std::uint8_t expected_x=0;
        run_rom(*reference,0xEEC9,nullptr,&expected_x,incoming);
        compare(*native,*reference,"ground projectile "+std::to_string(compared));
        expect(result==expected_x && sprites.state().ammo_low==reference->memory[0x3A] &&
            sprites.state().ammo_high==reference->memory[0x3B]);
        if (snapshot) {
            SpriteMotionManager restored; restored.restore(sprites.snapshot());
            auto exported=std::make_unique<MemoryBus>(seed); restored.export_legacy_state(*exported);
            for (unsigned address=0x258;address<0x268;++address) expect(exported->memory[address]==reference->memory[address]);
            expect(exported->memory[0x3A]==reference->memory[0x3A] && exported->memory[0x3B]==reference->memory[0x3B]);
            ++snapshots;
        }
        ++compared;
    };
    for (unsigned selector=0;selector<256;++selector)
    for (unsigned occupied=0;occupied<16;++occupied)
    for (const unsigned ammo : {0u,1u,0xFFu,0x100u,0x8000u,0xFF00u,0xFF01u,0xFFFFu})
    for (const std::uint8_t queue : {0,0xFF})
    for (const std::uint8_t incoming : {0,0xA7}) {
        native->memory=seed.memory;
        native->memory[0x36]=static_cast<std::uint8_t>(selector);
        native->memory[0x238]=static_cast<std::uint8_t>(selector*11);
        native->memory[0x23B]=static_cast<std::uint8_t>(selector*7+5);
        native->memory[0x3A]=static_cast<std::uint8_t>(ammo); native->memory[0x3B]=static_cast<std::uint8_t>(ammo>>8);
        native->memory[0x6E0]=queue; native->memory[0x118]=0x55;
        for (unsigned slot=0;slot<4;++slot) {
            native->memory[0x258+4*slot]=(occupied&(1u<<slot))!=0 ? 0x20 : 0xF0;
            native->memory[0x259+4*slot]=0xA5; native->memory[0x25A+4*slot]=0x5A; native->memory[0x25B+4*slot]=0xC3;
        }
        compare_shot(incoming,selector==255);
    }
    for (unsigned y=0;y<256;++y)
    for (unsigned selected=0;selected<4;++selected)
    for (const std::uint8_t facing : {0,0x10}) {
        native->memory=seed.memory; native->memory[0x3A]=1; native->memory[0x3B]=0;
        native->memory[0x36]=facing; native->memory[0x238]=0xFE; native->memory[0x23B]=0xF8;
        native->memory[0x6E0]=0;
        for (unsigned slot=0;slot<4;++slot) native->memory[0x258+4*slot]=slot==selected ? static_cast<std::uint8_t>(y) : 0xE7;
        compare_shot(0xFF,false);
    }
    std::cout << "Ground projectile: " << compared << " ROM matches, " << snapshots << " snapshots\n";
}

void check_underwater_projectile(const MemoryBus& seed) {
    auto native=std::make_unique<MemoryBus>(seed);
    auto reference=std::make_unique<MemoryBus>(seed);
    unsigned compared=0;
    for (unsigned selector=0;selector<256;++selector)
    for (const std::uint8_t pressed : {0,1,2,0xFF})
    for (unsigned occupied=0;occupied<3;++occupied)
    for (const unsigned ammo : {0u,1u,0x100u,0x8000u}) {
        native->memory=seed.memory;
        native->memory[0x36]=static_cast<std::uint8_t>(selector);
        native->memory[0x10D]=pressed;
        native->memory[0x238]=static_cast<std::uint8_t>(selector*11);
        native->memory[0x23B]=static_cast<std::uint8_t>(selector*7+5);
        native->memory[0x3A]=static_cast<std::uint8_t>(ammo);
        native->memory[0x3B]=static_cast<std::uint8_t>(ammo>>8);
        native->memory[0x6E0]=0;
        for (unsigned slot=0;slot<2;++slot)
            native->memory[0x254+slot*4]=slot<occupied ? 0x20 : 0xF0;
        reference->memory=native->memory;
        native->writes.clear(); reference->writes.clear();
        SpriteMotionManager sprites; AudioSequenceManager audio;
        sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        sprites.fire_underwater_projectile(*native,pressed,audio);
        run_rom(*reference,0xF23D);
        compare(*native,*reference,"underwater shot "+std::to_string(selector)+"/"+
            std::to_string(pressed)+"/"+std::to_string(occupied)+"/"+std::to_string(ammo));
        expect(sprites.state().ammo_low==reference->memory[0x3A] &&
            sprites.state().ammo_high==reference->memory[0x3B]);
        for (unsigned index=7;index<9;++index) {
            const auto& shot=sprites.state().sprites[index]; const auto address=0x238+4*index;
            expect(shot.y==reference->memory[address] && shot.tile==reference->memory[address+1] &&
                shot.attributes==reference->memory[address+2] && shot.x==reference->memory[address+3]);
        }
        ++compared;
    }
    std::cout << compared << " underwater projectile cases matched ROM\n";
}

void check_room_input_gate(const MemoryBus& seed) {
    auto native=std::make_unique<MemoryBus>(seed);
    auto reference=std::make_unique<MemoryBus>(seed);
    constexpr std::array<std::uint8_t,8> coordinates{{0,1,7,8,0x77,0x78,0xF8,0xFF}};
    RoomManager rooms;
    unsigned compared=0;
    for (const auto x : coordinates)
    for (const auto y : coordinates)
    for (const std::uint8_t scroll : {0,7})
    for (unsigned held=0;held<256;++held) {
        native->memory[0x13]=reference->memory[0x13]=2;
        native->memory[0x19]=reference->memory[0x19]=scroll;
        native->memory[0x1A]=reference->memory[0x1A]=0x20;
        native->memory[0x238]=reference->memory[0x238]=y;
        native->memory[0x23B]=reference->memory[0x23B]=x;
        native->memory[0x10B]=reference->memory[0x10B]=static_cast<std::uint8_t>(held);
        rooms.import_legacy_state(*native);
        native->writes.clear(); reference->writes.clear();
        rooms.update_input_gate(*native,2,{y,0,0,x},static_cast<std::uint8_t>(held));
        run_rom(*reference,0xF29D); // Retained Y=0, as after $C2D9.
        compare(*native,*reference,"underwater input gate "+std::to_string(x)+"/"+
            std::to_string(y)+"/"+std::to_string(scroll)+"/"+std::to_string(held));
        expect(rooms.state().input_gate_mask==reference->memory[0x3E] &&
            rooms.state().sample_ppu_address==(reference->memory[0x40] | (reference->memory[0x41]<<8)));
        ++compared;
    }
    std::cout << compared << " underwater input gates matched ROM\n";
}

void check_room_ammunition(const MemoryBus& seed) {
    auto native=std::make_unique<MemoryBus>(seed);
    auto reference=std::make_unique<MemoryBus>(seed);
    // Supply the original routine's A=$FF argument without replacing its
    // instructions. CPU-stack bookkeeping remains outside the bus oracle.
    constexpr std::array<std::uint8_t,6> caller{{0xA9,0xFF,0x20,0xB7,0xEE,0x60}};
    for (unsigned i=0;i<caller.size();++i)
        native->memory[0x700+i]=reference->memory[0x700+i]=caller[i];
    SpriteMotionManager sprites;
    for (unsigned amount=0;amount<65536;++amount) {
        SpriteMotionState state{};
        state.ammo_low=static_cast<std::uint8_t>(amount);
        state.ammo_high=static_cast<std::uint8_t>(amount>>8);
        sprites.restore(state);
        native->memory[0x3A]=reference->memory[0x3A]=state.ammo_low;
        native->memory[0x3B]=reference->memory[0x3B]=state.ammo_high;
        native->writes.clear(); reference->writes.clear();
        sprites.spend_room_round(*native);
        std::uint8_t cpu_x=0;
        run_rom(*reference,0x700,nullptr,&cpu_x,0xA7);
        compare(*native,*reference,"room ammunition "+std::to_string(amount));
        expect(cpu_x==0xA7 && sprites.state().ammo_low==reference->memory[0x3A] &&
            sprites.state().ammo_high==reference->memory[0x3B]);
    }
    std::cout << "65536 room ammunition cases matched ROM\n";
}

void check_capture_ppu(const MemoryBus& seed, const char* rom_path, const char* fixture_path,
    unsigned ticks=64, bool advance=false) {
    expect(ticks>0 && ticks<=16384);
    using VideoBus=CapturedPpuBus<MemoryBus>;
    auto chr=std::make_shared<VideoBus::Chr>();
    std::ifstream rom(rom_path,std::ios::binary); rom.seekg(16+8*16384);
    rom.read(reinterpret_cast<char*>(chr->data()),chr->size());
    expect(rom.gcount()==static_cast<std::streamsize>(chr->size()));
    std::ifstream input(fixture_path,std::ios::binary);
    const auto byte=[&]() -> std::uint8_t {
        char value=0; if (!input.get(value)) throw std::runtime_error("truncated PPU capture fixture");
        return static_cast<std::uint8_t>(value);
    };
    const auto little=[&](unsigned size) {
        unsigned value=0; for (unsigned i=0;i<size;++i) value|=unsigned(byte())<<(8*i); return value;
    };
    const auto array=[&](auto& values) { for (auto& value:values) value=byte(); };
    for (const auto expected:std::array<std::uint8_t,8>{{'G','1','3','P','P','U','1',0}}) expect(byte()==expected);
    const auto count=little(4); expect(count>0 && count<1000);
    unsigned frames=0;
    for (unsigned capture=0;capture<count;++capture) {
        const auto size=little(2); std::string name;
        for (unsigned i=0;i<size;++i) name.push_back(static_cast<char>(byte()));
        const auto captured_x=byte();
        auto captured=std::make_unique<VideoBus>(seed,chr); captured->mapped=byte();
        for (unsigned i=0;i<2048;++i) captured->memory[i]=byte();
        for (unsigned i=0;i<8192;++i) captured->memory[0x6000+i]=byte();
        array(captured->mapper); array(captured->ciram); array(captured->palette); array(captured->oam);
        captured->control=byte(); captured->mask=byte(); captured->status=byte(); captured->oam_address=byte();
        captured->address=static_cast<std::uint16_t>(little(2));
        captured->temporary_address=static_cast<std::uint16_t>(little(2));
        captured->second_write=byte()!=0; captured->fine_x=byte(); captured->read_buffer=byte();
        captured->use_controller_samples=true;
        for (unsigned sequence=0;sequence<2;++sequence) {
            auto native=std::make_unique<VideoBus>(*captured);
            SceneController scene; auto cpu_x=captured_x;
            for (unsigned tick=0;tick<ticks;++tick) {
                native->writes.clear(); native->controller_samples={};
                if (sequence!=0) {
                    native->controller_samples[0][advance ? 7 : 4+(tick/16)%4]=1;
                    native->controller_samples[0][0]=(tick%8)==0;
                    native->controller_samples[0][1]=(tick%16)==15;
                }
                const auto bank=native->memory[0xFB];
                const auto label="captured PPU "+name+" sequence "+std::to_string(sequence)+" tick "+
                    std::to_string(tick)+" bank/phase "+std::to_string(bank)+"/"+std::to_string(native->memory[0x14]);
                auto reference=std::make_unique<VideoBus>(*native); NoGameplayCalls calls;
                const auto result=scene.try_advance_interrupt(*native,calls,cpu_x);
                if (!result) throw std::runtime_error(label+" rejected");
                std::uint8_t expected_x=0; std::vector<std::uint16_t> delays;
                try { run_rom(*reference,0xC081,bank==4 ? &delays : nullptr,&expected_x,cpu_x,
                    nullptr,0,nullptr,bank==5,bank==1,bank==3); }
                catch (const std::exception& error) { throw std::runtime_error(label+": "+error.what()); }
                for (const auto delay:delays) reference->elapse_cpu_cycles(delay);
                compare(*native,*reference,label);
                if (!native->same_video(*reference)) throw std::runtime_error(label+" video mismatch");
                expect(calls.count==0 && result->cpu_x==expected_x && native->hardware_reads==reference->hardware_reads);
                cpu_x=result->cpu_x; ++frames;
            }
        }
        std::cout << "PPU capture matched: " << name << std::endl;
    }
    expect(input.peek()==std::char_traits<char>::eof());
    std::cout << frames << " captured PPU interrupt frames matched ROM\n";
}

void check_capture_frames(const MemoryBus& seed, const char* path) {
    // Captured CPU/WRAM, X and PRG mapping only: hardware/input remain the
    // controlled oracle fixture. This is not full FCEUX hardware resumption.
    std::ifstream input(path,std::ios::binary);
    const auto byte=[&]() -> std::uint8_t {
        char value=0; if (!input.get(value)) throw std::runtime_error("truncated capture fixture");
        return static_cast<std::uint8_t>(value);
    };
    const auto little=[&](unsigned bytes) {
        std::uint32_t value=0;
        for (unsigned i=0;i<bytes;++i) value |= std::uint32_t(byte()) << (8*i);
        return value;
    };
    for (const auto expected : std::array<std::uint8_t,8>{{'G','1','3','C','A','P','1',0}})
        expect(byte()==expected);
    const auto count=little(4); expect(count>0 && count<1000);
    for (unsigned capture=0;capture<count;++capture) {
        const auto name_size=little(2); std::string name;
        for (unsigned i=0;i<name_size;++i) name.push_back(static_cast<char>(byte()));
        const auto captured_x=byte(); auto native=std::make_unique<MemoryBus>(seed);
        native->mapped=byte();
        for (unsigned i=0;i<2048;++i) native->memory[i]=byte();
        for (unsigned i=0;i<8192;++i) native->memory[0x6000+i]=byte();
        native->use_controller_samples=true;
        const auto captured=std::make_unique<MemoryBus>(*native);
        for (unsigned sequence=0;sequence<2;++sequence) {
            *native=*captured;
            SceneController scene; auto cpu_x=captured_x;
            for (unsigned tick=0;tick<256;++tick) {
                native->writes.clear();
                native->controller_samples={};
                if (sequence!=0) {
                    native->controller_samples[0][4+(tick/16)%4]=1;
                    native->controller_samples[0][0]=(tick%8)==0;
                    native->controller_samples[0][1]=(tick%16)==15;
                    native->controller_samples[0][3]=(tick%32)==0;
                }
                cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,
                    "captured "+name+" sequence "+std::to_string(sequence)+" tick "+std::to_string(tick)+
                    " bank/phase "+std::to_string(native->memory[0xFB])+"/"+std::to_string(native->memory[0x14])).cpu_x;
            }
        }
        std::cout << "capture matched: " << name << std::endl;
    }
    expect(input.peek()==std::char_traits<char>::eof());
    std::cout << count*512 << " captured interrupt frames matched ROM\n";
}

void check_opening_clear_transitions(const MemoryBus& seed) {
    struct Calls final : OpeningCall {
        unsigned count=0;
        void call(BootBus&,std::uint16_t) override { ++count; }
    };
    unsigned frames=0, interrupts=0;
    for (const std::uint8_t kind : {0x40,0x54,0xC0,0xD4})
    for (const std::uint8_t frame : {8,0x27,0x29,0x88,0xA7,0xA9})
    for (const std::uint8_t wait : {0,1,3,0xFF})
    for (unsigned work=0;work<256;++work) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=5;
        native->memory[0xFB]=5; native->memory[0x500]=frame;
        native->memory[0x52C]=wait; native->memory[0x52D]=kind;
        native->memory[5]=static_cast<std::uint8_t>(work); native->memory[0x6E0]=0;
        auto reference=std::make_unique<MemoryBus>(*native);
        OpeningEngineManager opening; opening.import_legacy_state(*native);
        AudioSequenceManager audio; Calls calls;
        opening.advance_state(*native,calls,audio);
        std::uint8_t expected_x=0xA7;
        run_rom(*reference,0x804F,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"opening clear transition "+std::to_string(kind)+"/"+
            std::to_string(frame)+"/"+std::to_string(wait)+"/"+std::to_string(work));
        expect(calls.count==0 && expected_x==0);
        const auto expected_work=static_cast<std::uint8_t>((kind&0x7F)==0x40 ?
            (work<<1) | ((kind&0x80)!=0 ? 1 : 0) : work);
        expect(native->memory[5]==expected_work && native->memory[0x52C]==wait &&
            native->memory[0x52D]==kind);
        if ((frame&0x7F)==0x29 && wait==0) expect(native->memory[0x118]==0);
        OpeningEngineManager restored; restored.restore(opening.snapshot());
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        for (unsigned i=0;i<32;++i)
            expect(exported->memory[0x140+i]==0x0F && opening.state().transition_palette[i]==0x0F);
        for (unsigned i=0;i<256;++i)
            expect(exported->memory[0x200+i]==0xF0 && opening.state().opening_oam[i]==0xF0);
        const auto scratch=OpeningTransitionScratch::read(*native); scratch.write(*exported);
        expect(exported->memory[5]==expected_work);
        ++frames;
    }
    for (const std::uint8_t mode : {0,0x60})
    for (const std::uint8_t kind : {0x40,0x54,0xC0,0xD4})
    for (const std::uint8_t frame : {8,0x27,0x29,0x88,0xA7,0xA9})
    for (const std::uint8_t incoming_x : {0,0xA7})
    for (unsigned wait=0;wait<256;++wait) {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x600]=mode; native->memory[0x500]=frame;
        native->memory[0x52C]=static_cast<std::uint8_t>(wait); native->memory[0x52D]=kind;
        native->memory[5]=static_cast<std::uint8_t>(wait*37+frame);
        native->memory[0x10D]=0;
        for (unsigned i=0;i<26;++i) native->memory[0x5B8+i]=native->bank_five[0x734+i];
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; Calls calls; std::uint8_t actual_x=0,expected_x=0;
        if (!scene.try_advance_bank_five_interrupt(*native,calls,incoming_x,nullptr,&actual_x))
            throw std::runtime_error("opening clear interrupt rejected");
        run_rom(*reference,0x8010,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,true);
        compare(*native,*reference,"opening clear complete interrupt "+std::to_string(kind)+"/"+
            std::to_string(frame)+"/"+std::to_string(wait)+"/"+std::to_string(mode));
        expect(calls.count==0 && actual_x==expected_x && native->hardware_reads==reference->hardware_reads);
        ++interrupts;
    }
    for (const std::uint8_t kind : {3,0x40,0x54,0xC0,0xD4})
    for (const std::uint8_t frame : {8,0x27,0x29}) {
        auto native=scene_program_fixture(seed,3); native->memory[0x600]=0;
        native->memory[0x500]=frame; native->memory[0x52C]=0; native->memory[0x52D]=kind;
        const unsigned entry=0xAF3+2*(kind&0x7F);
        native->bank_five[entry]=0x8C; // $858C is not a translated entry.
        native->bank_five[entry+1]=0x85;
        const auto before=native->memory; SceneController scene; Calls calls;
        expect(!scene.try_advance_bank_five_interrupt(*native,calls,0xA7));
        expect(native->memory==before && native->writes.empty() && calls.count==0 &&
            native->mapped==5 && native->hardware_reads==0 && native->controller_reads==0);
    }
    std::cout << frames << " opening clear frames and " << interrupts
              << " complete interrupts matched ROM; 15 atomic rejections passed\n";
}

void check_opening_palette_dispatch(const MemoryBus& seed) {
    constexpr std::array<std::uint16_t,17> targets{{
        0x8B09,0x8B12,0x8B29,0x8B3F,0x8B67,0x8B92,0x8BCF,0x8BF0,0x8C48,
        0x8C61,0x8C8E,0x895B,0x858B,0x8589,0x8B33,0x8CBB,0x9004}};
    unsigned prefixes=0, rejected=0, frames=0, interrupts=0, layouts=0;
    const auto fixture = [&](std::uint8_t kind, std::uint8_t wait) {
        auto bus=scene_program_fixture(seed,3);
        bus->memory[0x600]=0; bus->memory[0x52D]=kind; bus->memory[0x52C]=wait;
        bus->memory[5]=0xA7; bus->memory[0x10D]=0;
        for (unsigned color=0;color<32;++color) bus->memory[0x140+color]=static_cast<std::uint8_t>(color*13+7);
        for (unsigned i=0;i<26;++i) bus->memory[0x5B8+i]=bus->bank_five[0x734+i];
        return bus;
    };
    const auto patch = [](MemoryBus& bus, std::uint8_t kind, std::uint16_t target) {
        // Only patch the intentional table, never adjacent executing code.
        expect((kind&0x7F)<11);
        const unsigned entry=0xAF3+static_cast<std::uint8_t>(kind<<1);
        bus.bank_five[entry]=static_cast<std::uint8_t>(target);
        bus.bank_five[entry+1]=static_cast<std::uint8_t>(target>>8);
    };
    const auto prefix = [&](MemoryBus& bus) {
        auto reference=std::make_unique<MemoryBus>(bus);
        OpeningEngineManager opening; opening.import_legacy_state(bus);
        AudioSequenceManager audio;
        const auto result=opening.try_advance_palette_transition(bus,audio);
        expect(result.has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,0x8AE1,nullptr,&expected_x,0xA7);
        compare(bus,*reference,"typed opening palette prefix "+std::to_string(prefixes));
        expect(*result==expected_x);
        OpeningEngineManager restored; restored.restore(opening.snapshot());
        auto exported=std::make_unique<MemoryBus>(bus);
        for (unsigned i=0;i<32;++i) exported->memory[0x140+i]=0xA5;
        exported->memory[0x52C]=exported->memory[0x52D]=0xA5;
        restored.export_legacy_state(*exported);
        for (unsigned i=0;i<32;++i) expect(exported->memory[0x140+i]==bus.memory[0x140+i]);
        expect(exported->memory[0x52C]==bus.memory[0x52C] && exported->memory[0x52D]==bus.memory[0x52D]);
        ++prefixes;
    };
    for (unsigned kind=0;kind<256;++kind)
    for (unsigned wait=0;wait<256;++wait) {
        auto bus=fixture(static_cast<std::uint8_t>(kind),static_cast<std::uint8_t>(wait));
        const unsigned entry=0xAF3+static_cast<std::uint8_t>(kind<<1);
        const auto target=static_cast<std::uint16_t>(bus->bank_five[entry] | (bus->bank_five[entry+1]<<8));
        bool known=false; for (const auto candidate : targets) known|=candidate==target;
        const auto decoded=OpeningPaletteDispatch::read(*bus,static_cast<std::uint8_t>(kind));
        expect(decoded.has_value()==known && bus->writes.empty());
        if (known) {
            expect(decoded->raw_kind==kind && decoded->cpu_address==target &&
                decoded->entry_x==static_cast<std::uint8_t>(kind<<1));
            prefix(*bus);
        } else {
            const auto before=bus->memory;
            OpeningEngineManager opening; opening.import_legacy_state(*bus);
            const auto state=opening.snapshot(); AudioSequenceManager audio;
            expect(!opening.try_advance_palette_transition(*bus,audio));
            expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0 && bus->controller_reads==0);
            expect(opening.state().transition_wait==state.transition_wait &&
                opening.state().transition_kind==state.transition_kind && opening.state().transition_palette==state.transition_palette);
            ++rejected;
        }
    }
    for (unsigned kind=0;kind<11;++kind)
    for (const unsigned alias : {0u,0x80u})
    for (const auto target : targets)
    for (unsigned wait=0;wait<256;++wait) {
        const auto raw=static_cast<std::uint8_t>(kind+alias);
        auto bus=fixture(raw,static_cast<std::uint8_t>(wait)); patch(*bus,raw,target);
        prefix(*bus);
    }
    for (const std::uint8_t kind : {6,8,0x86,0x88})
    for (unsigned step=0;step<3;++step)
    for (unsigned value=0;value<256;++value)
    for (unsigned low=0;low<4;++low) {
        auto bus=fixture(kind,static_cast<std::uint8_t>(4*step+low-1));
        bus->bank_five[((kind&0x7F)==6 ? 0xBED : 0xC5E)+step]=static_cast<std::uint8_t>(value);
        prefix(*bus); ++layouts;
    }
    struct Calls final : OpeningCall {
        unsigned count=0;
        void call(BootBus&,std::uint16_t) override { ++count; }
    };
    const auto compare_frame = [&](MemoryBus& bus) {
        auto reference=std::make_unique<MemoryBus>(bus);
        OpeningEngineManager opening; opening.import_legacy_state(bus);
        AudioSequenceManager audio; Calls calls;
        expect(opening.advance_state(bus,calls,audio)==OpeningFrameResult::Complete);
        run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0,nullptr,true);
        compare(bus,*reference,"typed opening palette frame"); expect(calls.count==0); ++frames;
    };
    // A wrapped wait byte can complete $843C even on the first palette
    // step. Check the shipped table as well as the relocated targets below:
    // its layout reader leaves X=$30/$32, not twice the raw kind.
    for (unsigned kind=0;kind<11;++kind)
    for (const unsigned alias : {0u,0x80u})
    for (const std::uint8_t wait : {0,0xFF}) {
        auto bus=fixture(static_cast<std::uint8_t>(kind+alias),wait);
        bus->memory[0x500]=0x29; compare_frame(*bus);
    }
    for (const auto target : targets)
    for (const std::uint8_t kind : {1,0x81})
    for (const std::uint8_t wait : {0,3,11,15,19,0xFF})
    for (const std::uint8_t frame : {8,0x27,0x29}) {
        auto bus=fixture(kind,wait); patch(*bus,kind,target); bus->memory[0x500]=frame;
        compare_frame(*bus);
    }
    for (const auto target : targets)
    for (const std::uint8_t kind : {1,0x81})
    for (const std::uint8_t wait : {0,3,11,15,19,0xFF})
    for (const std::uint8_t frame : {8,0x27,0x29})
    for (const std::uint8_t mode : {0,0x60})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto bus=fixture(kind,wait); patch(*bus,kind,target); bus->memory[0x500]=frame; bus->memory[0x600]=mode;
        auto reference=std::make_unique<MemoryBus>(*bus);
        SceneController scene; Calls calls; std::uint8_t actual_x=0,expected_x=0;
        expect(scene.try_advance_bank_five_interrupt(*bus,calls,incoming_x,nullptr,&actual_x));
        run_rom(*reference,0x8010,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,true);
        compare(*bus,*reference,"typed opening palette interrupt");
        expect(calls.count==0 && actual_x==expected_x && bus->hardware_reads==reference->hardware_reads);
        ++interrupts;
    }
    std::cout << prefixes << " opening palette prefixes matched ROM (" << layouts << " modified layouts); " <<
        frames << " complete frames; " << interrupts << " interrupts; " << rejected << " unchanged unknown-target prefixes\n";
}

void check_opening_frame_targets(const MemoryBus& seed) {
    std::set<std::uint16_t> targets;
    for (unsigned slot=0;slot<108;++slot)
        targets.insert(static_cast<std::uint16_t>(seed.bank_five[0x61+2*slot] | (seed.bank_five[0x62+2*slot]<<8)));
    for (const std::uint16_t extra : {0x8966,0x90A0,0xC203,0x813B}) targets.insert(extra);
    expect(targets.size()==93);
    unsigned prefixes=0, unknown=0, frames=0, resets=0, rejected_frames=0;
    struct Calls final : OpeningCall {
        unsigned count=0; std::uint16_t last=0;
        void call(BootBus&,std::uint16_t address) override { ++count; last=address; }
    };
    const auto fixture = [&](std::uint8_t raw, std::uint16_t target, unsigned profile) {
        auto bus=scene_program_fixture(seed,3);
        bus->memory[0x600]=0; bus->memory[0x500]=raw;
        const std::uint8_t waits[]{0,1,2,0xFF}, variants[]{0,0x32,0x33,0xFF};
        bus->memory[0x526]=waits[profile]; bus->memory[0x50F]=variants[profile];
        if (profile==2) bus->memory[0x504]=1;
        if (profile==3) bus->memory[0x505]=0x80;
        for (unsigned i=0;i<11;++i) bus->memory[0x513+i]=bus->bank_five[0xF46+i];
        for (unsigned i=0;i<8;++i) bus->memory[0x51E + i]=bus->bank_five[0xFD6+i];
        for (unsigned i=0;i<26;++i) bus->memory[0x5B8+i]=bus->bank_five[0x734+i];
        const unsigned entry=0x61+static_cast<std::uint8_t>(raw<<1);
        bus->bank_five[entry]=static_cast<std::uint8_t>(target);
        bus->bank_five[entry+1]=static_cast<std::uint8_t>(target>>8);
        return bus;
    };
    const auto prefix = [&](MemoryBus& native, std::uint16_t target) {
        auto reference=std::make_unique<MemoryBus>(native);
        const auto raw=native.memory[0x500];
        OpeningEngineManager opening; opening.import_legacy_state(native);
        AudioSequenceManager audio; Calls calls;
        expect(opening.advance_state(native,calls,audio)==OpeningFrameResult::Complete);
        const auto label="opening frame target/raw "+std::to_string(target)+"/"+std::to_string(raw);
        try { run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0,nullptr,true); }
        catch(const std::exception& error) { throw std::runtime_error(label+": "+error.what()); }
        compare(native,*reference,label);
        expect(calls.count==0 && native.hardware_reads==reference->hardware_reads); ++prefixes;
    };
    // These 108 positions are data words. Adjacent out-of-table positions
    // overlap instructions, so never patch them as if they were free data.
    for (unsigned slot=0;slot<108;++slot)
    for (const unsigned alias : {0u,0x80u})
    for (const auto target : targets)
    for (unsigned profile=0;profile<4;++profile) {
        auto native=fixture(static_cast<std::uint8_t>(slot+alias),target,profile);
        prefix(*native,target);
    }
    // These routines never execute the $8139-$8160 instructions that an
    // adjacent table read overlaps. This safely exercises all raw indices,
    // including $FF -> $00 increments, without changing executed code.
    for (unsigned raw=0;raw<256;++raw)
    for (const std::uint16_t target : {0x8386,0x838A,0x86E9,0x8713,0x8717,0x8721,0x8966,0x90A0}) {
        auto native=fixture(static_cast<std::uint8_t>(raw),target,0); prefix(*native,target);
    }
    for (unsigned variant=0;variant<256;++variant)
    for (const std::uint8_t raw : {0,3,0x25,0x6B,0x80,0x83,0xA5,0xEB}) {
        auto native=fixture(raw,0x815D,0); native->memory[0x50F]=static_cast<std::uint8_t>(variant);
        prefix(*native,0x815D);
    }
    // Original words for every raw index, including the instruction bytes
    // beyond the table. Writing each unchanged word leaves code intact.
    for (unsigned raw=0;raw<256;++raw) {
        const auto offset=static_cast<std::uint8_t>(raw<<1);
        const auto target=static_cast<std::uint16_t>(seed.bank_five[0x61+offset] | (seed.bank_five[0x62+offset]<<8));
        auto native=fixture(static_cast<std::uint8_t>(raw),target,1);
        if (targets.count(target)!=0) { prefix(*native,target); continue; }
        auto reference=std::make_unique<MemoryBus>(*native);
        OpeningEngineManager opening; opening.import_legacy_state(*native);
        const auto before=native->memory;
        AudioSequenceManager audio; Calls calls;
        expect(opening.advance_state(*native,calls,audio)==OpeningFrameResult::UnsupportedFrame);
        run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0x805E,nullptr,true);
        expect(native->memory==before && native->writes.empty() && calls.count==0);
        expect((reference->memory[0] | (reference->memory[1]<<8))==target); ++unknown;
    }
    for (unsigned address=0;address<65536;++address) {
        if (targets.count(static_cast<std::uint16_t>(address))!=0) continue;
        auto native=fixture(0,static_cast<std::uint16_t>(address),0);
        auto reference=std::make_unique<MemoryBus>(*native);
        OpeningEngineManager opening; opening.import_legacy_state(*native);
        expect(!opening.supports_frame_dispatch(*native));
        const auto before=native->memory;
        AudioSequenceManager audio; Calls calls;
        expect(opening.advance_state(*native,calls,audio)==OpeningFrameResult::UnsupportedFrame);
        run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0x805E,nullptr,true);
        expect(native->memory==before && native->writes.empty() && calls.count==0);
        expect((reference->memory[0] | (reference->memory[1]<<8))==address); ++unknown;
    }
    for (const auto target : targets)
    for (const std::uint8_t raw : {0,0x6B,0x80,0xEB})
    for (const unsigned profile : {0u,1u})
    for (const std::uint8_t mode : {0,0x60})
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=fixture(raw,target,profile); native->memory[0x600]=mode;
        native->use_controller_samples=true;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; Calls calls; NoGameplayCalls gameplay;
        std::uint8_t actual_x=0,expected_x=0;
        bool accepted=false;
        if (entry==0x8010) accepted=scene.try_advance_bank_five_interrupt(*native,calls,0xA7,nullptr,&actual_x);
        else {
            const auto result=scene.try_advance_interrupt(*native,gameplay,0xA7);
            accepted=result.has_value(); if (result) actual_x=result->cpu_x;
        }
        const auto label="opening target interrupt target/raw/profile/mode/entry "+std::to_string(target)+"/"+
            std::to_string(raw)+"/"+std::to_string(profile)+"/"+std::to_string(mode)+"/"+std::to_string(entry);
        if (!accepted) throw std::runtime_error(label+" rejected");
        run_rom(*reference,entry,nullptr,&expected_x,0xA7,nullptr,0,nullptr,true);
        compare(*native,*reference,label);
        expect(calls.count==0 && gameplay.count==0 && actual_x==expected_x &&
            native->hardware_reads==reference->hardware_reads);
        ++frames; if (target==0x872B && profile==1) ++resets;
    }
    struct Buttons final : InputSource {
        unsigned samples=0; InputFrame sample() override { ++samples; return {8,0,8}; }
    };
    for (const std::uint16_t target : {0,0x04A9,0x008D,0x2005,0xA5C2,0xFFFF})
    for (const std::uint8_t raw : {0,0x6B,0x80,0xEB})
    for (const std::uint8_t mode : {0,0x60}) {
        auto native=fixture(raw,target,1); native->memory[0x600]=mode;
        const auto before=native->memory;
        SceneController scene; Calls calls; Buttons buttons;
        expect(!scene.try_advance_bank_five_interrupt(*native,calls,0xA7,&buttons));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && buttons.samples==0 && calls.count==0); ++rejected_frames;
    }
    std::cout << prefixes << " opening target prefixes; " << unknown << " atomic unclassified target rejects; " <<
        frames << " complete interrupts (" << resets << " reset exits); " << rejected_frames << " atomic unknown frames\n";
}

void check_opening_interrupts(const MemoryBus& seed) {
    struct Calls final : OpeningCall {
        unsigned count=0;
        void call(BootBus&,std::uint16_t) override { ++count; }
    };
    unsigned compared=0;
    for (const std::uint8_t mode : {0,0x60})
    for (const unsigned alias : {0u,0x80u})
    for (unsigned frame=0;frame<108;++frame)
    for (const std::uint8_t countdown : {0,1,2,0xFF})
    for (const std::uint8_t pressed : {0,1,2,8,0xFF}) {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x600]=mode; native->memory[0x500]=static_cast<std::uint8_t>(frame+alias);
        native->memory[0x526]=countdown; native->memory[0x10D]=pressed;
        native->use_controller_samples=true;
        for (unsigned bit=0;bit<8;++bit) {
            native->controller_samples[0][bit]=(pressed >> (7-bit)) & 1;
            native->controller_samples[1][bit]=((pressed ^ 0xAA) >> (7-bit)) & 1;
        }
        for (unsigned i=0;i<11;++i) native->memory[0x513+i]=native->bank_five[0xF46+i];
        for (unsigned i=0;i<8;++i) native->memory[0x51E + i]=native->bank_five[0xFD6+i];
        for (unsigned i=0;i<26;++i) native->memory[0x5B8+i]=native->bank_five[0x734+i];
        auto reference=std::make_unique<MemoryBus>(*native);
        const auto label="opening frame "+std::to_string(frame+alias)+"/"+
            std::to_string(countdown)+"/"+std::to_string(pressed)+"/"+std::to_string(mode);
        SceneController scene; Calls calls;
        std::uint8_t actual_x=0, expected_x=0;
        if (!scene.try_advance_bank_five_interrupt(*native,calls,0xA7,nullptr,&actual_x))
            throw std::runtime_error(label+" rejected");
        try { run_rom(*reference,0x8010,nullptr,&expected_x,0xA7,nullptr,0,nullptr,true); }
        catch (const std::exception& e) { throw std::runtime_error(label+": "+e.what()); }
        compare(*native,*reference,label); expect(calls.count==0 && actual_x==expected_x); ++compared;
    }
    struct MappedInput final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {8,0,8}; }
    };
    for (unsigned invalid=0;invalid<9;++invalid) {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x600]=0; native->memory[0x500]=7;
        if (invalid==0) native->memory[0xFB]=0;
        if (invalid==1) native->bank_five[0x10]=0;
        if (invalid==2) native->bank_five[0x4E]=0;
        if (invalid==3) native->memory[0xFFFD]=0;
        if (invalid==4) native->bank_five[0x61+2*7]=0;
        if (invalid==5) native->memory[0x500]=0x6C;
        if (invalid==6) native->expose_prg_banks=false;
        if (invalid==7) { native->memory[0x600]=0x60; native->memory[0x568]=0; }
        if (invalid==8) {
            native->memory[0x600]=0x60; native->memory[0x301]=16;
            native->memory[0x310]=0xC1; native->memory[0x316]=1; // Unknown nested object target.
        }
        const auto before=native->memory;
        SceneController scene; Calls calls; MappedInput input;
        if (scene.try_advance_bank_five_interrupt(*native,calls,0xA7,&input))
            throw std::runtime_error("opening rejection admitted "+std::to_string(invalid));
        expect(native->memory==before && native->writes.empty() && native->mapped==5 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && input.samples==0);
        expect(scene.phase()==GameplayPhase::Setup);
    }
    {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x600]=0; native->memory[0x500]=7;
        native->observed_x=0xA7;
        SceneController scene; Calls calls; MappedInput input;
        scene.advance_opening_interrupt(*native,calls,&input);
        expect(calls.count==0 && input.samples==1 && native->controller_reads==0);
    }
    std::cout << compared << " opening interrupts matched ROM\n";
}

std::unique_ptr<MemoryBus> long_audio_fixture(const MemoryBus& seed,
    std::uint8_t voice, std::uint8_t repeats) {
    auto bus=audio_voice_fixture(seed,voice);
    bus->memory[0x6000]=0xF1; bus->memory[0x6001]=repeats;
    for (unsigned i=0;i<251;++i) bus->memory[0x6002+i]=0xE1;
    bus->memory[0x60FD]=0xF0; bus->memory[0x60FE]=0; bus->memory[0x60FF]=0x61;
    for (unsigned i=0;i<250;++i) bus->memory[0x6100+i]=0xE1;
    bus->memory[0x61FA]=0xF2; bus->memory[0x61FB]=0x24;
    return bus;
}

void check_room_parameters(const MemoryBus& seed) {
    unsigned copies=0, initializations=0, frames=0, rejected=0, extended=0, snapshots=0;
    const auto copy = [&](std::uint16_t source, std::uint8_t words) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=0; native->mirror_cpu_ram=true;
        for (unsigned i=0;i<0x800;++i) native->memory[i]=static_cast<std::uint8_t>(i*37+11);
        native->memory[0x2C]=0; native->memory[0x2D]=0x60;
        native->memory[0x6000]=static_cast<std::uint8_t>(source);
        native->memory[0x6001]=static_cast<std::uint8_t>(source>>8);
        native->memory[0x6002]=static_cast<std::uint8_t>(words-1);
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        RoomRecord record; record.parameter_address=source; record.parameter_words=words;
        rooms.load_parameters(*native,record);
        run_rom(*reference,0xCC6F,nullptr,nullptr,0,nullptr,0xCC8C);
        compare(*native,*reference,"descending room parameters "+std::to_string(source)+"/"+std::to_string(words));
        expect(native->hardware_reads==reference->hardware_reads && native->controller_reads==reference->controller_reads);
        auto exported=std::make_unique<MemoryBus>(*native);
        for (unsigned i=0;i<32;++i) exported->memory[0x160+i]=0xA5;
        RoomManager restored; restored.restore(rooms.state()); restored.export_legacy_state(*exported);
        expect(exported->memory==native->memory); ++copies;
    };
    for (unsigned source=0;source<65536;++source)
    for (const std::uint8_t words : {1,16}) copy(static_cast<std::uint16_t>(source),words);
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (unsigned source=0x140;source<0x1A0;++source)
    for (std::uint8_t words=2;words<16;++words) copy(static_cast<std::uint16_t>(source+mirror),words);
    for (unsigned room=0;room<256;++room)
    for (const std::uint8_t scroll : {0,1,0x0F,0x10,0x70,0x7F,0xF0,0xFF}) {
        auto native=room_interrupt_fixture(seed,0,0,0); native->mirror_cpu_ram=true;
        native->memory[0x29]=static_cast<std::uint8_t>(room); native->memory[0x2A]=scroll;
        for (unsigned i=0;i<32;++i) native->memory[0x160+i]=static_cast<std::uint8_t>(i*19+7);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; scene.import_legacy_state(*native); scene.initialize_scene(*native);
        run_rom(*reference,0xCBA3);
        compare(*native,*reference,"complete room initialization "+std::to_string(room));
        expect(native->hardware_reads==reference->hardware_reads);
        for (unsigned i=0;i<32;++i) expect(scene.rooms().state().parameters.bytes[i]==native->memory[0x160+i]);
        if (scroll==0) {
            auto exported=std::make_unique<MemoryBus>(*native);
            for (unsigned i=0;i<32;++i) exported->memory[0x160+i]=0xA5;
            auto restored=std::make_unique<SceneController>();
            restored->restore(scene.snapshot()); restored->export_legacy_state(*exported);
            for (unsigned i=0;i<32;++i) expect(exported->memory[0x160+i]==native->memory[0x160+i]);
            ++snapshots;
        }
        ++initializations;
    }
    for (unsigned room=0;room<256;++room)
    for (const std::uint8_t scroll : {0,0x70,0xFF})
    for (unsigned route=0;route<3;++route) {
        const bool program=route==2;
        auto native=program ? scene_program_fixture(seed,0) : room_interrupt_fixture(seed,0,0,0);
        native->mirror_cpu_ram=true;
        native->memory[0x106]=3; native->memory[0x29]=static_cast<std::uint8_t>(room);
        native->memory[0x2A]=scroll;
        auto reference=std::make_unique<MemoryBus>(*native);
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls;
        bool accepted=false;
        std::optional<std::uint8_t> actual_x;
        if (program) {
            const auto result=scene.try_advance_scene_ram_program(*native,calls,0xA7);
            accepted=result.has_value(); if (result) actual_x=result->cpu_x;
        } else if (route==1) {
            const auto result=scene.try_advance_interrupt(*native,calls,0xA7);
            accepted=result.has_value(); if (result) actual_x=result->cpu_x;
        } else {
            actual_x=scene.try_advance_room_interrupt(*native,calls,0xA7); accepted=actual_x.has_value();
        }
        unsigned unsafe=0; std::uint8_t expected_x=0;
        run_rom(*reference,program ? 0x568 : route==1 ? 0xC081 : 0xC9F9,nullptr,&expected_x,0xA7,nullptr,0,nullptr,
            program,false,false,200000,true,nullptr,nullptr,nullptr,false,nullptr,nullptr,nullptr,&unsafe);
        if (unsafe!=0) {
            expect(!accepted && native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
                native->controller_reads==0 && calls.count==0); ++rejected;
        } else {
            if (!accepted) throw std::runtime_error("initialization frame rejected room/program "+std::to_string(room)+"/"+std::to_string(program));
            compare(*native,*reference,"parameter-aware initialization frame");
            expect(calls.count==0 && *actual_x==expected_x && native->hardware_reads==reference->hardware_reads);
            ++frames; if (room>=79) ++extended;
        }
    }
    for (const std::uint16_t missing : {0x8009,0x800A,0x800B}) {
        auto native=room_interrupt_fixture(seed,0,0,0); native->memory[0x106]=3;
        native->unavailable_prg_address=missing;
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_room_interrupt(*native,calls,0xA7));
        expect(native->memory==before && native->writes.empty() && calls.count==0 &&
            native->hardware_reads==0 && native->controller_reads==0);
    }
    std::cout << copies << " room parameter copies; " << initializations << " initializations; " << frames <<
        " complete frames (" << extended << " beyond named descriptors); " << rejected << " atomic unsafe frames; " <<
        snapshots << " full-scene parameter snapshot restores; 3 unavailable descriptor rejections\n";
}

void check_audio_stream_dispatch(const MemoryBus& seed) {
    constexpr std::array<std::uint16_t,13> targets{{
        0xA1BE,0xA1CE,0xA1EA,0xA1FF,0xA22E,0xA237,
        0xA24E,0xA269,0xA284,0xA2A8,0xA2F4,0xA321,0xA32C}};
    constexpr std::array<std::uint16_t,8> original_flows{{
        0xA24E,0xA269,0xA284,0xA2A8,0xA2F4,0xA321,0xA32C,0xA32C}};
    unsigned prefixes=0, unsafe=0, cycles=0, unknown=0, ticks=0, frames=0;
    const auto fixture = [&](bool secondary, unsigned slot, unsigned low,
                             std::uint16_t target, std::uint8_t voice, unsigned mirror, bool safe_envelope=false) {
        auto bus=audio_voice_fixture(seed,voice);
        const auto base=static_cast<std::uint16_t>(0x600+mirror);
        for (unsigned i=0;i<24;++i) bus->memory[0x600+i]=bus->memory[0x700+24*voice+i];
        bus->memory[0x700+24*voice]=0;
        bus->memory[0x609]=0; bus->memory[0x60A]=0x61; bus->memory[0x613]=2;
        bus->memory[0xF0]=static_cast<std::uint8_t>(base); bus->memory[0xF1]=static_cast<std::uint8_t>(base>>8);
        const auto command=static_cast<std::uint8_t>(secondary ? 0xF0+slot+low : 0x80+(slot<<4)+low);
        bus->memory[0x6000]=command; bus->memory[0x6001]=0x24; bus->memory[0x6100]=0x24;
        const auto table=static_cast<unsigned>(secondary ? 0x223E : 0x21AE);
        bus->bank_five[table+2*slot]=static_cast<std::uint8_t>(target);
        bus->bank_five[table+2*slot+1]=static_cast<std::uint8_t>(target>>8);
        const auto executed=(!secondary && target==0xA237) ? original_flows[low&7] : target;
        if (safe_envelope && executed==0xA1CE) {
            // Reassigned command bits can index beyond the eleven original
            // envelope pointers. Supply a known readable entry for positive
            // complete-driver/frame cases; prefix cases retain real data
            // and independently classify their unsafe reads.
            const auto envelope=0x24B6+2*(command&31);
            bus->bank_five[envelope]=0x6C; bus->bank_five[envelope+1]=0xA7;
        }
        if (executed==0xA24E || executed==0xA2A8) {
            bus->memory[0x6001]=0; bus->memory[0x6002]=0x61;
        }
        if (executed==0xA269 || executed==0xA321) {
            bus->memory[0x6001]=3; bus->memory[0x6002]=0x24;
        }
        if (executed==0xA2F4) bus->memory[0x60B]=0xC2;
        bus->memory[0x7C0]=0; bus->memory[0x7C1]=0x61;
        return bus;
    };
    const auto prefix = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        AudioSequenceManager manager; manager.import_legacy_state(native);
        const auto before=native.memory; const auto snapshot=manager.snapshot();
        const bool accepted=manager.try_advance_bound_voice(native);
        unsigned accesses=0; bool cycle=false;
        run_rom(*reference,0xA0C9,nullptr,nullptr,0,nullptr,0,nullptr,true,false,false,
            200000,false,&cycle,nullptr,nullptr,false,nullptr,nullptr,nullptr,&accesses);
        if (cycle || accesses!=0) {
            expect(!accepted && native.memory==before && native.writes.empty() && manager.state()==snapshot);
            if (cycle) ++cycles; else ++unsafe;
            return;
        }
        expect(accepted);
        compare(native,*reference,"audio target dispatch "+std::to_string(prefixes));
        auto exported=std::make_unique<MemoryBus>(native);
        for (const auto& write : reference->writes)
            if (write.first<0x2000) exported->memory[write.first&0x7FF]=0xA5;
        AudioSequenceManager restored; restored.restore(manager.snapshot()); restored.export_legacy_state(*exported);
        expect(exported->memory==native.memory); ++prefixes;
    };
    for (const bool secondary : {false,true})
    for (unsigned slot=0;slot<8;++slot)
    for (unsigned operand=0;operand<(secondary ? 2u : 16u);++operand)
    for (const auto target : targets)
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u}) {
        auto native=fixture(secondary,slot,secondary ? operand*8 : operand,target,voice,mirror);
        prefix(*native);
    }
    // Every other 16-bit target, in either table. Execute the original
    // inline dispatcher only as far as JMP ($4E), never the unknown code.
    for (unsigned target=0;target<65536;++target) {
        bool known=false; for (const auto address : targets) if (address==target) known=true;
        if (known) continue;
        for (const bool secondary : {false,true}) {
            auto native=fixture(secondary,0,0,static_cast<std::uint16_t>(target),0,0);
            auto reference=std::make_unique<MemoryBus>(*native);
            AudioSequenceManager manager; manager.import_legacy_state(*native);
            const auto before=native->memory; const auto snapshot=manager.snapshot();
            expect(!manager.try_advance_bound_voice(*native));
            expect(native->memory==before && native->writes.empty() && manager.state()==snapshot &&
                native->hardware_reads==0 && native->controller_reads==0);
            std::uint16_t stopped=0;
            run_rom(*reference,0xA0C9,nullptr,nullptr,0,nullptr,0,nullptr,true,false,false,
                200000,false,nullptr,nullptr,nullptr,false,nullptr,nullptr,&stopped,nullptr,secondary ? 2 : 1);
            expect(stopped==0xA476 && (reference->memory[0x4E] | (reference->memory[0x4F]<<8))==target);
            ++unknown;
        }
    }
    struct Calls final : AudioCall {
        unsigned count=0; void call(BootBus&,std::uint16_t) override { ++count; }
    };
    for (const bool secondary : {false,true})
    for (unsigned slot=0;slot<8;++slot)
    for (const auto target : targets)
    for (const std::uint8_t voice : {0,4})
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u}) {
        if (secondary && target==0xA237) continue;
        auto native=fixture(secondary,slot,0,target,voice,mirror,true);
        const auto base=static_cast<std::uint16_t>(0x600+mirror);
        native->bank_five[0x2444+2*voice]=static_cast<std::uint8_t>(base);
        native->bank_five[0x2445+2*voice]=static_cast<std::uint8_t>(base>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager manager; manager.import_legacy_state(*native); Calls calls;
        expect(manager.advance_tick(*native,calls)==AudioTickResult::Complete);
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,200000,true);
        compare(*native,*reference,"target-dispatched driver tick"); expect(calls.count==0); ++ticks;
    }
    for (const bool secondary : {false,true})
    for (const auto target : targets)
    for (const std::uint8_t voice : {0,4})
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        if (secondary && target==0xA237) continue;
        const auto sound=fixture(secondary,0,0,target,voice,mirror,true);
        auto native=encounter_fixture(seed,0,4); native->mirror_cpu_ram=true;
        native->memory[0x411]=1; native->memory[0x412]=1; native->memory[0x41C]=4;
        for (unsigned i=0;i<24;++i) native->memory[0x600+i]=sound->memory[0x600+i];
        for (unsigned i=0x6000;i<=0x6100;++i) native->memory[i]=sound->memory[i];
        native->memory[0x7C0]=sound->memory[0x7C0]; native->memory[0x7C1]=sound->memory[0x7C1];
        native->bank_five=sound->bank_five;
        const auto base=static_cast<std::uint16_t>(0x600+mirror);
        native->bank_five[0x2444+2*voice]=static_cast<std::uint8_t>(base);
        native->bank_five[0x2445+2*voice]=static_cast<std::uint8_t>(base>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(entry==0x8010 ? scene.try_advance_bank_three_interrupt(*native,calls) :
            scene.try_advance_interrupt(*native,calls,0xA7).has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,entry,nullptr,&expected_x,0xA7,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"target-dispatched complete interrupt");
        expect(calls.count==0 && expected_x==0xA7 && native->hardware_reads==reference->hardware_reads); ++frames;
    }
    std::cout << prefixes << " target-dispatched prefixes; " << unsafe << " unsafe contexts; " << cycles <<
        " original nested cycles; " << unknown << " atomic unknown targets; " << ticks << " driver ticks; " << frames << " interrupts\n";
}

void check_audio_bound_stream(const MemoryBus& seed) {
    unsigned prefixes=0, rejected=0, cycles=0, ticks=0, frames=0, context_rejections=0;
    const auto fixture = [&](std::uint16_t base, std::uint8_t voice, std::uint8_t command) {
        auto bus=audio_voice_fixture(seed,voice);
        std::array<std::uint8_t,24> record{};
        for (unsigned i=0;i<24;++i) record[i]=bus->memory[0x700+24*voice+i];
        record[9]=0; record[10]=0x61; record[19]=2;
        if ((command&7)==4) record[11]=0xC2;
        for (unsigned i=0;i<24;++i) bus->memory[(base+i)&0x7FF]=record[i];
        bus->memory[0xF0]=static_cast<std::uint8_t>(base); bus->memory[0xF1]=static_cast<std::uint8_t>(base>>8);
        bus->memory[0x6000]=command; bus->memory[0x6001]=0x24; bus->memory[0x6100]=0x24;
        bus->memory[0x7C0]=0; bus->memory[0x7C1]=0x61;
        if (command>=0xF0 && ((command&7)==0 || (command&7)==3)) {
            bus->memory[0x6001]=0; bus->memory[0x6002]=0x61;
        }
        if (command>=0xF0 && ((command&7)==1 || (command&7)==5)) {
            bus->memory[0x6001]=3; bus->memory[0x6002]=0x24;
        }
        return bus;
    };
    const auto prefix = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        const auto before=native.memory;
        AudioSequenceManager manager; manager.import_legacy_state(native);
        const auto state=manager.snapshot();
        const auto accepted=manager.try_advance_bound_voice(native);
        unsigned unsafe=0; bool cycle=false;
        try {
            run_rom(*reference,0xA0C9,nullptr,nullptr,0,nullptr,0,nullptr,true,false,false,
                200000,false,&cycle,nullptr,nullptr,false,nullptr,nullptr,nullptr,&unsafe);
        } catch (const std::exception& error) {
            throw std::runtime_error("bound stream base "+std::to_string(before[0xF0] | (before[0xF1]<<8))+": "+error.what());
        }
        if (cycle || unsafe!=0) {
            expect(!accepted && native.memory==before && native.writes.empty() && manager.state()==state);
            ++rejected; if (cycle) ++cycles; return;
        }
        if (!accepted) throw std::runtime_error("bound stream rejected prefix "+std::to_string(prefixes)+" base "+
            std::to_string(before[0xF0] | (before[0xF1]<<8)));
        compare(native,*reference,"live bound stream "+std::to_string(prefixes));
        auto restored_memory=std::make_unique<MemoryBus>(native);
        for (const auto& write : reference->writes)
            if (write.first<0x2000) restored_memory->memory[write.first&0x7FF]=0xA5;
        AudioSequenceManager restored; restored.restore(manager.snapshot()); restored.export_legacy_state(*restored_memory);
        expect(restored_memory->memory==native.memory); ++prefixes;
    };
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (const unsigned physical : {0x200u,0x240u,0x600u,0x680u})
    for (unsigned voice=0;voice<8;++voice)
    for (unsigned command=0;command<256;++command) {
        auto native=fixture(static_cast<std::uint16_t>(physical+mirror),static_cast<std::uint8_t>(voice),static_cast<std::uint8_t>(command));
        prefix(*native);
    }
    for (unsigned base=0;base<0x2000;++base)
    for (const std::uint8_t command : {0,0xCF,0xF6}) {
        auto native=fixture(static_cast<std::uint16_t>(base),static_cast<std::uint8_t>((base>>5)&7),command);
        prefix(*native);
    }
    for (unsigned progress=0;progress<256;++progress)
    for (const std::uint8_t delta : {1,0x80,0xFF})
    for (const std::uint8_t note : {0x0F,0x7F}) {
        auto native=fixture(0x600,0,note);
        native->memory[0x614]=delta; native->memory[0x615]=static_cast<std::uint8_t>(progress);
        prefix(*native);
    }
    for (unsigned selector=0;selector<256;++selector)
    for (const std::uint8_t command : {0x24,0xF6,0xF7}) {
        auto native=fixture(0x600,0,command);
        native->memory[0xF4]=static_cast<std::uint8_t>(selector); prefix(*native);
    }
    // Finite repeats, changed source pointers, and an exact control cycle.
    for (const std::uint8_t count : {0,1,2,0xFF}) {
        auto native=fixture(0x600,0,0xF1);
        native->memory[0x6001]=count; native->memory[0x6002]=0xE1;
        native->memory[0x6003]=0xF2; native->memory[0x6004]=0x24;
        prefix(*native);
    }
    {
        auto native=fixture(0x600,0,0xF0);
        native->memory[0x6002]=0x60; prefix(*native);
    }
    // A call rebinds $F0/$F1 to a record in WRAM. Its reads are allowed,
    // but the subsequent record stores must reject atomically. The stack
    // aliases below also cover rebinding to writable CPU RAM.
    {
        auto native=fixture(0x600,0,0xF3);
        native->memory[0x60B]=0xF0; native->memory[0x60C]=0;
        native->memory[0x6006]=0; native->memory[0x6007]=0x61;
        prefix(*native);
    }
    for (const std::uint16_t source : {0x100,0x900,0x2000,0x4016}) {
        auto native=fixture(0x600,0,0x24);
        native->memory[0x603]=static_cast<std::uint8_t>(source);
        native->memory[0x604]=static_cast<std::uint8_t>(source>>8);
        prefix(*native);
    }
    for (const std::uint16_t stack : {2,4,5,8,9,0xEF,0xF0,0xF1,0xF2,0xF3,0xF4,0xFF,0x7FF}) {
        auto native=fixture(0x600,0,0xF3);
        native->memory[0x60B]=static_cast<std::uint8_t>(stack);
        native->memory[0x60C]=static_cast<std::uint8_t>(stack>>8);
        native->memory[0x6001]=0x10; native->memory[0x6010]=0xF4; native->memory[0x6003]=0x25;
        prefix(*native);
    }
    {
        auto native=fixture(0x600,0,0xF3);
        native->memory[0x60B]=0xF3; native->memory[0x60C]=0;
        const auto before=native->memory;
        AudioSequenceManager manager; manager.import_legacy_state(*native);
        const auto snapshot=manager.snapshot();
        expect(!manager.try_advance_bound_voice(*native,true));
        expect(native->memory==before && native->writes.empty() && manager.state()==snapshot &&
            native->hardware_reads==0 && native->controller_reads==0); ++context_rejections;
    }
    for (const bool flow : {false,true}) {
        auto native=fixture(0x600,0,flow ? 0xF0 : 0x80);
        native->bank_five[flow ? 0x223E : 0x21AE]=0;
        const auto before=native->memory;
        AudioSequenceManager manager; manager.import_legacy_state(*native);
        const auto snapshot=manager.snapshot();
        expect(!manager.try_advance_bound_voice(*native));
        expect(native->memory==before && native->writes.empty() && manager.state()==snapshot);
        ++context_rejections;
    }
    struct Calls final : AudioCall {
        unsigned count=0; void call(BootBus&,std::uint16_t) override { ++count; }
    };
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (unsigned voice=0;voice<8;++voice)
    for (const std::uint8_t command : {0x24,0xA0,0xCF,0xD8,0xE3,0xF0,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7}) {
        const auto address=static_cast<std::uint16_t>(0x600+mirror);
        auto native=fixture(address,static_cast<std::uint8_t>(voice),command);
        native->memory[0x700+24*voice]=0;
        native->bank_five[0x2444+2*voice]=static_cast<std::uint8_t>(address);
        native->bank_five[0x2445+2*voice]=static_cast<std::uint8_t>(address>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager manager; manager.import_legacy_state(*native); Calls calls;
        expect(manager.advance_tick(*native,calls)==AudioTickResult::Complete);
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0,nullptr,true,false,false,200000,true);
        compare(*native,*reference,"bound stream driver"); expect(calls.count==0); ++ticks;
    }
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (const std::uint8_t voice : {0,4})
    for (const std::uint8_t command : {0x24,0xA0,0xCF,0xD8,0xE3,0xF0,0xF1,0xF2,0xF3,0xF4,0xF5,0xF6,0xF7})
    for (const std::uint16_t entry : {0x8010,0xC081})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        const auto address=static_cast<std::uint16_t>(0x600+mirror);
        const auto sound=fixture(address,voice,command);
        auto native=encounter_fixture(seed,0,4); native->mirror_cpu_ram=true;
        native->memory[0x411]=1; native->memory[0x412]=1; native->memory[0x41C]=4;
        for (unsigned i=0;i<24;++i) native->memory[0x600+i]=sound->memory[0x600+i];
        for (unsigned i=0x6000;i<=0x6100;++i) native->memory[i]=sound->memory[i];
        native->memory[0x7C0]=sound->memory[0x7C0]; native->memory[0x7C1]=sound->memory[0x7C1];
        native->bank_five[0x2444+2*voice]=static_cast<std::uint8_t>(address);
        native->bank_five[0x2445+2*voice]=static_cast<std::uint8_t>(address>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(entry==0x8010 ? scene.try_advance_bank_three_interrupt(*native,calls) :
            scene.try_advance_interrupt(*native,calls,incoming_x).has_value());
        std::uint8_t expected_x=0;
        try {
            run_rom(*reference,entry,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,false,false,true,200000,true);
        } catch (const std::exception& error) {
            throw std::runtime_error("bound stream interrupt command/voice/entry "+std::to_string(command)+"/"+
                std::to_string(voice)+"/"+std::to_string(entry)+": "+error.what());
        }
        compare(*native,*reference,"bound stream full interrupt");
        expect(calls.count==0 && expected_x==incoming_x && native->hardware_reads==reference->hardware_reads); ++frames;
    }
    std::cout << prefixes << " bound stream prefixes; " << rejected << " atomic rejections (" << cycles <<
        " original cycles); " << ticks << " complete ticks; " << frames << " complete interrupts; " <<
        context_rejections << " selector/target context rejections\n";
}

void check_audio_bound_countdown(const MemoryBus& seed) {
    unsigned prefixes=0, boundaries=0, unsafe=0, ticks=0, frames=0, selector_frames=0;
    const auto field = [](MemoryBus& bus, std::uint16_t base, unsigned offset, std::uint8_t value) {
        const auto address=static_cast<std::uint16_t>(base+offset);
        if (address<0x2000) bus.memory[address&0x7FF]=value;
    };
    const auto fixture = [&](std::uint16_t base, std::uint8_t selector, std::uint8_t duration, std::uint8_t envelope_count) {
        auto bus=audio_voice_fixture(seed,0);
        for (unsigned i=0x6000;i<0x6300;++i) bus->memory[i]=(i&1) ? 5 : 0x13;
        field(*bus,base,0,1); field(*bus,base,1,duration);
        field(*bus,base,5,0); field(*bus,base,6,0x60); field(*bus,base,7,0xFC);
        field(*bus,base,13,5); field(*bus,base,14,envelope_count); field(*bus,base,15,0xC0);
        bus->memory[0xF0]=static_cast<std::uint8_t>(base); bus->memory[0xF1]=static_cast<std::uint8_t>(base>>8);
        bus->memory[0xF4]=selector;
        return bus;
    };
    const auto prefix = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        const auto before=native.memory;
        AudioSequenceManager manager; manager.import_legacy_state(native);
        const auto state=manager.snapshot();
        const auto result=manager.try_advance_bound_voice_countdown(native);
        std::uint16_t ended=0; unsigned accesses=0;
        run_rom(*reference,0xA0C9,nullptr,nullptr,0xA7,nullptr,0xA0E1,nullptr,true,false,false,
            200000,false,nullptr,nullptr,nullptr,false,nullptr,nullptr,&ended,&accesses);
        if (accesses!=0) {
            expect(result==BoundVoiceTickResult::Unsupported); ++unsafe;
        } else if (ended==0xA0E1) {
            expect(result==BoundVoiceTickResult::StreamBoundary); ++boundaries;
        } else {
            expect(ended==0xA0E0 && result==BoundVoiceTickResult::CountdownAdvanced);
            compare(native,*reference,"bound voice countdown prefix "+std::to_string(prefixes));
            auto exported=std::make_unique<MemoryBus>(native);
            for (const auto& write : reference->writes)
                if (write.first<0x2000) exported->memory[write.first&0x7FF]=0xA5;
            AudioSequenceManager restored; restored.restore(manager.snapshot()); restored.export_legacy_state(*exported);
            expect(exported->memory==native.memory);
            ++prefixes;
            return;
        }
        expect(native.memory==before && native.writes.empty() && native.hardware_reads==0 && manager.state()==state);
    };
    for (unsigned base=0;base<0x2000;++base)
    for (const std::uint8_t duration : {0,1,2,0xFF})
    for (const std::uint8_t envelope_count : {0,2}) {
        auto native=fixture(static_cast<std::uint16_t>(base),static_cast<std::uint8_t>((base>>5)&7),duration,envelope_count);
        prefix(*native);
    }
    for (unsigned control=0;control<256;++control)
    for (unsigned attenuation=0;attenuation<256;++attenuation) {
        auto native=fixture(0x600,0,2,0);
        native->memory[0x6000+0xFC]=static_cast<std::uint8_t>(control);
        native->memory[0x60D]=static_cast<std::uint8_t>(attenuation);
        prefix(*native);
    }
    for (unsigned selector=0;selector<256;++selector)
    for (const std::uint8_t control : {0,0x10,0x1F,0x40,0x80,0xDF,0xFF})
    for (const std::uint8_t attenuation : {0,15,0xFF}) {
        auto native=fixture(0x600,static_cast<std::uint8_t>(selector),2,0);
        native->memory[0x60FC]=control; native->memory[0x60D]=attenuation;
        prefix(*native);
    }
    for (const std::uint16_t source : {0,2,4,0x0A,0xF0,0x6CF,0x700,0x7FF,0x800,0x1FFF,0x2000,0x6000,0x7FFF,0xFFFF})
    for (unsigned offset=0;offset<256;++offset) {
        auto native=fixture(0x600,0,2,0);
        native->memory[0x605]=static_cast<std::uint8_t>(source); native->memory[0x606]=static_cast<std::uint8_t>(source>>8);
        native->memory[0x607]=static_cast<std::uint8_t>(offset);
        prefix(*native);
    }
    for (unsigned selector=0;selector<4;++selector)
    for (const std::uint16_t source : {0,1,0x0A,0xF0,0x200,0x700,0x7FF,0x800,0x900,0x1FFF,0x2000,0x4016,0x6000,0xFFFF})
    for (const std::uint8_t active : {0,1,0x81,0xFF}) {
        auto native=fixture(0x600,static_cast<std::uint8_t>(selector),2,0);
        const unsigned table=0x2444+2*(selector+4);
        native->bank_five[table]=static_cast<std::uint8_t>(source);
        native->bank_five[table+1]=static_cast<std::uint8_t>(source>>8);
        if (source<0x2000) native->memory[source&0x7FF]=active;
        if (source>=0x6000) native->memory[source]=active;
        prefix(*native);
    }
    for (unsigned delay=0;delay<256;++delay) {
        auto native=fixture(0x6C1,0,2,0);
        native->memory[0x60FD]=static_cast<std::uint8_t>(delay);
        prefix(*native); // Envelope delay aliases $06CF, selecting the shadow destination.
    }
    for (const std::uint8_t duration : {1,2}) {
        auto native=fixture(0x6CF,0,duration,0);
        native->memory[0x6DE]=0;
        native->memory[0x60FC]=duration==1 ? 2 : 1;
        prefix(*native); // Shadow output reverses the entry duration's branch.
    }
    // Driver integration keeps a stable logical selector but follows the
    // actual record pointer and publishes the live active bit afterward.
    for (unsigned voice=0;voice<8;++voice)
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (const unsigned physical : {0x200u,0x240u,0x600u,0x6A0u,0x7D0u})
    for (const std::uint8_t duration : {0,2,0xFF})
    for (const std::uint8_t envelope_count : {0,2}) {
        const auto address=static_cast<std::uint16_t>(physical+mirror);
        auto native=fixture(address,static_cast<std::uint8_t>(voice),duration,envelope_count);
        native->memory[0x700]=0; native->memory[0x6E0]=0;
        native->bank_five[0x2444+2*voice]=static_cast<std::uint8_t>(address);
        native->bank_five[0x2445+2*voice]=static_cast<std::uint8_t>(address>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager manager; manager.import_legacy_state(*native); NoAudioCalls calls;
        expect(manager.advance_tick(*native,calls)==AudioTickResult::Complete);
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0,nullptr,true,false,false,200000,true);
        compare(*native,*reference,"bound voice complete driver tick"); expect(calls.count==0); ++ticks;
    }
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (const unsigned physical : {0x200u,0x240u,0x600u,0x6A0u,0x7D0u})
    for (const std::uint8_t duration : {0,2,0xFF})
    for (const std::uint16_t entry : {0x8010,0xC081})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto native=encounter_fixture(seed,0,4); native->mirror_cpu_ram=true;
        native->memory[0x411]=1; native->memory[0x412]=1; native->memory[0x41C]=4;
        const auto address=static_cast<std::uint16_t>(physical+mirror);
        field(*native,address,0,1); field(*native,address,1,duration); field(*native,address,14,2);
        native->bank_five[0x2444]=static_cast<std::uint8_t>(address);
        native->bank_five[0x2445]=static_cast<std::uint8_t>(address>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        if (entry==0x8010) expect(scene.try_advance_bank_three_interrupt(*native,calls));
        else expect(scene.try_advance_interrupt(*native,calls,incoming_x).has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,entry,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,false,false,true,200000,true);
        compare(*native,*reference,"bound voice complete interrupt");
        expect(calls.count==0 && expected_x==incoming_x && native->hardware_reads==reference->hardware_reads); ++frames;
    }
    // Envelope delay aliases $F4. The live driver follows the resulting
    // selector five into slots six/seven instead of rejecting the frame.
    for (const bool nmi : {false,true}) {
        auto native=encounter_fixture(seed,0,4); native->mirror_cpu_ram=true;
        native->memory[0x411]=1; native->memory[0x412]=1; native->memory[0x41C]=4;
        native->memory[0xE6]=1; native->memory[0xE7]=2;
        native->memory[0xEB]=0; native->memory[0xEC]=0x60; native->memory[0xED]=0;
        native->memory[0x6000]=0x13; native->memory[0x6001]=5;
        native->bank_five[0x2444]=0xE6; native->bank_five[0x2445]=0;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(nmi ? scene.try_advance_interrupt(*native,calls,0xA7).has_value() :
            scene.try_advance_bank_three_interrupt(*native,calls));
        run_rom(*reference,nmi ? 0xC081 : 0x8010,nullptr,nullptr,0xA7,nullptr,0,nullptr,
            false,false,true,200000,true);
        compare(*native,*reference,"envelope delay changes live audio selector");
        expect(native->hardware_reads==reference->hardware_reads && calls.count==0); ++selector_frames;
    }
    std::cout << prefixes << " bound countdown prefixes, " << boundaries << " untouched stream boundaries, " <<
        unsafe << " atomic unsafe contexts; " << ticks << " driver ticks; " << frames << " complete interrupts matched ROM; " <<
        selector_frames << " selector-change frames matched ROM\n";
}

void check_audio_command_descriptors(const MemoryBus& seed) {
    unsigned prefixes=0, long_descriptors=0, relocated=0, queues=0, rejected=0, cycles=0, binding_rejections=0;
    const auto fixture = [&](std::uint8_t voice, std::uint16_t destination=0) {
        auto bus=audio_voice_fixture(seed,voice);
        bus->memory[0]=0; bus->memory[0x6E0]=1; bus->memory[0x6E1]=1;
        bus->bank_five[0x25A6]=0; bus->bank_five[0x25A7]=0x60;
        if (destination) {
            bus->bank_five[0x2444+2*voice]=static_cast<std::uint8_t>(destination);
            bus->bank_five[0x2445+2*voice]=static_cast<std::uint8_t>(destination>>8);
        }
        return bus;
    };
    const auto snapshot = [&](const AudioSequenceManager& manager, const MemoryBus& native,
                              const MemoryBus& reference) {
        auto exported=std::make_unique<MemoryBus>(native);
        for (const auto& write : reference.writes)
            if (write.first<0x2000) exported->memory[write.first&0x7FF]=0xA5;
        AudioSequenceManager restored; restored.restore(manager.snapshot()); restored.export_legacy_state(*exported);
        expect(exported->memory==native.memory);
    };
    const auto prefix = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        AudioSequenceManager manager; manager.import_legacy_state(native);
        expect(manager.try_dispatch_command(native));
        run_rom(*reference,0xA044,nullptr,nullptr,0,nullptr,0,nullptr,true);
        compare(native,*reference,"typed audio command descriptor "+std::to_string(prefixes));
        snapshot(manager,native,*reference); ++prefixes;
    };
    // Original descriptors, including high-bit command aliases, before
    // the synthetic lists used to isolate byte-cursor behavior below.
    for (unsigned command=0;command<=0x45;++command)
    for (const unsigned alias : {0u,0x80u}) {
        if (command==0 && alias!=0) continue; // $80 is not the stop command.
        auto native=audio_voice_fixture(seed,0);
        native->memory[0]=0; native->memory[0x6E0]=1;
        native->memory[0x6E1]=static_cast<std::uint8_t>(command+alias);
        prefix(*native);
    }
    for (unsigned voice=0;voice<8;++voice)
    for (unsigned records=0;records<256;++records)
    for (const std::uint8_t command : {1,0x81}) {
        auto native=fixture(static_cast<std::uint8_t>(voice)); native->memory[0x6E1]=command;
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=static_cast<std::uint8_t>(voice);
        native->memory[0x6000+static_cast<std::uint8_t>(3*records)]=0xFF;
        prefix(*native); if (records>85) ++long_descriptors;
    }
    for (unsigned voice=0;voice<8;++voice) {
        auto native=fixture(static_cast<std::uint8_t>(voice));
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=static_cast<std::uint8_t>(voice);
        prefix(*native); ++long_descriptors; // Cursor wrap, without an $FF terminator.
    }
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (unsigned physical=0x200;physical<=0x7E8;++physical)
    for (const std::uint8_t voice : {0,7}) {
        auto native=fixture(voice,static_cast<std::uint16_t>(physical+mirror));
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=voice;
        native->memory[0x6006]=0xFF;
        prefix(*native); ++relocated;
    }
    for (const unsigned slot : {0u,3u,0x1Fu,0xFFu})
    for (const unsigned records : {0u,85u,86u,171u,255u}) {
        auto native=fixture(0); native->memory[0]=static_cast<std::uint8_t>(slot);
        native->memory[0x6E1+slot]=1;
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0;
        native->memory[0x6000+static_cast<std::uint8_t>(3*records)]=0xFF;
        prefix(*native);
    }
    for (unsigned count=0;count<256;++count)
    for (const std::uint8_t cursor : {0,0x7F,0xFF}) {
        auto native=fixture(0);
        for (unsigned i=0x6E1;i<=0x7FF;++i) native->memory[i]=0;
        native->memory[0]=cursor; native->memory[0x6E0]=static_cast<std::uint8_t>(count);
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager manager; manager.import_legacy_state(*native);
        expect(manager.drain_commands(*native));
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0xA013,nullptr,true);
        compare(*native,*reference,"typed audio command queue"); snapshot(manager,*native,*reference); ++queues;
    }
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u}) {
        auto native=fixture(0);
        native->bank_five[0x2444]=0; native->bank_five[0x2445]=static_cast<std::uint8_t>(mirror>>8);
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0;
        native->memory[0x6003]=0xFF; // Live cursor becomes two on every record.
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager manager; manager.import_legacy_state(*native);
        const auto before=native->memory; const auto state=manager.snapshot();
        expect(!manager.try_dispatch_command(*native) && native->memory==before && native->writes.empty() && manager.state()==state);
        bool cycle=false;
        run_rom(*reference,0xA044,nullptr,nullptr,0,nullptr,0,nullptr,true,false,false,200000,false,&cycle);
        expect(cycle); ++cycles; ++rejected;
    }
    for (unsigned invalid=0;invalid<4;++invalid) {
        auto native=fixture(0);
        native->memory[0x6000]=0; native->memory[0x6003]=0xFF;
        if (invalid==0) native->bank_five[0x25A7]=0x20;
        if (invalid==1) native->memory[0x6000]=8;
        if (invalid==2) { native->bank_five[0x2444]=0; native->bank_five[0x2445]=1; }
        if (invalid==3) { native->bank_five[0x2444]=0; native->bank_five[0x2445]=0x20; }
        AudioSequenceManager manager; manager.import_legacy_state(*native);
        const auto before=native->memory; const auto state=manager.snapshot();
        expect(!manager.try_dispatch_command(*native) && native->memory==before && native->writes.empty() && manager.state()==state && native->hardware_reads==0);
        ++rejected;
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {1,0,1}; }
    };
    for (const unsigned mirror : {0u,0x800u,0x1000u,0x1800u})
    for (const bool nmi : {false,true}) {
        auto native=encounter_fixture(seed,0,4); native->mirror_cpu_ram=true;
        native->memory[0x411]=1; native->memory[0x412]=1; native->memory[0x41C]=4;
        native->memory[0x200]=1;
        native->memory[0x201]=1;
        native->memory[0x202]=5;
        native->memory[0x204]=0x20; // Actual stream read would sample I/O.
        native->memory[0x205]=0x6C; native->memory[0x206]=0xA7;
        native->memory[0x20E]=2;
        native->bank_five[0x2444]=0;
        native->bank_five[0x2445]=static_cast<std::uint8_t>((mirror+0x200)>>8);
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        expect(nmi ? !scene.try_advance_interrupt(*native,calls,0xA7,&buttons) :
            !scene.try_advance_bank_three_interrupt(*native,calls,&buttons));
        expect(native->memory==before && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && buttons.samples==0);
        ++binding_rejections;
    }
    for (const std::uint16_t pointer : {0x100,0x900,0x2000,0x2002,0x4016,0x5000})
    for (const bool nmi : {false,true}) {
        auto native=encounter_fixture(seed,0,4); native->mirror_cpu_ram=true;
        native->memory[0x411]=1; native->memory[0x412]=1; native->memory[0x41C]=4;
        native->bank_five[0x2444]=static_cast<std::uint8_t>(pointer);
        native->bank_five[0x2445]=static_cast<std::uint8_t>(pointer>>8);
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        expect(nmi ? !scene.try_advance_interrupt(*native,calls,0xA7,&buttons) :
            !scene.try_advance_bank_three_interrupt(*native,calls,&buttons));
        expect(native->memory==before && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && buttons.samples==0);
        ++binding_rejections;
    }
    std::cout << prefixes << " audio descriptor prefixes (" << long_descriptors << " beyond the old cap, " <<
        relocated << " relocated records); " << queues << " queue drains; " << rejected <<
        " atomic rejections; " << cycles << " independent ROM cycles; " << binding_rejections << " atomic active-binding frame rejections\n";
}

void check_audio_live_driver(const MemoryBus& seed) {
    unsigned ticks=0, mapped=0, frames=0, rejected=0, cycles=0, skipped_unsafe=0, rejected_frames=0;
    const auto fixture = [&](std::uint8_t voice, std::uint16_t stack, unsigned offset) {
        auto bus=audio_voice_fixture(seed,voice);
        // Extended selector words are live adjacent data, with the same
        // byte-indexed aliases as the original first eight pointer words.
        for (unsigned slot=0;slot<128;++slot) {
            if (slot>=16 && slot<=26) continue; // Executed $A464-$A478 inline dispatcher.
            const unsigned address=slot<8 ? 0x700+24*slot : 0x600;
            bus->bank_five[0x2444+2*slot]=static_cast<std::uint8_t>(address);
            bus->bank_five[0x2445+2*slot]=static_cast<std::uint8_t>(address>>8);
        }
        const unsigned base=0x700+24*voice, stream=0x6000+offset;
        bus->memory[base+3]=static_cast<std::uint8_t>(stream);
        bus->memory[base+4]=static_cast<std::uint8_t>(stream>>8);
        bus->memory[base+11]=static_cast<std::uint8_t>(stack);
        bus->memory[base+12]=static_cast<std::uint8_t>(stack>>8);
        bus->memory[stream]=0xF3; bus->memory[stream+1]=0; bus->memory[stream+2]=0x68;
        bus->memory[0x6800]=0xF7; // Stop after pushing return bytes into live scan state.
        // Routes starting in adjacent data slots 9..15 terminate before
        // reading dispatcher instructions as pointers. Slot 15 calls a
        // second stream that writes selector seven, then stops its record.
        for (unsigned i=0;i<24;++i) bus->memory[0x640+i]=bus->memory[0x700+24*voice+i];
        bus->memory[0x643]=4; bus->memory[0x644]=0x61;
        bus->memory[0x64B]=0xF4; bus->memory[0x64C]=0;
        bus->bank_five[0x2462]=0x40; bus->bank_five[0x2463]=6;
        bus->memory[0x6104]=0xF3; bus->memory[0x6105]=0x10; bus->memory[0x6106]=0x68;
        bus->memory[0x6810]=0xF7;
        return bus;
    };
    const auto check_tick = [&](MemoryBus& native, const std::string& label) {
        auto reference=std::make_unique<MemoryBus>(native);
        unsigned unsafe=0; bool cycle=false;
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,
            2000000,true,&cycle,nullptr,nullptr,false,nullptr,nullptr,nullptr,&unsafe);
        AudioSequenceManager audio; audio.import_legacy_state(native);
        const auto before=native.memory; const auto snapshot=audio.snapshot();
        if (unsafe!=0 || cycle) {
            expect(!audio.try_advance_tick(native) && native.memory==before && native.writes.empty() &&
                audio.snapshot()==snapshot && native.hardware_reads==0 && native.controller_reads==0);
            ++rejected; if (cycle) ++cycles;
            return;
        }
        if (!audio.try_advance_tick(native)) throw std::runtime_error(label+" rejected");
        compare(native,*reference,label);
        expect(native.memory[0xF4]==8 && native.mapped==reference->mapped &&
            native.hardware_reads==0 && native.controller_reads==0);
        auto exported=std::make_unique<MemoryBus>(native);
        for (const auto& write : reference->writes)
            if (write.first<0x2000) exported->memory[write.first&0x7FF]=0xA5;
        AudioSequenceManager restored; restored.restore(audio.snapshot()); restored.export_legacy_state(*exported);
        expect(exported->memory==native.memory); ++ticks;
    };
    // All return-low values, including skips, backwards selectors and
    // $FF -> $00 wrapping; adjacent pushes also replace the live mask.
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const std::uint16_t stack : {0xF3,0xF4,0xF5})
    for (unsigned offset=0;offset<256;++offset) {
        auto bus=fixture(voice,stack,offset);
        check_tick(*bus,"live audio selector/mask "+std::to_string(voice)+"/"+
            std::to_string(stack)+"/"+std::to_string(offset));
    }
    for (unsigned mask=0;mask<256;++mask) {
        auto bus=audio_voice_fixture(seed,0);
        for (unsigned voice=0;voice<8;++voice) {
            const auto base=0x700+24*voice;
            bus->memory[base]=static_cast<std::uint8_t>((mask>>voice)&1);
            bus->memory[base+1]=2; bus->memory[base+14]=2;
        }
        check_tick(*bus,"audio eight-voice mask "+std::to_string(mask));
        expect(bus->memory[0xF5]==mask);
    }
    // A voice can advance the selector directly to eight. Unvisited unsafe
    // record words are not data dependencies of this original tick.
    for (const std::uint16_t unsafe : {0x100,0x1FF,0x2000,0x4016,0xFFFF}) {
        auto bus=fixture(0,0xF4,4); // Return low seven, increment to eight.
        for (unsigned voice=1;voice<8;++voice) {
            bus->bank_five[0x2444+2*voice]=static_cast<std::uint8_t>(unsafe);
            bus->bank_five[0x2445+2*voice]=static_cast<std::uint8_t>(unsafe>>8);
        }
        check_tick(*bus,"audio skips unsafe unvisited records"); ++skipped_unsafe;
    }
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const std::uint16_t stack : {0xF3,0xF4,0xF5})
    for (const std::uint8_t bank : {0,1,2,3,4,6}) {
        auto bus=fixture(voice,stack,0xFC);
        bus->mapped=bank; bus->memory[0xFB]=bank;
        auto reference=std::make_unique<MemoryBus>(*bus);
        AudioSequenceManager audio; audio.import_legacy_state(*bus); NoAudioCalls calls;
        expect(audio.advance_mapped_tick(*bus,bank,calls)==AudioTickResult::Complete);
        run_rom(*reference,0xC0E6,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,2000000,true);
        compare(*bus,*reference,"mapped live audio scan"); expect(calls.count==0); ++mapped;
    }
    // Full opening and fixed NMI compositions execute the same live scan.
    for (const std::uint16_t stack : {0xF3,0xF4,0xF5})
    for (const unsigned offset : {0u,4u,0xFCu,0xFFu})
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto bus=scene_program_fixture(seed,3);
        const auto sound=fixture(0,stack,offset);
        bus->bank_five=sound->bank_five;
        for (unsigned address=0x640;address<0x658;++address) bus->memory[address]=sound->memory[address];
        for (unsigned address=0x6CF;address<0x800;++address) bus->memory[address]=sound->memory[address];
        for (unsigned address=0x6000;address<0x7000;++address) bus->memory[address]=sound->memory[address];
        bus->memory[0x600]=0; bus->memory[0x500]=0x5E; bus->memory[0xFB]=5;
        bus->use_controller_samples=true;
        auto reference=std::make_unique<MemoryBus>(*bus);
        SceneController scene; NoGameplayCalls gameplay;
        struct Calls final : OpeningCall { unsigned count=0; void call(BootBus&,std::uint16_t) override { ++count; } } calls;
        if (entry==0x8010) {
            if (!scene.try_advance_bank_five_interrupt(*bus,calls,0xA7))
                throw std::runtime_error("live audio opening rejected stack/offset "+std::to_string(stack)+"/"+std::to_string(offset));
        }
        else expect(scene.try_advance_interrupt(*bus,gameplay,0xA7).has_value());
        run_rom(*reference,entry,nullptr,nullptr,0xA7,nullptr,0,nullptr,true,false,false,2000000,true);
        compare(*bus,*reference,"opening interrupt live audio scan");
        expect(calls.count==0 && gameplay.count==0); ++frames;
    }
    const auto reject = [&](MemoryBus& bus, const std::string& label) {
        const auto before=bus.memory;
        AudioSequenceManager audio; audio.import_legacy_state(bus); const auto snapshot=audio.snapshot();
        if (audio.try_advance_tick(bus)) throw std::runtime_error(label+" unexpectedly admitted");
        expect(bus.memory==before && bus.writes.empty() && audio.snapshot()==snapshot &&
            bus.hardware_reads==0 && bus.controller_reads==0); ++rejected;
        struct Fallback final : AudioCall {
            unsigned count=0; std::uint16_t last=0;
            void call(BootBus&,std::uint16_t address) override { ++count; last=address; }
        } calls;
        expect(audio.advance_tick(bus,calls)==AudioTickResult::Unsupported);
        expect(calls.count==0 && calls.last==0 && bus.memory==before && bus.writes.empty() &&
            audio.snapshot()==snapshot && bus.hardware_reads==0 && bus.controller_reads==0);
    };
    for (const std::uint16_t unsafe : {0x100,0x1FF,0x2000,0x4016}) {
        auto bus=audio_voice_fixture(seed,0);
        bus->memory[0x6E0]=1; bus->memory[0x6E1]=1;
        bus->bank_five[0x2452]=static_cast<std::uint8_t>(unsafe);
        bus->bank_five[0x2453]=static_cast<std::uint8_t>(unsafe>>8);
        reject(*bus,"audio post-command unsafe scan");
    }
    {
        auto bus=audio_voice_fixture(seed,0);
        bus->memory[0x6000]=0xF0; bus->memory[0x6001]=0; bus->memory[0x6002]=0x60;
        bool cycle=false; auto reference=std::make_unique<MemoryBus>(*bus);
        run_rom(*reference,0xA0C9,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,2000000,true,&cycle);
        expect(cycle); reject(*bus,"audio stream cycle within whole tick"); ++cycles;
    }
    {
        auto bus=audio_voice_fixture(seed,0); bus->memory[0x700]=0;
        bus->bank_five[0x2452]=0xE6; bus->bank_five[0x2453]=0;
        bus->memory[0xE6]=1; bus->memory[0xE7]=0; bus->memory[0xE8]=0;
        bus->memory[0xE9]=0; bus->memory[0xEA]=0x60;
        bus->memory[0xEB]=0x6C; bus->memory[0xEC]=0xA7;
        bus->memory[0x6000]=0x25; bus->memory[0x6001]=0xF0;
        bus->memory[0x6002]=0; bus->memory[0x6003]=0x60;
        bool cycle=false; auto reference=std::make_unique<MemoryBus>(*bus);
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,2000000,true,&cycle);
        expect(cycle); reject(*bus,"audio selector scan cycle"); ++cycles;
        auto frame=scene_program_fixture(seed,3);
        frame->bank_five=bus->bank_five;
        for (unsigned address=0xE6;address<0xFE;++address) frame->memory[address]=bus->memory[address];
        for (unsigned address=0x6CF;address<0x800;++address) frame->memory[address]=bus->memory[address];
        for (unsigned address=0x6000;address<0x7000;++address) frame->memory[address]=bus->memory[address];
        frame->memory[0x600]=0; frame->memory[0x500]=0x5E; frame->memory[0xFB]=5;
        const auto before=frame->memory;
        SceneController scene;
        struct Calls final : OpeningCall { unsigned count=0; void call(BootBus&,std::uint16_t) override { ++count; } } calls;
        expect(!scene.try_advance_bank_five_interrupt(*frame,calls,0xA7));
        expect(frame->memory==before && frame->writes.empty() && frame->hardware_reads==0 &&
            frame->controller_reads==0 && calls.count==0); ++rejected_frames;
    }
    std::cout << ticks << " live audio ticks; " << mapped << " mapped ticks; " << frames <<
        " full interrupts; " << skipped_unsafe << " skipped unsafe records; " << rejected <<
        " atomic rejects (" << cycles << " ROM cycles); " << rejected_frames << " atomic cyclic frames\n";
}

void check_audio_stack_prefixes(const MemoryBus& seed) {
    unsigned matched = 0, rejected = 0;
    const auto check = [&](std::uint16_t stack, std::uint8_t voice,
        std::uint8_t offset, SubstreamStackOperation operation) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = 5;
        native->mirror_cpu_ram = true;
        for (unsigned address = 0; address < 0x800; ++address)
            native->memory[address] = static_cast<std::uint8_t>(address*37+11);
        for (unsigned address = 0x600; address < 0x700; ++address)
            native->memory[address] = (address & 1) == 0 ? 0x20 : 0x60;
        const unsigned base = 0x700+24*voice;
        native->memory[base+11] = static_cast<std::uint8_t>(stack);
        native->memory[base+12] = static_cast<std::uint8_t>(stack >> 8);
        native->memory[0xF0] = static_cast<std::uint8_t>(base); native->memory[0xF1] = 7;
        native->memory[0xF4] = voice; native->memory[0xFB] = 5;
        native->memory[1] = offset; native->memory[2] = 0; native->memory[3] = 6;
        auto reference = std::make_unique<MemoryBus>(*native);
        const auto before = native->memory;
        unsigned unsafe = 0;
        std::vector<std::uint16_t> stack_writes;
        run_rom(*reference,operation == SubstreamStackOperation::Call ? 0xA2A8 : 0xA2F4,
            nullptr,nullptr,0xA7,nullptr,0,nullptr,false,false,false,200000,false,
            nullptr,nullptr,nullptr,false,&unsafe,&stack_writes);
        const bool changed_context = reference->memory[0xF0] != before[0xF0] ||
            reference->memory[0xF1] != before[0xF1] || reference->memory[0xF4] != before[0xF4];
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        const auto prior = audio.snapshot();
        const bool accepted = audio.advance_substream_stack(*native,voice,operation);
        const auto label = "audio stack operation/voice/pointer/offset " +
            std::to_string(static_cast<unsigned>(operation)) + "/" + std::to_string(voice) + "/" +
            std::to_string(stack) + "/" + std::to_string(offset);
        if (unsafe || changed_context) {
            if (accepted) throw std::runtime_error(label + " unsafe/context-changing stack accepted");
            expect(native->memory == before && native->writes.empty() && audio.state() == prior);
            ++rejected; return;
        }
        if (!accepted) throw std::runtime_error(label + " finite stack prefix rejected");
        compare(*native,*reference,label);
        AudioSequenceManager resumed; resumed.restore(audio.snapshot());
        auto exported = std::make_unique<MemoryBus>();
        for (unsigned address = 0; address < 0x800; ++address) exported->memory[address] = 0xA5;
        resumed.export_legacy_state(*exported);
        for (const auto address : stack_writes)
            expect(exported->memory[address & 0x7FF] == native->memory[address & 0x7FF]);
        for (unsigned address = 0x6CF; address < 0x800; ++address)
            expect(exported->memory[address] == native->memory[address]);
        for (unsigned address = 0xF0; address <= 0xF7; ++address)
            expect(exported->memory[address] == native->memory[address]);
        for (unsigned address = 0x4C; address <= 0x4F; ++address)
            expect(exported->memory[address] == native->memory[address]);
        resumed.state().stack_spill.for_each_byte([&](std::uint16_t address, std::uint8_t value) {
            expect(value == native->memory[address] && exported->memory[address] == value);
        });
        ++matched;
    };
    for (unsigned stack = 0; stack < 0x2000; ++stack)
    for (const std::uint8_t voice : {0,7})
    for (const std::uint8_t offset : {0,254,255})
        check(static_cast<std::uint16_t>(stack),voice,offset,SubstreamStackOperation::Call);
    for (unsigned stack = 0; stack < 0x10000; ++stack)
    for (const std::uint8_t voice : {0,7})
        check(static_cast<std::uint16_t>(stack),voice,0,SubstreamStackOperation::Return);
    // All selector values, including voice six where storing return high
    // $06 into $F4 preserves the active binding and must remain admissible.
    for (std::uint8_t voice = 0; voice < 8; ++voice)
    for (const std::uint16_t stack : {0xEF,0xF0,0xF1,0xF2,0xF3,0xF4})
    for (const std::uint8_t offset : {0,254,255})
        check(stack,voice,offset,SubstreamStackOperation::Call);
    unsigned boundaries = 0, drivers = 0, unsafe_steps = 0;
    for (std::uint8_t voice = 0; voice < 8; ++voice)
    for (const std::uint16_t stack : {2,4,7,0x20,0xFF,0x200,0x2FF,0x300,0x405,0x600,
                                    0x6A0,0x7BF,0x7C0,0x7FE,0x7FF,0x800,0x8FF,0xA00,0xFFF,0x17FF,0x1FFF})
    for (const bool driver : {false,true}) {
        auto native = audio_voice_fixture(seed,voice);
        const unsigned base = 0x700+24*voice;
        native->memory[base+11] = static_cast<std::uint8_t>(stack);
        native->memory[base+12] = static_cast<std::uint8_t>(stack >> 8);
        native->memory[0x6000] = 0xF3; native->memory[0x6001] = 0x10; native->memory[0x6002] = 0x60;
        native->memory[0x6003] = 0x25; native->memory[0x6010] = 0xF4;
        auto reference = std::make_unique<MemoryBus>(*native);
        unsigned unsafe = 0;
        run_rom(*reference,driver ? 0xA000 : 0xA0C9,nullptr,nullptr,0xA7,nullptr,0,nullptr,
            false,false,false,2000000,true,nullptr,nullptr,nullptr,false,&unsafe);
        AudioSequenceManager audio; audio.import_legacy_state(*native); const auto before = audio.snapshot();
        const auto memory_before = native->memory;
        NoAudioCalls calls;
        bool accepted = true;
        if (driver) {
            // The complete driver now reports the same unsafe access as an
            // atomic result; no callback/prologue exception is required.
            accepted=audio.advance_tick(*native,calls)==AudioTickResult::Complete;
        } else accepted = audio.advance_voice_stream_boundary(*native,voice);
        if (unsafe) {
            expect(!accepted && native->memory == memory_before && native->writes.empty() && audio.state() == before);
            ++unsafe_steps; continue;
        }
        if (!accepted) throw std::runtime_error("audio spill continuation rejected voice/stack " +
            std::to_string(voice) + "/" + std::to_string(stack));
        compare(*native,*reference,"complete audio spill/call/return");
        AudioSequenceManager restored; restored.restore(audio.snapshot());
        auto exported = std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        restored.state().stack_spill.for_each_byte([&](std::uint16_t address, std::uint8_t value) {
            expect(value == native->memory[address] && exported->memory[address] == value);
        });
        if (driver) ++drivers; else ++boundaries;
    }
    unsigned mapped_ticks = 0;
    for (std::uint8_t voice = 0; voice < 8; ++voice)
    for (const std::uint16_t stack : {4,0xFB,0x7FF})
    for (const std::uint8_t bank : {0,2,4}) {
        auto native = audio_voice_fixture(seed,voice);
        native->mapped = bank; native->memory[0xFB] = bank;
        const unsigned base = 0x700+24*voice;
        native->memory[base+11] = static_cast<std::uint8_t>(stack);
        native->memory[base+12] = static_cast<std::uint8_t>(stack >> 8);
        native->memory[0x6000] = 0xF3; native->memory[0x6001] = 0x10; native->memory[0x6002] = 0x60;
        native->memory[0x6003] = 0x25; native->memory[0x6010] = 0xF4;
        auto reference = std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native); NoAudioCalls calls;
        expect(audio.advance_mapped_tick(*native,bank,calls)==AudioTickResult::Complete);
        run_rom(*reference,0xC0E6,nullptr,nullptr,0xA7,nullptr,0,nullptr,
            false,false,false,2000000,true);
        compare(*native,*reference,"mapped spill stack tick"); expect(calls.count == 0);
        auto exported = std::make_unique<MemoryBus>(); AudioSequenceManager restored;
        restored.restore(audio.snapshot()); restored.export_legacy_state(*exported);
        restored.state().stack_spill.for_each_byte([&](std::uint16_t address, std::uint8_t value) {
            expect(value == native->memory[address] && exported->memory[address] == value);
        });
        ++mapped_ticks;
    }
    std::printf("Substream stack prefixes matched ROM: %u; atomic context/source rejections: %u; "
        "complete voice steps: %u; driver ticks: %u; unsafe voice steps: %u; mapped ticks: %u\n",
        matched,rejected,boundaries,drivers,unsafe_steps,mapped_ticks);
}

void check_long_audio_streams(const MemoryBus& seed) {
    const auto prepare = [&](std::uint8_t voice, std::uint8_t repeats) {
        return long_audio_fixture(seed,voice,repeats);
    };
    unsigned compared=0, driver_frames=0;
    for (const std::uint8_t voice : {0,3,4,7})
    for (const std::uint8_t repeats : {130,131,255,0}) {
        auto native=prepare(voice,repeats);
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        if (!audio.advance_voice_stream_boundary(*native,voice))
            throw std::runtime_error("long finite audio stream rejected");
        run_rom(*reference,0xA0C9,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,20000000);
        compare(*native,*reference,"long audio "+std::to_string(voice)+"/"+std::to_string(repeats));
        const unsigned base=0x700+24*voice;
        unsigned count_stores=0;
        for (const auto& write : native->writes) if (write.first==base+19) ++count_stores;
        expect(count_stores==(repeats==0 ? 256 : repeats));
        expect(audio.state().voices[voice].stream_pointer==0x61FC &&
            audio.state().voices[voice].repeat_count==1 && audio.state().voices[voice].attenuation==1);
        AudioSequenceManager restored; restored.restore(audio.snapshot());
        expect(restored.state()==audio.state());
        ++compared;
    }
    for (const std::uint8_t voice : {0,3,4,7}) {
        auto native=prepare(voice,0); auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native); NoAudioCalls calls;
        expect(audio.advance_tick(*native,calls)==AudioTickResult::Complete);
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,20000000);
        compare(*native,*reference,"long complete audio tick "+std::to_string(voice));
        expect(calls.count==0);
        ++driver_frames;
    }
    {
        auto native=prepare(0,0);
        native->memory[0x61FB]=0xF3; native->memory[0x61FC]=0; native->memory[0x61FD]=0x62;
        native->memory[0x6200]=0x25; native->memory[0x70B]=0xFF; native->memory[0x70C]=7;
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        expect(audio.advance_voice_stream_boundary(*native,0));
        run_rom(*reference,0xA0C9,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,20000000);
        compare(*native,*reference,"long finite prefix then stack spill"); ++compared;
    }
    for (unsigned invalid=0;invalid<5;++invalid) {
        auto native=prepare(0,0);
        if (invalid==0) { native->memory[0x6000]=0xF0; native->memory[0x6001]=0; native->memory[0x6002]=0x60; }
        if (invalid==1) { // A whole repeat cycle, rearmed forever after its counted loop ends.
            native->memory[0x61FB]=0xF0; native->memory[0x61FC]=0; native->memory[0x61FD]=0x60;
        }
        if (invalid==2) { // A long finite prefix, then a short exact cycle.
            native->memory[0x61FB]=0xF0; native->memory[0x61FC]=0; native->memory[0x61FD]=0x62;
            native->memory[0x6200]=0xF0; native->memory[0x6201]=0; native->memory[0x6202]=0x62;
        }
        if (invalid==3) {
            native->memory[0x61FB]=0xF0; native->memory[0x61FC]=2; native->memory[0x61FD]=0x20;
        }
        if (invalid==4) {
            native->memory[0x61FB]=0xF3; native->memory[0x61FC]=0; native->memory[0x61FD]=0x62;
            native->memory[0x70B]=0xFF; native->memory[0x70C]=0x1F; // Actual $2000 stack write.
        }
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        const auto before=native->memory; const auto state=audio.snapshot();
        expect(!audio.advance_voice_stream_boundary(*native,0));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && audio.state()==state);
    }
    std::cout << compared << " long audio streams and " << driver_frames
              << " complete audio ticks matched ROM; 5 atomic rejections passed\n";
}

void check_encounter_loop_admission(const MemoryBus& seed) {
    unsigned animations=0, texts=0, cycles=0, interrupts=0;
    const auto animation_fixture = [&]() {
        auto bus=encounter_fixture(seed,0,4);
        bus->memory[0x411]=1; bus->memory[0x70]=0; bus->memory[0x71]=0x60;
        bus->memory[0x6000]=0x20; bus->memory[0x6004]=0x40;
        bus->memory[0x6007]=bus->memory[0x600A]=1;
        bus->memory[0x6008]=bus->memory[0x6009]=bus->memory[0x600B]=2;
        return bus;
    };
    const auto compare_animation = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        EncounterManager manager; manager.import_legacy_state(native);
        manager.advance_object_animation(native,native.memory[0x10]);
        if (!manager.native_frame_supported()) {
            bool limited=false;
            try { run_rom(*reference,0x8BB9,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,20000); }
            catch (const std::runtime_error& e) {
                limited=std::string(e.what()).find("oracle did not terminate")!=std::string::npos;
            }
            expect(limited); ++cycles; return;
        }
        run_rom(*reference,0x8BB9);
        compare(native,*reference,"encounter duration alias "+std::to_string(animations));
        ++animations;
    };
    // A's tile stores can overwrite B's timer/index or its state gate.
    for (unsigned object=0x200;object<=0x7D0;++object) {
        auto native=animation_fixture();
        native->memory[0x5C]=static_cast<std::uint8_t>(object);
        native->memory[0x5D]=static_cast<std::uint8_t>(object >> 8);
        compare_animation(*native);
    }
    for (unsigned index=0;index<256;++index)
    for (const std::uint8_t duration : {0,1,0xFF}) {
        auto native=animation_fixture();
        native->memory[0x409]=static_cast<std::uint8_t>(index);
        native->memory[0x408]=0xFF;
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0;
        native->memory[0x6000]=0x20; native->memory[0x6004]=0xFF;
        native->memory[0x6000+static_cast<std::uint8_t>(8+index)]=duration;
        compare_animation(*native);
    }
    for (unsigned address=0;address<0x7F4;++address) {
        auto native=animation_fixture();
        constexpr std::uint8_t block[]{0x20,0,0,0,0x40,0,0,1,0,2,1,2};
        for (unsigned i=0;i<12;++i) native->memory[address+i]=block[i];
        native->memory[0x70]=static_cast<std::uint8_t>(address);
        native->memory[0x71]=static_cast<std::uint8_t>(address >> 8);
        native->memory[0x5C]=0; native->memory[0x5D]=6;
        native->memory[0x418]=0; native->memory[0x10]=0;
        compare_animation(*native);
    }
    for (unsigned index=0;index<256;++index)
    for (const std::uint8_t script : {0,1})
    for (const std::uint8_t duration : {1,0xFF}) {
        auto native=animation_fixture();
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0;
        native->memory[0x6000]=0xFF; native->memory[0x6004]=0x40;
        native->memory[0x600B]=duration;
        native->memory[0x40A]=0xFF; native->memory[0x40B]=static_cast<std::uint8_t>(index);
        native->memory[0x418]=script;
        compare_animation(*native);
    }
    const auto compare_text = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native);
        EncounterManager manager; manager.import_legacy_state(native);
        manager.advance_transition_text(native);
        expect(manager.native_frame_supported());
        run_rom(*reference,0x92B7);
        compare(native,*reference,"encounter text alias "+std::to_string(texts));
        ++texts;
    };
    for (unsigned offset=1;offset<256;++offset)
    for (const std::uint8_t cursor : {0,0x1F,0x3F,0xFF})
    for (const std::uint8_t terminal : {0x43,0x80,0x2E}) {
        auto native=encounter_fixture(seed,1,3);
        native->memory[0x56]=0; native->memory[0x57]=0x60;
        native->memory[0x422]=static_cast<std::uint8_t>(offset);
        native->memory[0x41F]=4; native->memory[0x425]=cursor; native->memory[0x42D]=0x3F;
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=(i & 1) ? 0xFF : 0x40;
        const auto end=static_cast<std::uint8_t>(offset+((offset*13) & 255));
        native->memory[0x6000+end]=terminal;
        compare_text(*native);
    }
    for (unsigned address=0;address<0x7FE;++address) {
        auto native=encounter_fixture(seed,1,3);
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0x80;
        native->memory[address+1]=0xFF; native->memory[address+2]=0x80;
        native->memory[0x56]=static_cast<std::uint8_t>(address);
        native->memory[0x57]=static_cast<std::uint8_t>(address >> 8);
        native->memory[0x422]=1; native->memory[0x41F]=4;
        native->memory[0x425]=0x3F; native->memory[0x42D]=0x20;
        compare_text(*native);
    }
    {
        auto native=encounter_fixture(seed,1,3);
        for (unsigned i=0;i<256;++i) native->memory[0x425+i]=0xFF;
        native->memory[0x56]=0x25; native->memory[0x57]=4;
        native->memory[0x422]=1; native->memory[0x41F]=4;
        native->memory[0x425]=0x41;
        compare_text(*native);
        // Y wraps once with a different PPU cursor, then reads $5F as a
        // positive glyph prefix on its second visit to source $0425.
        expect(native->memory[0x422]==2 && native->memory[0x425]==0x5F &&
            native->memory[0x423]==0xFF && native->writes.size()==516);
    }
    for (unsigned kind=0;kind<9;++kind)
    for (const std::uint8_t incoming_x : {0,0xA7})
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=animation_fixture();
        if (kind<8) {
            constexpr std::uint16_t objects[]{0x405,0x406,0x407,0x408,0x40C,0x40F,0x413,0x417};
            native->memory[0x10]=1; // The frame increment reaches even animation tick 2.
            native->memory[0x6E]=0; native->memory[0x6F]=0x60;
            native->memory[0x5C]=static_cast<std::uint8_t>(objects[kind]);
            native->memory[0x5D]=static_cast<std::uint8_t>(objects[kind] >> 8);
        } else {
            native=encounter_fixture(seed,1,3);
            native->memory[0x422]=1; native->memory[0x41F]=4;
            native->memory[0x56]=0; native->memory[0x57]=0x60;
            native->memory[0x6001]=0xFF; native->memory[0x6002]=0x80;
        }
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        if (entry==0x8010) expect(scene.try_advance_bank_three_interrupt(*native,calls));
        else {
            const auto result=scene.try_advance_interrupt(*native,calls,incoming_x);
            expect(result && result->route==InterruptRoute::Encounter && result->cpu_x==incoming_x);
        }
        std::uint8_t final_x=0;
        run_rom(*reference,entry,nullptr,&final_x,incoming_x,nullptr,0,nullptr,false,false,true);
        compare(*native,*reference,"bounded encounter loops complete interrupt");
        expect(calls.count==0 && final_x==incoming_x);
        const auto& state=scene.encounters().state();
        expect(state.animation_timer_a==native->memory[0x408] && state.animation_index_a==native->memory[0x409] &&
            state.animation_timer_b==native->memory[0x40A] && state.animation_index_b==native->memory[0x40B] &&
            state.script_state==native->memory[0x418]);
        ++interrupts;
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {2,0,3}; }
    };
    for (unsigned kind=0;kind<4;++kind)
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=animation_fixture();
        native->memory[0x10]=1;
        if (kind<2) {
            for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0;
            native->memory[0x6000]=kind==0 ? 0x20 : 0xFF;
            native->memory[0x6004]=kind==0 ? 0xFF : 0x40;
            native->memory[kind==0 ? 0x408 : 0x40A]=0xFF;
        } else {
            native=encounter_fixture(seed,1,3);
            native->memory[0x422]=1; native->memory[0x41F]=4;
            native->memory[0x56]=0; native->memory[0x57]=0x60;
            for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=kind==2 ? 0xFF : 0x40;
        }
        const auto memory=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        if (entry==0x8010) expect(!scene.try_advance_bank_three_interrupt(*native,calls,&buttons));
        else expect(!scene.try_advance_interrupt(*native,calls,0xA7,&buttons));
        expect(native->memory==memory && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && buttons.samples==0 && calls.count==0);
        expect(scene.phase()==GameplayPhase::Setup && scene.encounters().state().frame_stage==0);
    }
    std::cout << animations << " animation and " << texts << " text comparisons; " << cycles
              << " ROM cycle observations; " << interrupts << " complete interrupts; 8 atomic rejections passed\n";
}

void check_encounter_ram_mirrors(const MemoryBus& seed) {
    unsigned prefixes=0, interrupts=0, rejected=0;
    const auto word = [](MemoryBus& bus,unsigned address,std::uint16_t value) {
        bus.memory[address]=static_cast<std::uint8_t>(value);
        bus.memory[address+1]=static_cast<std::uint8_t>(value >> 8);
    };
    const auto compare_prefix = [&](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native); reference->mirror_cpu_ram=true;
        EncounterProgramReader reader; reader.import_legacy_state(native);
        const auto pointer=reader.state().program_address;
        const auto result=reader.advance(native);
        expect(result==EncounterProgramStep::TileQueued || result==EncounterProgramStep::ControlCommand);
        run_rom(*reference,0x88F9,nullptr,nullptr,0,nullptr,
            result==EncounterProgramStep::TileQueued ? 0x8A3A : 0x8943);
        compare(native,*reference,"mirrored encounter program "+std::to_string(prefixes));
        expect(reader.state().program_address==pointer && reader.state().offset==native.memory[0x41B]);
        ++prefixes;
    };
    for (unsigned address=0x800;address<0x2000;++address) {
        auto native=encounter_fixture(seed,0,4);
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0x80;
        for (unsigned i=0x800;i<0x2000;++i) native->memory[i]=0x5C;
        word(*native,0x6E,static_cast<std::uint16_t>(address));
        native->memory[0x41B]=0; native->memory[0x41D]=2;
        compare_prefix(*native);
    }
    for (const std::uint16_t mirror : {0x800,0x1000,0x1800})
    for (unsigned row=0;row<256;++row) {
        auto native=encounter_fixture(seed,0,4);
        for (unsigned i=0;i<256;++i) native->memory[0x419+i]=0x40;
        word(*native,0x6E,static_cast<std::uint16_t>(mirror+0x419));
        native->memory[0x41B]=native->memory[0x41C]=0;
        native->memory[0x41D]=2; native->memory[0x72]=static_cast<std::uint8_t>(row);
        compare_prefix(*native);
        expect(native->writes.size()==772 && native->memory[0x419]==0xC0 && native->memory[0x41B]==1);
    }
    const auto prepare = [&]() {
        auto native=encounter_fixture(seed,0,4); native->mirror_cpu_ram=true;
        native->memory[0x411]=1; native->memory[0x600]=0;
        word(*native,0x70,0x8000); word(*native,0x6E,0x8000);
        return native;
    };
    for (const std::uint16_t mirror : {0x800,0x1000,0x1800})
    for (unsigned family=0;family<9;++family)
    for (const std::uint8_t incoming_x : {0,0xA7})
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=prepare();
        word(*native,0x70,static_cast<std::uint16_t>(mirror+0x680));
        native->memory[0x680]=native->memory[0x684]=0xFF;
        if (family==0) {
            for (unsigned i=0;i<256;++i) native->memory[0x419+i]=0x40;
            word(*native,0x6E,static_cast<std::uint16_t>(mirror+0x419));
            native->memory[0x41B]=native->memory[0x41C]=0; native->memory[0x41D]=2;
        } else if (family<=3) {
            word(*native,0x6E,static_cast<std::uint16_t>(mirror+0x640));
            native->memory[0x640]=family==1 ? 0x41 : family==2 ? 0x42 : 0x44;
            native->memory[0x641]=family==2 ? 0x30 : 0;
            native->memory[0x41D]=2;
            word(*native,0x6C,static_cast<std::uint16_t>(mirror+0x700));
            native->memory[0x705]=native->memory[0x706]=0xFF;
            native->memory[0x400]=9;
        } else if (family==4 || family==7) {
            native->memory[0x418]=family==7 ? 0x85 : 5;
            word(*native,0x56,static_cast<std::uint16_t>(mirror+0x640));
            word(*native,0x58,static_cast<std::uint16_t>(mirror+0x680));
            native->memory[0x640]=native->memory[0x680]=0;
            native->memory[0x641]=0x20; native->memory[0x681]=0x40;
            native->memory[0x642]=native->memory[0x682]=family==7 ? 0xFF : 1;
            native->memory[0x643]=0x30; native->memory[0x683]=0x50;
            native->memory[0x644]=native->memory[0x684]=0xFF;
            for (unsigned i=0;i<32;++i) native->memory[0x140+i]=static_cast<std::uint8_t>(0x30+i);
        } else if (family==5) {
            word(*native,0x70,static_cast<std::uint16_t>(mirror+0x640));
            native->memory[0x10]=1;
            native->memory[0x640]=0x20; native->memory[0x644]=0x40;
            native->memory[0x647]=native->memory[0x64A]=1;
            native->memory[0x648]=0; native->memory[0x649]=native->memory[0x64B]=2;
        } else if (family==6) {
            native=encounter_fixture(seed,1,3); native->mirror_cpu_ram=true;
            word(*native,0x56,static_cast<std::uint16_t>(mirror+0x640));
            native->memory[0x422]=1; native->memory[0x41F]=4;
            native->memory[0x425]=0x3F; native->memory[0x42D]=0x20;
            native->memory[0x641]=0xFF; native->memory[0x642]=0x40;
            native->memory[0x643]=0x2E; native->memory[0x644]=0x80;
        } else {
            word(*native,0x6E,static_cast<std::uint16_t>(mirror+0x7FF));
            native->memory[0x7FF]=0x80; native->memory[0x41D]=2;
        }
        SceneController scene;
        const unsigned ticks=family==4 ? 4 : family==7 ? 3 : 1;
        for (unsigned tick=0;tick<ticks;++tick) {
            native->writes.clear();
            auto reference=std::make_unique<MemoryBus>(*native);
            NoGameplayCalls calls;
            if (entry==0x8010) expect(scene.try_advance_bank_three_interrupt(*native,calls));
            else {
                const auto result=scene.try_advance_interrupt(*native,calls,incoming_x);
                expect(result && result->route==InterruptRoute::Encounter && result->cpu_x==incoming_x);
            }
            std::uint8_t expected_x=0;
            run_rom(*reference,entry,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,false,false,true);
            compare(*native,*reference,"mirrored encounter family/tick "+std::to_string(family)+"/"+std::to_string(tick));
            expect(calls.count==0 && expected_x==incoming_x &&
                native->hardware_reads==reference->hardware_reads && native->controller_reads==reference->controller_reads);
            ++interrupts;
        }
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {0xFF,0xFF,0xFF}; }
    };
    for (unsigned invalid=0;invalid<9;++invalid)
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=prepare();
        if (invalid==0 || invalid==6 || invalid==8) {
            word(*native,0x6E,0x1FFF); native->memory[0x41D]=2;
            native->memory[0x7FF]=invalid==0 ? 0x40 : invalid==6 ? 0x44 : 0x42;
        } else if (invalid==1) {
            word(*native,0x70,0x1FF8); native->memory[0x10]=1;
            native->memory[0x7F8]=0x20; native->memory[0x7FC]=0xFF; native->memory[0x7FF]=1;
        } else if (invalid==2 || invalid==3) {
            native=encounter_fixture(seed,1,3); native->mirror_cpu_ram=true;
            word(*native,0x56,invalid==2 ? 0x1FFF : 0x1FFE);
            native->memory[0x422]=1; native->memory[0x41F]=4; native->memory[0x7FF]=0x2E;
        } else if (invalid==4 || invalid==5) {
            native->memory[0x418]=invalid==4 ? 5 : 0x15;
            word(*native,invalid==4 ? 0x56 : 0x58,0x1FFF);
            native->memory[0x7FF]=0;
        } else {
            word(*native,0x6E,0x6000); native->memory[0x6000]=0x43; native->memory[0x41D]=2;
            word(*native,0x6C,0x1FFB); native->memory[0x400]=9;
        }
        const auto memory=native->memory;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        if (entry==0x8010) expect(!scene.try_advance_bank_three_interrupt(*native,calls,&buttons));
        else expect(!scene.try_advance_interrupt(*native,calls,0xA7,&buttons));
        expect(native->memory==memory && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && buttons.samples==0 && calls.count==0 &&
            scene.phase()==GameplayPhase::Setup && scene.encounters().state().frame_stage==0);
        ++rejected;
    }
    {
        auto source=prepare(); source->mirror_cpu_ram=false;
        source->memory[0]=0x12; source->memory[0x2002]=0xA5;
        bool supported=true; detail::EncounterDataBus data(*source,supported);
        expect(data.read(0x800)==0x12 && supported);
        data.write(0x800,0x34);
        expect(source->writes.back().first==0x800 && source->memory[0x800]==0x34 && source->memory[0]==0x12);
        expect(data.read(0x2002)==0xFF && !supported && source->hardware_reads==0);
        supported=true;
        expect(data.read_ppu_status()==0xA5 && supported && source->hardware_reads==1);
    }
    std::cout << prefixes << " mirrored encounter prefixes and " << interrupts
              << " complete interrupts matched ROM; " << rejected << " atomic rejections and source/status contract passed\n";
}

void check_encounter_program_reader(const MemoryBus& seed) {
    unsigned compared=0, interrupts=0;
    const auto check = [&](MemoryBus& native, std::uint16_t stop, EncounterProgramStep expected) {
        auto reference=std::make_unique<MemoryBus>(native);
        EncounterProgramReader reader; reader.import_legacy_state(native);
        expect(reader.advance(native)==expected);
        run_rom(*reference,0x88F9,nullptr,nullptr,0,nullptr,stop);
        compare(native,*reference,"typed encounter program "+std::to_string(compared));
        const auto& state=reader.state();
        expect(state.offset==native.memory[0x41B] && state.delay==native.memory[0x41D] &&
            state.command_scratch==native.memory[0] && state.ppu_row==native.memory[0x72] &&
            state.queued_tile_value==native.memory[0x419] && state.queued_tile_request==native.memory[0x412]);
        ++compared;
    };
    for (unsigned offset=0;offset<256;++offset)
    for (const std::uint8_t plain : {0,0x2E,0x2F,0x3F})
    for (const std::uint8_t terminal : {0x80,0xFF}) {
        auto native=encounter_fixture(seed,0,4);
        native->memory[0x6F]=0x60; native->memory[0x6E]=0;
        native->memory[0x41B]=static_cast<std::uint8_t>(offset);
        native->memory[0x41D]=2; native->memory[0x72]=static_cast<std::uint8_t>(offset);
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=(i & 1) ? plain : 0x40;
        const auto end=static_cast<std::uint8_t>(offset+((offset*37) & 255));
        native->memory[0x6000+end]=terminal;
        check(*native,0x8A3A,EncounterProgramStep::TileQueued);
    }
    for (unsigned control=0x41;control<0x80;++control)
    for (const std::uint8_t offset : {0,1,0x7F,0xFF}) {
        auto native=encounter_fixture(seed,0,4);
        native->memory[0x6F]=0x60; native->memory[0x6E]=0;
        native->memory[0x41D]=0xFF; native->memory[0x41B]=offset;
        for (unsigned i=0;i<3;++i)
            native->memory[0x6000+static_cast<std::uint8_t>(offset+i)]=(i & 1) ? 0x2E : 0x40;
        native->memory[0x6000+static_cast<std::uint8_t>(offset+3)]=static_cast<std::uint8_t>(control);
        check(*native,0x8943,EncounterProgramStep::ControlCommand);
    }
    for (const std::uint8_t delay : {0,1}) {
        auto native=encounter_fixture(seed,0,4);
        native->memory[0x6F]=0x20; // Waiting does not dereference hardware.
        native->memory[0x41D]=delay;
        check(*native,0x8A3A,EncounterProgramStep::Waiting);
    }
    // Every CPU RAM source address, including delay/offset/command aliases.
    // The first original-ROM instruction path independently determines the
    // writes; native admission merely selects its terminal comparison point.
    for (unsigned address=0;address<0x800;++address) {
        auto native=encounter_fixture(seed,0,4);
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0x80;
        native->memory[0x6E]=static_cast<std::uint8_t>(address);
        native->memory[0x6F]=static_cast<std::uint8_t>(address >> 8);
        native->memory[0x41B]=0; native->memory[0x41D]=2;
        EncounterProgramReader probe; probe.import_legacy_state(*native);
        auto isolated=std::make_unique<MemoryBus>(*native);
        const auto terminal=probe.advance(*isolated);
        expect(terminal==EncounterProgramStep::TileQueued || terminal==EncounterProgramStep::ControlCommand);
        check(*native,terminal==EncounterProgramStep::TileQueued ? 0x8A3A : 0x8943,terminal);
    }
    for (const std::uint8_t row : {0,0x1F,0x80,0xF0}) {
        auto native=encounter_fixture(seed,0,4);
        native->memory[0x6E]=0x70; native->memory[0x6F]=0;
        native->memory[0x70]=native->memory[0x71]=0x40;
        native->memory[0x72]=row; native->memory[0x73]=0x80;
        native->memory[0x41D]=2;
        EncounterProgramReader probe; probe.import_legacy_state(*native);
        auto isolated=std::make_unique<MemoryBus>(*native);
        const auto terminal=probe.advance(*isolated);
        check(*native,terminal==EncounterProgramStep::TileQueued ? 0x8A3A : 0x8943,terminal);
    }
    const auto mutable_fixture = [&](std::uint8_t row) {
        auto native=encounter_fixture(seed,0,4);
        for (unsigned i=0;i<256;++i) native->memory[0x419+i]=0x40;
        native->memory[0x6E]=0x19; native->memory[0x6F]=4;
        native->memory[0x70]=0; native->memory[0x71]=0x80;
        native->memory[0x41B]=native->memory[0x41C]=0;
        native->memory[0x41D]=2; native->memory[0x411]=1;
        native->memory[0x72]=row;
        return native;
    };
    for (unsigned row=0;row<256;++row) {
        auto native=mutable_fixture(static_cast<std::uint8_t>(row));
        check(*native,0x8A3A,EncounterProgramStep::TileQueued);
        // 256 three-store prefix commands and the terminal's three stores,
        // preceded by one delay store: termination occurs on command 257.
        expect(native->writes.size()==772 && native->memory[0x41B]==1 && native->memory[0x419]==0xC0);
    }
    for (const std::uint8_t row : {0,0x20,0x40,0x60,0x80,0xA0,0xC0,0xE0})
    for (const std::uint8_t incoming_x : {0,0xA7})
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=mutable_fixture(row);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        if (entry==0x8010) expect(scene.try_advance_bank_three_interrupt(*native,calls));
        else {
            const auto result=scene.try_advance_interrupt(*native,calls,incoming_x);
            expect(result && result->route==InterruptRoute::Encounter && result->cpu_x==incoming_x);
        }
        std::uint8_t expected_x=0;
        run_rom(*reference,entry,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,false,false,true);
        compare(*native,*reference,"257-command encounter interrupt");
        expect(calls.count==0 && expected_x==incoming_x &&
            native->hardware_reads==reference->hardware_reads && native->controller_reads==reference->controller_reads);
        expect(scene.encounters().state().program_offset==1 && scene.encounters().state().queued_tile_value==0xC0);
        ++interrupts;
    }
    unsigned rejected=0;
    for (unsigned invalid=0;invalid<6;++invalid) {
        auto native=encounter_fixture(seed,0,4);
        native->memory[0x6E]=0; native->memory[0x6F]=0x60;
        native->memory[0x41D]=2;
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=invalid==0 ? 0 : 0x40;
        if (invalid==2) { native->memory[0x6F]=0x20; }
        if (invalid==3) { native->memory[0x6F]=0x20; native->memory[0x6E]=1; }
        if (invalid==4) { native->memory[0x6E]=0xFF; native->memory[0x6F]=0x1F; native->memory[0x7FF]=0x40; }
        if (invalid==5) { native->memory[0x6E]=0xFF; native->memory[0x6F]=0x1F; }
        EncounterProgramReader reader; reader.import_legacy_state(*native);
        const auto state=reader.state(); const auto memory=native->memory;
        expect(reader.advance(*native)==EncounterProgramStep::InvalidData);
        expect(reader.state()==state && native->memory==memory && native->writes.empty() && native->hardware_reads==0);
        ++rejected;
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {2,0,3}; }
    };
    unsigned rejected_interrupts=0;
    for (unsigned invalid=0;invalid<3;++invalid)
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=mutable_fixture(0);
        native->memory[0x6E]=0; native->memory[0x6F]=0x60;
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0x40;
        if (invalid==1) { native->memory[0x6E]=0xFF; native->memory[0x6F]=0x1F; native->memory[0x7FF]=0x40; }
        if (invalid==2) native->memory[0x6F]=0x20;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        const auto before=native->memory;
        if (entry==0x8010) expect(!scene.try_advance_bank_three_interrupt(*native,calls,&buttons));
        else expect(!scene.try_advance_interrupt(*native,calls,0xA7,&buttons));
        expect(native->memory==before && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && buttons.samples==0);
        expect(scene.phase()==GameplayPhase::Setup && scene.encounters().state().frame_stage==0);
        ++rejected_interrupts;
    }
    std::cout << compared << " typed encounter program comparisons and " << interrupts
              << " complete interrupts matched ROM; " << rejected << " reader and "
              << rejected_interrupts << " interrupt atomic rejections passed\n";
}

void check_bank_three_long_audio(const MemoryBus& seed) {
    const auto prepare = [&](std::uint8_t voice, std::uint8_t repeats, std::uint8_t stage) {
        auto bus=long_audio_fixture(seed,voice,repeats);
        bus->mapped=3; bus->memory[0xFB]=3; bus->memory[0x14]=3;
        bus->memory[0x402]=2; bus->memory[0x410]=stage;
        bus->memory[0x411]=stage==4 ? 1 : 0;
        bus->memory[0x5C]=0; bus->memory[0x5D]=6;
        bus->memory[0x6E]=bus->memory[0x70]=0;
        bus->memory[0x6F]=bus->memory[0x71]=0x80;
        bus->use_controller_samples=true;
        return bus;
    };
    unsigned compared=0;
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {2,0,3}; }
    };
    for (unsigned invalid=0;invalid<8;++invalid)
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=prepare(0,0,4);
        if (invalid==0) { native->memory[0x6000]=0xF0; native->memory[0x6001]=0; native->memory[0x6002]=0x60; }
        if (invalid==1) {
            native->memory[0x61FB]=0xF0; native->memory[0x61FC]=2; native->memory[0x61FD]=0x20;
        }
        if (invalid==2 || invalid==7) {
            native->memory[0x61FB]=0xF3; native->memory[0x61FC]=0; native->memory[0x61FD]=0x62;
            native->memory[0x70B]=0xFF; native->memory[0x70C]=invalid==2 ? 7 : 0;
        }
        if (invalid==3) native->bank_five[0x223E]=0;
        if (invalid==4) native->unavailable_prg_address=0xA444;
        if (invalid==5 || invalid==6) {
            native->memory[0x6E0]=1; native->memory[0x6E1]=1;
            for (unsigned voice=0;voice<8;++voice) {
                native->bank_five[0x2444+2*voice]=0;
                native->bank_five[0x2445+2*voice]=invalid==5 ? 0x60 : 8;
            }
        }
        if (invalid==2) {
            auto reference=std::make_unique<MemoryBus>(*native);
            SceneController scene; NoGameplayCalls calls;
            expect(entry==0x8010 ? scene.try_advance_bank_three_interrupt(*native,calls) :
                scene.try_advance_interrupt(*native,calls,0xA7).has_value());
            std::uint8_t expected_x=0;
            run_rom(*reference,entry,nullptr,&expected_x,0xA7,nullptr,0,nullptr,false,false,true,20000000,true);
            compare(*native,*reference,"bank-three sound stack crossing into a RAM mirror");
            expect(calls.count==0 && expected_x==0xA7 && native->hardware_reads==reference->hardware_reads);
            ++compared;
            continue;
        }
        const auto before=native->memory; SceneController scene; NoGameplayCalls calls; Buttons buttons;
        const auto state=scene.snapshot();
        const bool admitted=entry==0x8010 ? scene.try_advance_bank_three_interrupt(*native,calls,&buttons) :
            scene.try_advance_interrupt(*native,calls,0xA7,&buttons).has_value();
        if (admitted) throw std::runtime_error("bank-three audio invalid fixture admitted "+std::to_string(invalid));
        expect(native->memory==before && native->writes.empty() && native->mapped==3 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && buttons.samples==0);
        expect(scene.snapshot().audio==state.audio && scene.phase()==GameplayPhase::Setup);
    }
    for (const std::uint8_t voice : {0,4})
    for (const std::uint8_t repeats : {130,131,0})
    for (const std::uint8_t stage : {0,4})
    for (const std::uint8_t incoming_x : {0,0xA7})
    for (const std::uint16_t entry : {0x8010,0xC081}) {
        auto native=prepare(voice,repeats,stage);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        if (entry==0x8010) {
            if (!scene.try_advance_bank_three_interrupt(*native,calls))
                throw std::runtime_error("bank-three long audio admission rejected");
        } else {
            const auto result=scene.try_advance_interrupt(*native,calls,incoming_x);
            if (!result) throw std::runtime_error("shared interrupt long audio admission rejected");
            expect(result->route==InterruptRoute::Encounter && result->cpu_x==incoming_x);
        }
        std::uint8_t expected_x=0;
        run_rom(*reference,entry,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,
            false,false,true,20000000,true);
        compare(*native,*reference,"bank-three long audio "+std::to_string(voice)+"/"+
            std::to_string(repeats)+"/"+std::to_string(stage)+"/"+std::to_string(incoming_x)+"/"+std::to_string(entry));
        expect(calls.count==0 && expected_x==incoming_x && native->mapped==3 && native->memory[0xFB]==3 &&
            native->hardware_reads==reference->hardware_reads && native->controller_reads==reference->controller_reads);
        expect(scene.snapshot().audio.voices[voice].stream_pointer==0x61FC);
        ++compared;
    }
    std::cout << compared << " bank-three interrupts with independent long audio matched ROM; "
              << "14 atomic rejections passed\n";
}

void check_audio_rom(const MemoryBus& seed) {
    unsigned compared=0;
    for (std::uint8_t voice=0;voice<8;++voice)
    for (unsigned note=0;note<128;++note)
    for (const std::uint8_t priority : {0,1}) {
        auto native=audio_voice_fixture(seed,voice);
        if (voice<4) native->memory[0x700+24*(voice+4)]=priority;
        native->memory[0x6000]=static_cast<std::uint8_t>(note);
        compare_audio_voice(*native,voice,"audio note/voice/priority "+std::to_string(note)+"/"+
            std::to_string(voice)+"/"+std::to_string(priority)); ++compared;
    }
    for (std::uint8_t voice=0;voice<8;++voice)
    for (unsigned control=0x80;control<0xF0;++control) {
        auto native=audio_voice_fixture(seed,voice);
        native->memory[0x6000]=static_cast<std::uint8_t>(control); native->memory[0x6001]=3;
        compare_audio_voice(*native,voice,"audio control/voice "+std::to_string(control)+"/"+
            std::to_string(voice)); ++compared;
    }
    for (std::uint8_t voice=0;voice<8;++voice)
    for (unsigned control=0xF0;control<256;++control) {
        auto native=audio_voice_fixture(seed,voice);
        const unsigned base=0x700+24*voice;
        native->memory[0x6000]=static_cast<std::uint8_t>(control);
        native->memory[0x6001]=3; native->memory[0x6002]=3; native->memory[0x6010]=3;
        if ((control & 7)==0 || (control & 7)==3) {
            native->memory[0x6001]=0x10; native->memory[0x6002]=0x60;
        }
        if ((control & 7)==2) {
            native->memory[base+19]=2; native->memory[base+9]=0x10; native->memory[base+10]=0x60;
        }
        if ((control & 7)==4) {
            native->memory[base+11]=0xC2; native->memory[0x7C0]=0x10; native->memory[0x7C1]=0x60;
        }
        compare_audio_voice(*native,voice,"audio flow/voice "+std::to_string(control)+"/"+
            std::to_string(voice)); ++compared;
    }
    unsigned alias_accepted=0, alias_rejected=0;
    for (std::uint8_t voice=0;voice<8;++voice)
    for (unsigned address=0;address<0x800;++address) {
        auto native=audio_voice_fixture(seed,voice);
        const unsigned base=0x700+24*voice;
        native->memory[address]=3;
        native->memory[base+1]=1;
        native->memory[base+3]=static_cast<std::uint8_t>(address);
        native->memory[base+4]=static_cast<std::uint8_t>(address >> 8);
        native->memory[0xF0]=static_cast<std::uint8_t>(base); native->memory[0xF1]=7;
        native->memory[0xF4]=voice;
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        if (!audio.advance_voice_stream_boundary(*native,voice)) {
            expect(native->writes.empty()); ++alias_rejected; continue;
        }
        run_rom(*reference,0xA0C9);
        compare(*native,*reference,"audio RAM alias voice/address "+std::to_string(voice)+"/"+
            std::to_string(address)); ++alias_accepted;
    }
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const std::uint8_t control : {0xF0,0xF8,0xF3,0xFB}) {
        auto native=audio_voice_fixture(seed,voice);
        const unsigned base=0x700+24*voice;
        native->memory[base+3]=0; native->memory[base+4]=0x61;
        for (unsigned i=0;i<254;++i) native->memory[0x6100+i]=0x80;
        native->memory[0x61FE]=control; native->memory[0x61FF]=0;
        native->bank_five[0]=3; // Wrapped high operand $80 chooses $8000.
        compare_audio_voice(*native,voice,"audio wrapped flow word"); ++compared;
    }
    for (const std::uint8_t control : {0xF0,0xF3}) {
        auto native=audio_voice_fixture(seed,0);
        native->memory[0x703]=0xFF; native->memory[0x704]=0xFF;
        native->memory[0xFFFF]=control;
        compare_audio_voice(*native,0,"audio CPU address wrap into RAM"); ++compared;
    }
    for (const std::uint8_t delta : {1,0xFF,2,0xFE,0x7F,0x80})
    for (const std::uint8_t note : {0,0x0B,0x0F,0x7F})
    for (unsigned progress=0;progress<256;++progress) {
        auto native=audio_voice_fixture(seed,0);
        native->memory[0x6000]=note;
        native->memory[0x714]=delta; native->memory[0x715]=static_cast<std::uint8_t>(progress);
        compare_audio_voice(*native,0,"audio pitch delta/progress "+std::to_string(delta)+"/"+
            std::to_string(progress)); ++compared;
    }
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const std::uint8_t counter : {0,1,2,0xFF})
    for (const std::uint8_t attenuation : {0,1,0x0F,0xFF})
    for (const std::uint8_t channel : {0,0x40,0x80,0xC0}) {
        auto native=audio_voice_fixture(seed,voice);
        const unsigned base=0x700+24*voice;
        native->memory[base+13]=attenuation; native->memory[base+14]=counter;
        native->memory[base+15]=channel; native->memory[0x6000]=3;
        compare_audio_voice(*native,voice,"audio envelope counter/attenuation/channel"); ++compared;
    }
    for (unsigned mirror=1;mirror<4;++mirror)
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const unsigned address : {0u,1u,4u,0x4Cu,0x6CFu,0x700u,0x7C0u,0x7FFu}) {
        auto native=audio_voice_fixture(seed,voice);
        const unsigned base=0x700+24*voice;
        const unsigned source=address+mirror*0x800;
        native->memory[address]=3; native->memory[base+1]=1;
        native->memory[base+3]=static_cast<std::uint8_t>(source);
        native->memory[base+4]=static_cast<std::uint8_t>(source >> 8);
        compare_audio_voice(*native,voice,"audio mirrored RAM source"); ++compared;
    }
    {
        auto native=audio_voice_fixture(seed,0);
        native->memory[0x702]=0xF3; // Reload makes the first stream byte a call.
        native->memory[0x703]=1; native->memory[0x704]=7;
        native->memory[0xF3F3]=3; // High operand aliases the freshly stored low.
        compare_audio_voice(*native,0,"audio F3 operand aliases stream-pointer store"); ++compared;
    }
    for (const unsigned target : {0x7C0u,0xFC0u,0x6010u}) {
        auto native=audio_voice_fixture(seed,0);
        native->memory[0x6000]=0xF3;
        native->memory[0x6001]=static_cast<std::uint8_t>(target);
        native->memory[0x6002]=static_cast<std::uint8_t>(target >> 8);
        native->memory[0x6003]=3;
        native->memory[0x6010]=0xF4;
        compare_audio_voice(*native,0,"audio call/return and mutable stack stream"); ++compared;
    }
    for (unsigned invalid=0;invalid<8;++invalid) {
        auto native=audio_voice_fixture(seed,0);
        native->memory[0x6000]=3;
        if (invalid<3) {
            const unsigned source=invalid==0 ? 0x2000 : invalid==1 ? 0x4016 : 0x5000;
            native->memory[0x703]=static_cast<std::uint8_t>(source);
            native->memory[0x704]=static_cast<std::uint8_t>(source >> 8);
        }
        if (invalid==3) { native->memory[0x6000]=0xF3; native->memory[0x70B]=0xFF; }
        if (invalid==4) { native->memory[0x6000]=0xF4; native->memory[0x70B]=0xC0; }
        if (invalid==5) { native->memory[0x6000]=0x80; native->bank_five[0x21AE]=0; }
        if (invalid==6) { native->memory[0x6000]=0xF0; native->bank_five[0x223E]=0; }
        if (invalid==7) {
            native->memory[0x6000]=0xF0; native->memory[0x6001]=0; native->memory[0x6002]=0x60;
        }
        if (invalid==3 || invalid==4) {
            compare_audio_voice(*native,0,"defined stack boundary spill/return"); ++compared;
            continue;
        }
        const auto before=native->memory;
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        auto state_before=std::make_unique<MemoryBus>(); audio.export_legacy_state(*state_before);
        expect(!audio.advance_voice_stream_boundary(*native,0));
        auto state_after=std::make_unique<MemoryBus>(); audio.export_legacy_state(*state_after);
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && state_before->memory==state_after->memory);
    }
    std::printf("Audio voice ROM comparisons: %u; RAM aliases: %u accepted, %u rejected\n",
        compared,alias_accepted,alias_rejected);
}

void check_scene_program(const MemoryBus& seed) {
    unsigned compared=0;
    for (const std::uint8_t phase : {0,1,2,3,4,5,6,7,0x0C,0x40})
    for (const std::uint8_t incoming : {0,0xA7,0xFF}) {
        auto native=scene_program_fixture(seed,phase);
        SceneController scene;
        compare_scene_program(*native,scene,incoming,"scene RAM phase "+std::to_string(phase)); ++compared;
    }
    for (const std::uint8_t high : {0,1,2,0xFF})
    for (unsigned low=0;low<256;++low) {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x35]=1; native->memory[0x541]=static_cast<std::uint8_t>(low);
        native->memory[0x542]=high;
        SceneController scene;
        compare_scene_program(*native,scene,0xA7,"scene RAM countdown"); ++compared;
    }
    for (const std::uint8_t phase : {0,3,4,5,6,7,0x0C,0x40})
    for (const std::uint8_t countdown : {1,2,3,0xFF})
    for (const std::uint8_t incoming : {0,0xA7,0xFF}) {
        auto native=scene_program_fixture(seed,phase);
        native->memory[0x13A]=countdown;
        SceneController scene;
        compare_scene_program(*native,scene,incoming,"scene RAM overlay RTI"); ++compared;
    }
    for (const std::uint8_t phase : {0,3,5,7,0x0C})
    for (const std::uint8_t death_room : {1,0x50,0x69,0x78,0xFF}) {
        auto native=scene_program_fixture(seed,phase);
        native->memory[0x13E]=1; native->memory[0x13F]=death_room;
        SceneController scene;
        compare_scene_program(*native,scene,0xA7,"scene RAM retry RTI"); ++compared;
    }
    for (const std::uint8_t pending : {0,0x50,0x51,0x69,0x77,0x78,0x8F,0x90,0xFF})
    for (const std::uint8_t timer : {0,1,0x0F,0x1F,0x2F,0x3F,0x4F,0x7F,0xFF})
    for (const std::uint8_t incoming : {0,0xA7,0xFF}) {
        auto native=scene_program_fixture(seed,0x0C);
        native->memory[0x28]=1; native->memory[0x29]=pending; native->memory[0x35]=timer;
        SceneController scene;
        compare_scene_program(*native,scene,incoming,"scene RAM special RTI"); ++compared;
    }
    for (unsigned held=0;held<256;++held)
    for (const std::uint8_t phase : {3,0x0C}) {
        auto native=scene_program_fixture(seed,phase);
        native->memory[0x10B]=static_cast<std::uint8_t>(held);
        native->memory[0x10C]=static_cast<std::uint8_t>(~held);
        native->memory[0x10D]=static_cast<std::uint8_t>(held^0xAA);
        SceneController scene;
        compare_scene_program(*native,scene,0xA7,"scene RAM saved input"); ++compared;
    }
    for (const std::uint8_t phase : {3,5})
    for (unsigned tile=0;tile<256;++tile) {
        auto native=scene_program_fixture(seed,phase);
        native->memory[0x3E]=0x80; native->memory[0x2007]=static_cast<std::uint8_t>(tile);
        SceneController scene;
        compare_scene_program(*native,scene,0xA7,"scene RAM sampled tile"); ++compared;
    }
    unsigned lifecycle=0;
    for (unsigned room=0;room<79;++room) {
        auto native=scene_program_fixture(seed,0);
        native->memory[0x106]=3; native->memory[0x29]=static_cast<std::uint8_t>(room);
        native->memory[0x2B]=0x77;
        SceneController scene; std::uint8_t cpu_x=0xA7;
        for (unsigned frame=0;frame<1024 && native->memory[0x14]<3;++frame) {
            native->writes.clear();
            const auto result=compare_scene_program(*native,scene,cpu_x,"RAM scene initialization room/frame "+
                std::to_string(room)+"/"+std::to_string(frame));
            expect(result.route==SceneProgramReturn::Subroutine); cpu_x=result.cpu_x; ++lifecycle;
        }
        expect(native->memory[0x14]>=3 && native->memory[0x14]<=7);
    }
    struct MappedInput final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {0x88,0x22,0x88}; }
    };
    for (unsigned invalid=0;invalid<11;++invalid) {
        auto native=scene_program_fixture(seed,3);
        if (invalid==0) native->memory[0xFB]=0;
        if (invalid==1) native->memory[0x600]=0;
        if (invalid==2) native->memory[0x568]=0;
        if (invalid==3) { native->bank_five[0xEEF]=0; native->memory[0x568]=0; }
        if (invalid==4) native->memory[0xC0E3]=0;
        if (invalid==5) native->memory[0xCA89]=0;
        if (invalid==6) {
            native->memory[0x301]=16;
            native->memory[0x310]=0xC1; native->memory[0x316]=1; // Unknown nested object target.
        }
        if (invalid==7) native->bank_six[0x10]=0;
        if (invalid==8) native->expose_prg_banks=false;
        if (invalid==9) { native->memory[0x13E]=1; native->memory[0x100]=0xB4; native->memory[0x13F]=1; }
        if (invalid==10) {
            native->memory[0x14]=0; native->memory[0x106]=3;
            native->memory[0x29]=0x58; // Actual parameter source $471D is I/O.
        }
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; MappedInput input;
        expect(!scene.try_advance_scene_ram_program(*native,calls,0xA7,&input));
        expect(native->memory==before && native->writes.empty() && native->mapped==5 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && input.samples==0);
        expect(scene.phase()==GameplayPhase::Setup);
    }
    {
        auto native=scene_program_fixture(seed,0); native->memory[0x106]=0;
        SceneController scene; NoGameplayCalls calls; MappedInput input;
        const auto result=scene.try_advance_scene_ram_program(*native,calls,0xA7,&input);
        expect(result && result->route==SceneProgramReturn::Subroutine && input.samples==1 && calls.count==0);
        expect(native->controller_reads==0 && native->memory[0x10B]==0x81 &&
            native->memory[0x10C]==0x42 && native->memory[0x10D]==1);
    }
    struct NoOpeningCalls final : OpeningCall {
        void call(BootBus&,std::uint16_t) override { throw std::runtime_error("opening adapter fell back"); }
    };
    for (const std::uint8_t overlay : {0,2}) {
        auto native=scene_program_fixture(seed,3);
        native->observed_x=0xA7; native->memory[0x500]=7; native->memory[0x506]=2;
        native->memory[0x13A]=overlay;
        SceneController scene; NoOpeningCalls calls; MappedInput input;
        scene.import_legacy_state(*native); scene.advance_opening_interrupt(*native,calls,&input);
        expect(input.samples==(overlay==0 ? 1u : 0u));
        expect(native->memory[0x541]==(overlay==0 ? 0xAF : 0xB0));
    }
    std::printf("Scene RAM program ROM comparisons: %u; initialization frames: %u; rejections: 11\n",compared,lifecycle);
}

struct UnsafeSource {};
struct OracleBus final : BootBus {
    explicit OracleBus(MemoryBus& value) : bus(value) {}
    MemoryBus& bus;
    std::uint8_t read(std::uint16_t address) override {
        if (address>=0x2000 && address<0x6000) throw UnsafeSource{};
        return bus.read(address);
    }
    void write(std::uint16_t address,std::uint8_t value) override { bus.write(address,value); }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

std::optional<RetryRoom> compare_retry_query(MemoryBus& native, std::uint8_t variant, std::uint8_t death) {
    native.mirror_cpu_ram=true; // The original CPU resolves all four RAM views.
    native.memory[0x100]=variant; native.memory[0x13F]=death;
    native.memory[0x13E]=1; native.memory[0x1B]=0x5A;
    const auto before=native.memory;
    auto reference=std::make_unique<MemoryBus>(native);
    OpeningEngineManager opening;
    const auto plan=opening.retry_room(native,variant,death);
    expect(native.memory==before && native.writes.empty() && native.hardware_reads==0 && native.controller_reads==0);
    bool terminates=false;
    try {
        OracleBus guarded(*reference);
        run_rom(guarded,0xE664,nullptr,nullptr,0,nullptr,0xE6CC,nullptr,false,false,false,5000);
        terminates=true;
    } catch (const UnsafeSource&) {
    } catch (const std::runtime_error& e) {
        if (std::string(e.what()).find("oracle did not terminate")==std::string::npos) throw;
    }
    expect(plan.has_value()==terminates);
    if (!plan) return std::nullopt;
    expect(plan->list_cpu_address==static_cast<std::uint16_t>(reference->memory[4] | reference->memory[5]<<8));
    expect(plan->pending_room==reference->memory[0x29] && plan->packed_scroll==reference->memory[0x2A] &&
        plan->sound_variant==reference->memory[0x100] && plan->spawn_coordinate==reference->memory[0x2B] &&
        plan->found==(reference->memory[0x1B]==0));
    return plan;
}

void check_retry_list_sources(const MemoryBus& seed) {
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {0xFF,0xFF,0xFF}; }
    };
    unsigned selected=0, rejected=0, interrupts=0, rejected_frames=0, ram_programs=0;
    const auto check_query = [&](MemoryBus& native, std::uint8_t variant, std::uint8_t death) {
        if (compare_retry_query(native,variant,death)) ++selected;
        else ++rejected;
    };
    // All eight-bit variants, including every adjacent word and high-bit alias.
    for (unsigned variant=0;variant<256;++variant)
    for (unsigned death=0;death<0x50;++death) {
        auto native=room_interrupt_fixture(seed,7,0,0xFF);
        check_query(*native,static_cast<std::uint8_t>(variant),static_cast<std::uint8_t>(death));
    }
    // Mutable list bytes can overlap pointer scratch, flags and payload stores.
    for (unsigned address=0;address<0x800;++address) {
        auto native=room_interrupt_fixture(seed,7,0,0xFF);
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0xA5;
        native->memory[0xE712]=static_cast<std::uint8_t>(address);
        native->memory[0xE713]=static_cast<std::uint8_t>(address >> 8);
        native->memory[address+1]=1; native->memory[address+2]=0x12;
        native->memory[address+3]=0xBD; native->memory[address+4]=0x77;
        check_query(*native,0,1);
    }
    for (unsigned packed=0;packed<256;++packed) {
        auto native=room_interrupt_fixture(seed,7,0,0xFF);
        native->memory[0xE712]=0x27; native->memory[0xE713]=0;
        native->memory[0x27]=1; native->memory[0x28]=1; native->memory[0x29]=0x12;
        native->memory[0x2A]=static_cast<std::uint8_t>(packed); native->memory[0x2B]=0x77;
        check_query(*native,0,1); // Reread of $2A sees the masked scroll byte.
    }
    for (unsigned record=0;record<64;++record) {
        auto native=room_interrupt_fixture(seed,7,0,0xFF);
        native->memory[0xE712]=0; native->memory[0xE713]=0x60;
        for (unsigned i=0;i<256;++i) native->memory[0x6000+i]=0xA5;
        native->memory[0x6000]=1; // X is a nonzero gate, never a remaining-record count.
        const auto cursor=static_cast<std::uint8_t>(1+4*record);
        native->memory[0x6000+cursor]=1;
        native->memory[0x6000+static_cast<std::uint8_t>(cursor+1)]=0x12;
        native->memory[0x6000+static_cast<std::uint8_t>(cursor+2)]=0xBD;
        native->memory[0x6000+static_cast<std::uint8_t>(cursor+3)]=0x77;
        check_query(*native,0,1);
    }
    for (unsigned variant=0;variant<256;++variant)
    for (const std::uint8_t death : {0,1,2,7,0x20,0x4F}) {
        auto native=room_interrupt_fixture(seed,7,0,0xFF);
        native->mirror_cpu_ram=true;
        native->memory[0x100]=static_cast<std::uint8_t>(variant);
        native->memory[0x13E]=1; native->memory[0x13F]=death;
        const auto memory=native->memory;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        const auto result=scene.try_advance_room_interrupt(*native,calls,0xA7,&buttons);
        bool terminates=false; std::uint8_t expected_x=0;
        try {
            OracleBus guarded(*reference);
            run_rom(guarded,0xC9F9,nullptr,&expected_x,0xA7,nullptr,0,nullptr,false,false,false,5000);
            terminates=true;
        } catch (const UnsafeSource&) {
        } catch (const std::runtime_error& e) {
            if (std::string(e.what()).find("oracle did not terminate")==std::string::npos) throw;
        }
        expect(result.has_value()==terminates);
        if (!result) {
            expect(native->memory==memory && native->writes.empty() && native->mapped==0 &&
                native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 && buttons.samples==0);
            expect(scene.phase()==GameplayPhase::Setup);
            ++rejected_frames; continue;
        }
        compare(*native,*reference,"expanded retry full interrupt");
        expect(*result==expected_x && calls.count==0 && native->controller_reads==0 && buttons.samples==0);
        ++interrupts;
    }
    // In the copied RAM-program route, lookup admission precedes the real
    // clock/PPUCTRL writes. These lists must read their projected new values.
    for (const std::uint16_t address : {3,0xFC})
    for (const std::uint8_t variant : {0,0x80})
    for (const std::uint8_t frame : {0,0xFF})
    for (const std::uint8_t second : {0,0x3B,0xFF})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto native=scene_program_fixture(seed,7);
        native->memory[0xE712]=static_cast<std::uint8_t>(address); native->memory[0xE713]=0;
        native->memory[address]=1;
        if (address==0xFC) { native->memory[0xFD]=1; native->memory[0xFE]=0x12; }
        native->memory[0x100]=variant; native->memory[0x13E]=1; native->memory[0x13F]=1;
        native->memory[0x10]=frame; native->memory[0x11]=second; native->memory[0x12]=0xBC;
        SceneController scene;
        compare_scene_program(*native,scene,incoming_x,"RAM retry observes interrupt prelude");
        ++ram_programs;
    }
    for (const std::uint8_t variant : {0x10,0x90}) {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x100]=variant; native->memory[0x13E]=1; native->memory[0x13F]=1;
        SceneController scene;
        compare_scene_program(*native,scene,0xA7,"adjacent retry word selects empty RAM list");
        expect(native->memory[0x29]==0 && native->memory[0x100]==variant);
        ++ram_programs;
    }
    std::cout << selected << " retry selections and " << interrupts << " complete interrupts matched ROM; "
              << rejected << " source/cycle rejections and " << rejected_frames << " atomic frame rejections; "
              << ram_programs << " copied-program retry interrupts matched ROM\n";
}

void check_retry_ram_mirrors(const MemoryBus& seed) {
    unsigned selected=0, rejected=0, interrupts=0, rejected_frames=0;
    const auto query = [&](MemoryBus& native) {
        const auto result=compare_retry_query(native,0,1);
        if (result) ++selected; else ++rejected;
        return result;
    };
    const auto prepare = [&](std::uint16_t pointer, bool copied) {
        auto native=copied ? scene_program_fixture(seed,7) : room_interrupt_fixture(seed,7,0,0xFF);
        native->mirror_cpu_ram=true;
        native->memory[0xE712]=static_cast<std::uint8_t>(pointer);
        native->memory[0xE713]=static_cast<std::uint8_t>(pointer >> 8);
        constexpr std::uint8_t fields[]{1,1,0x12,0xBD,0x77};
        for (unsigned offset=0;offset<5;++offset) {
            const auto address=static_cast<std::uint16_t>(pointer+offset);
            if (address<0x2000) native->memory[address & 0x7FF]=fields[offset];
        }
        native->memory[0x13E]=1; native->memory[0x13F]=1;
        return native;
    };
    // Poison each flat mirror image. The CPU oracle reads only canonical
    // RAM, independently of the typed reader's effective-address resolver.
    for (unsigned address=0x800;address<0x2000;++address) {
        auto native=prepare(static_cast<std::uint16_t>(address),false);
        for (unsigned i=0x800;i<0x2000;++i) native->memory[i]=0x5C;
        query(*native);
    }
    for (const std::uint16_t mirror : {0x800,0x1000,0x1800})
    for (unsigned packed=0;packed<256;++packed) {
        auto native=prepare(static_cast<std::uint16_t>(mirror+0x27),false);
        native->memory[0x2A]=static_cast<std::uint8_t>(packed);
        const auto plan=query(*native);
        expect(plan && plan->found && plan->sound_variant==0 && plan->packed_scroll==(packed & 0xF0));
    }
    for (const std::uint16_t mirror : {0,0x800,0x1000,0x1800}) {
        auto native=prepare(static_cast<std::uint16_t>(mirror+5),false);
        const auto plan=query(*native);
        expect(plan && plan->list_cpu_address==mirror+5 && plan->found==(mirror!=0));
        // Canonical $0005 sees pointer high zero (empty); its mirrors see
        // $08/$10/$18, so they must search rather than normalize the pointer.
    }
    for (const std::uint16_t pointer : {0x1FFC,0x1FFD,0x1FFE,0x1FFF,0x2000}) {
        auto native=prepare(pointer,false);
        expect(!query(*native)); // I/O begins after effective-address addition.
    }
    {
        auto native=prepare(0x1FFB,false);
        const auto plan=query(*native);
        expect(plan && plan->found && plan->spawn_coordinate==0x77);
    }
    for (const std::uint16_t mirror : {0x800,0x1000,0x1800}) {
        auto native=prepare(static_cast<std::uint16_t>(mirror+0x600),false);
        for (unsigned i=0x600;i<0x700;++i) native->memory[i]=0xA5;
        expect(!query(*native));
    }
    for (const std::uint16_t mirror : {0x800,0x1000,0x1800})
    for (const std::uint16_t base : {3,0x27,0xFC,0x13E,0x7FB})
    for (const bool copied : {false,true})
    for (const std::uint8_t variant : {0,0x80})
    for (const std::uint8_t frame : {0,0xFF})
    for (const std::uint8_t second : {0,0x3B})
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto native=prepare(static_cast<std::uint16_t>(mirror+base),copied);
        native->memory[0x100]=variant;
        native->memory[0x10]=frame; native->memory[0x11]=second; native->memory[0x12]=0xBC;
        SceneController scene;
        if (copied) compare_scene_program(*native,scene,incoming_x,"mirrored retry RAM program");
        else compare_room_interrupt(*native,scene,incoming_x,"mirrored retry fixed interrupt");
        ++interrupts;
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {0xFF,0xFF,0xFF}; }
    };
    const auto reject = [&](MemoryBus& native,bool copied) {
        const auto memory=native.memory; const auto mapped=native.mapped;
        SceneController scene; NoGameplayCalls calls; Buttons buttons;
        if (copied) expect(!scene.try_advance_scene_ram_program(native,calls,0xA7,&buttons));
        else expect(!scene.try_advance_room_interrupt(native,calls,0xA7,&buttons));
        expect(native.memory==memory && native.writes.empty() && native.mapped==mapped &&
            native.hardware_reads==0 && native.controller_reads==0 && buttons.samples==0 && calls.count==0 &&
            scene.phase()==GameplayPhase::Setup);
        ++rejected_frames;
    };
    for (const std::uint16_t pointer : {0x1FFC,0x1FFD,0x1FFE,0x1FFF,0x2000})
    for (const bool copied : {false,true}) {
        auto native=prepare(pointer,copied); reject(*native,copied);
    }
    for (const std::uint16_t mirror : {0x800,0x1000,0x1800})
    for (const bool copied : {false,true}) {
        auto native=prepare(static_cast<std::uint16_t>(mirror+0x600),copied);
        for (unsigned i=0x600;i<0x700;++i) native->memory[i]=0xA5;
        if (copied) native->memory[0x600]=0x60;
        reject(*native,copied);
    }
    std::cout << selected << " mirrored retry selections matched ROM; " << rejected
              << " source/cycle rejections; " << interrupts << " complete interrupt comparisons; "
              << rejected_frames << " atomic frame rejections passed\n";
}

void check_room_interrupts(const MemoryBus& seed) {
    unsigned compared=0;
    for (const std::uint8_t phase : {0,1,2}) {
        auto native=room_interrupt_fixture(seed,phase,0,0);
        native->memory[0x13]=0; native->memory[0x106]=0;
        native->memory[0x2C]=0x09; native->memory[0x2D]=0x80;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"setup phase "+std::to_string(phase)); ++compared;
    }
    unsigned initialized=0, initialization_frames=0;
    for (unsigned room=0;room<79;++room) {
        auto native=room_interrupt_fixture(seed,0,0,0);
        native->memory[0x29]=static_cast<std::uint8_t>(room);
        native->memory[0x2A]=0; native->memory[0x2B]=0x77;
        native->memory[0x106]=3;
        SceneController scene;
        std::uint8_t cpu_x=0xA7;
        for (unsigned frame=0;frame<1024 && native->memory[0x14]<3;++frame) {
            native->writes.clear();
            cpu_x=compare_room_interrupt(*native,scene,cpu_x,"scene initialization room/frame "+
                std::to_string(room)+"/"+std::to_string(frame));
            ++initialization_frames;
        }
        expect(native->memory[0x14]>=3 && native->memory[0x14]<=7);
        ++initialized;
    }
    std::printf("Scene initialization ROM comparisons: %u frames across %u rooms\n",initialization_frames,initialized);
    unsigned setup_edges=0;
    for (const std::uint8_t selector : {0,1,2})
    for (const std::uint8_t tick : {0,7})
    for (unsigned held=0;held<256;++held) {
        auto native=room_interrupt_fixture(seed,0,0,0);
        native->memory[0x106]=selector; native->memory[0x12A]=3;
        native->memory[0x10]=tick;
        native->memory[0x10B]=static_cast<std::uint8_t>(held);
        native->memory[0x10C]=0x53; native->memory[0x10D]=static_cast<std::uint8_t>(held);
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"setup selector/held "+
            std::to_string(selector)+"/"+std::to_string(held)); ++setup_edges;
    }
    for (unsigned scroll=0;scroll<256;++scroll) {
        auto native=room_interrupt_fixture(seed,0,0,0);
        native->memory[0x29]=static_cast<std::uint8_t>(scroll%79);
        native->memory[0x2A]=static_cast<std::uint8_t>(scroll);
        native->memory[0x106]=0xFF;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"setup ready/packed scroll "+std::to_string(scroll)); ++setup_edges;
    }
    std::printf("Setup selector/scroll edge ROM comparisons: %u\n",setup_edges);
    unsigned special_frames=0;
    for (unsigned pending=0;pending<256;++pending)
    for (unsigned timer=0;timer<256;++timer)
    for (const std::uint8_t tick : {0,1}) {
        auto native=room_interrupt_fixture(seed,0x0C,static_cast<std::uint8_t>(timer),0xFF);
        native->memory[0x28]=1; native->memory[0x29]=static_cast<std::uint8_t>(pending);
        native->memory[0x10]=tick; native->memory[0x2A]=3;
        native->memory[0x238]=static_cast<std::uint8_t>(timer*7);
        native->memory[0x23B]=static_cast<std::uint8_t>(pending*11);
        native->memory[0x139]=static_cast<std::uint8_t>(timer & 1);
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"special phase pending/timer/tick "+
            std::to_string(pending)+"/"+std::to_string(timer)+"/"+std::to_string(tick)); ++special_frames;
    }
    for (unsigned marker=0;marker<256;++marker)
    for (const std::uint8_t incoming : {0,0xA7,0xFF}) {
        auto native=room_interrupt_fixture(seed,0x0C,0,0xFF);
        native->memory[0x28]=static_cast<std::uint8_t>(marker);
        SceneController scene;
        compare_room_interrupt(*native,scene,incoming,"special phase transition marker/X"); ++special_frames;
    }
    unsigned special_lifecycle_frames=0;
    for (const std::uint8_t pending : {0,0x50,0x51,0x69,0x77,0x78,0x8F,0x90,0xFF}) {
        auto native=room_interrupt_fixture(seed,0x0C,0,0xFF);
        native->memory[0x28]=1; native->memory[0x29]=pending;
        native->memory[0x2A]=3;
        SceneController scene; std::uint8_t cpu_x=0xA7;
        for (unsigned frame=0;frame<256 && native->memory[0xFB]==0 && native->memory[0x14]==0x0C;++frame) {
            native->writes.clear();
            cpu_x=compare_room_interrupt(*native,scene,cpu_x,"special transition lifecycle room/frame "+
                std::to_string(pending)+"/"+std::to_string(frame)); ++special_lifecycle_frames;
        }
        expect(native->memory[0xFB]!=0 || native->memory[0x14]!=0x0C);
    }
    std::printf("Special transition interrupt ROM comparisons: %u\n",special_frames);
    std::printf("Special transition lifecycle ROM comparisons: %u\n",special_lifecycle_frames);
    unsigned default_phases=0;
    for (unsigned phase=7;phase<256;++phase) {
        if (phase==0x0C) continue;
        for (const std::uint8_t ppu_state : {0,7,10})
        for (const std::uint8_t step : {0,3,7,8}) {
            auto native=room_interrupt_fixture(seed,static_cast<std::uint8_t>(phase),0,ppu_state);
            native->memory[0x13]=4; native->memory[0x30]=step;
            SceneController scene;
            compare_room_interrupt(*native,scene,0xA7,"default fixed phase/PPU/step "+
                std::to_string(phase)+"/"+std::to_string(ppu_state)+"/"+std::to_string(step)); ++default_phases;
        }
    }
    std::printf("Default phase route ROM comparisons: %u\n",default_phases);
    for (const std::uint8_t phase : {3,4,5,6,7})
    for (const std::uint8_t hold : {0,1})
    for (const std::uint8_t ppu_state : {0,4,7,10})
    for (const std::uint8_t incoming_x : {0,0xA7,0xFF})
    for (const std::uint8_t tick : {0,1,0xFF})
    for (const bool armed : {false,true}) {
        if (armed && phase!=3) continue;
        auto native=room_interrupt_fixture(seed,phase,hold,ppu_state);
        native->memory[0x10]=tick;
        native->memory[0x36]=armed ? 4 : 1; native->memory[0x38]=0xC8;
        native->memory[0x3A]=0x10; native->memory[0x3C]=1;
        native->memory[0x10D]=armed ? 1 : 0; native->memory[0x421]=ppu_state;
        native->memory[0x238]=0x80; native->memory[0x23B]=0x78;
        native->memory[0xFF]=0xB0; native->memory[0xFE]=0x1E;
        SceneController scene;
        const auto label="room interrupt phase/hold/ppu/X/tick/armed "+
            std::to_string(phase)+"/"+std::to_string(hold)+"/"+std::to_string(ppu_state)+"/"+
            std::to_string(incoming_x)+"/"+std::to_string(tick)+"/"+std::to_string(armed);
        compare_room_interrupt(*native,scene,incoming_x,label); ++compared;
    }
    for (unsigned ppu_state=4;ppu_state<=10;++ppu_state)
    for (unsigned incoming=0;incoming<256;++incoming) {
        auto native=room_interrupt_fixture(seed,3,0,static_cast<std::uint8_t>(ppu_state));
        native->memory[0x36]=6; native->memory[0x3F]=0xFF; native->memory[0x10D]=1;
        native->observed_x=static_cast<std::uint8_t>(~incoming); // Explicit context wins.
        SceneController scene;
        compare_room_interrupt(*native,scene,static_cast<std::uint8_t>(incoming),"armed PPU/X "+
            std::to_string(ppu_state)+"/"+std::to_string(incoming));
        expect(scene.room_palette().state().cpu_x_known &&
               scene.room_palette().state().cpu_x_after==incoming); ++compared;
    }
    for (const std::uint8_t phase : {3,4,5,6,7})
    for (const std::uint8_t hold : {0,1})
    for (unsigned held=0;held<256;++held) {
        auto native=room_interrupt_fixture(seed,phase,hold,7);
        native->use_controller_samples=true;
        for (unsigned bit=0;bit<8;++bit) {
            native->controller_samples[0][bit]=static_cast<std::uint8_t>((held >> bit) & 1);
            native->controller_samples[1][bit]=static_cast<std::uint8_t>((0xA5 >> bit) & 1);
        }
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"room interrupt late serial input"); ++compared;
    }
    for (const std::uint8_t phase : {3,5})
    for (const std::uint8_t hold : {0,1})
    for (unsigned tile=0;tile<256;++tile) {
        auto native=room_interrupt_fixture(seed,phase,hold,7);
        native->memory[0x3E]=0x80; native->memory[0x2007]=static_cast<std::uint8_t>(tile);
        if (phase==5) native->memory[0x10B]=0x80;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"room interrupt sampled tile"); ++compared;
    }
    for (const std::uint8_t phase : {3,4,5,6,7})
    for (const std::uint8_t countdown : {1,2,3,0xFF})
    for (const std::uint8_t incoming : {0,0xA7,0xFF}) {
        auto native=room_interrupt_fixture(seed,phase,0,7);
        native->memory[0x13A]=countdown; native->memory[0x13B]=0x40; native->memory[0x13C]=0x60;
        SceneController scene;
        compare_room_interrupt(*native,scene,incoming,"room interrupt overlay redirect"); ++compared;
    }
    // $EF19's lock gates the entire underwater routine, including firing.
    // Cover ammo borrowing, facing and both occupied/free projectile slots.
    for (const std::uint8_t hold : {0,1})
    for (const std::uint8_t held : {0,0x10,0x20,0x40,0x80})
    for (const std::uint8_t pose : {0,2,0x10,0x12})
    for (const std::uint8_t low_ammo : {0,1,0xFF})
    for (const std::uint8_t high_ammo : {0,1})
    for (const std::uint8_t shot_y : {0x20,0xF0})
    for (const std::uint8_t tick : {0,0x30}) {
        auto native=room_interrupt_fixture(seed,5,hold,7);
        native->memory[0x10B]=held; native->memory[0x10D]=1;
        native->memory[0x36]=pose; native->memory[0x3A]=low_ammo;
        native->memory[0x3B]=high_ammo; native->memory[0x10]=tick;
        native->memory[0x21C]=shot_y; native->memory[0x220]=shot_y;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"underwater fire/lock/ammo "+
            std::to_string(hold)+"/"+std::to_string(held)+"/"+std::to_string(pose)+"/"+
            std::to_string(low_ammo)+"/"+std::to_string(high_ammo)+"/"+
            std::to_string(shot_y)+"/"+std::to_string(tick)); ++compared;
    }
    for (const std::uint8_t phase : {3,4,5,6,7})
    for (const std::uint8_t health : {0,1,2,0x20})
    for (const std::uint8_t tick : {0,0x20,0xFF}) {
        auto native=room_interrupt_fixture(seed,phase,0,7);
        native->memory[0x38]=health; native->memory[0x10]=tick;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"room vitals phase/health/tick "+
            std::to_string(phase)+"/"+std::to_string(health)+"/"+std::to_string(tick)); ++compared;
    }
    for (std::uint8_t step=1;step<=8;++step) {
        auto native=room_interrupt_fixture(seed,7,0,7);
        native->memory[0x30]=step;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"phase seven step "+std::to_string(step)); ++compared;
    }
    for (const std::uint8_t step : {3,7})
    for (std::uint8_t selector=0;selector<=33;++selector) {
        auto native=room_interrupt_fixture(seed,7,0,7);
        native->memory[0x30]=step; native->memory[0x36]=selector*3;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"phase seven entry/selector "+
            std::to_string(step)+"/"+std::to_string(selector)); ++compared;
    }
    // Overlay redirect precedes retry lookup, so a pending retry is inert.
    for (const std::uint8_t countdown : {1,2,3}) {
        auto native=room_interrupt_fixture(seed,3,0,7);
        native->memory[0x13A]=countdown; native->memory[0x13E]=1;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"overlay bypasses retry"); ++compared;
    }
    for (const std::uint8_t phase : {3,4,5,6,7}) {
        auto native=room_interrupt_fixture(seed,phase,0,7);
        native->memory[0x3F]=0xFF; SceneController scene;
        std::uint8_t cpu_x=0xA7;
        for (unsigned frame=0;frame<8;++frame) {
            if (native->memory[0xFB]!=0 || native->memory[0x14]<3 || native->memory[0x14]>7) break;
            native->writes.clear();
            cpu_x=compare_room_interrupt(*native,scene,cpu_x,"consecutive room phase/frame "+
                std::to_string(phase)+"/"+std::to_string(frame)); ++compared;
        }
    }
    struct MappedInput final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {0x88,0x22,0x88}; }
    };
    {
        auto native=room_interrupt_fixture(seed,0x0C,0,0xFF);
        native->memory[0x28]=1; native->memory[0x29]=0x69;
        SceneController scene; NoGameplayCalls calls; MappedInput input;
        expect(scene.try_advance_room_interrupt(*native,calls,0xA7,&input)==0xA7);
        expect(input.samples==0 && calls.count==0 && native->controller_reads==0 &&
               native->hardware_reads==0 && native->mapped==0 && native->memory[0xFB]==2);
    }
    unsigned retries=0, nonterminating=0;
    for (unsigned variant=0;variant<16;++variant)
    for (unsigned death_room=0;death_room<256;++death_room) {
        // Independently bound the ROM's Y-offset cycle: X is never
        // decremented on a miss, so nonempty unmatched lists cannot return.
        const auto pointer=static_cast<std::uint16_t>(seed.memory[0xE712 + variant*2] |
            (seed.memory[0xE713 + variant*2] << 8));
        bool terminates=death_room>=0x50 || seed.memory[pointer]==0;
        for (unsigned offset=1;!terminates && offset<256;offset+=4)
            terminates=seed.memory[static_cast<std::uint16_t>(pointer+offset)]==death_room;
        if (!terminates) {
            auto native=room_interrupt_fixture(seed,3,7,0xFF);
            native->memory[0x13E]=1; native->memory[0x13F]=static_cast<std::uint8_t>(death_room);
            native->memory[0x100]=static_cast<std::uint8_t>(variant);
            const auto before=native->memory;
            SceneController scene; NoGameplayCalls calls; MappedInput input;
            expect(!scene.try_advance_room_interrupt(*native,calls,0xA7,&input));
            expect(native->memory==before && native->writes.empty() && calls.count==0 &&
                   input.samples==0 && native->hardware_reads==0 && native->controller_reads==0);
            ++nonterminating; continue;
        }
        for (const std::uint8_t pending : {0,0x77})
        for (const std::uint16_t ammo : {0,19,20,0x0100,0xFFFF}) {
            auto native=room_interrupt_fixture(seed,3,7,0xFF);
            native->memory[0x13E]=1; native->memory[0x13F]=static_cast<std::uint8_t>(death_room);
            native->memory[0x100]=static_cast<std::uint8_t>(variant);
            native->memory[0x29]=pending; native->memory[0x1B]=1;
            native->memory[0x3A]=static_cast<std::uint8_t>(ammo);
            native->memory[0x3B]=static_cast<std::uint8_t>(ammo >> 8);
            SceneController scene;
            compare_room_interrupt(*native,scene,0xA7,"retry variant/room/pending/ammo "+
                std::to_string(variant)+"/"+std::to_string(death_room)+"/"+
                std::to_string(pending)+"/"+std::to_string(ammo)); ++retries;
        }
    }
    for (const std::uint8_t phase : {0,1,2,3,7,8,0x13,0x20,0x30,0xFF})
    for (const std::uint8_t death_room : {1,0x69,0x50,0x78,0xFF})
    for (const std::uint8_t variant : {0,0x80}) {
        auto native=room_interrupt_fixture(seed,phase,7,0xFF);
        native->memory[0x13E]=0xFF; native->memory[0x13F]=death_room;
        native->memory[0x100]=variant;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"retry precedes phase dispatch/wrapped variant"); ++retries;
    }
    std::printf("Room retry ROM comparisons: %u; nonterminating variant/room pairs: %u\n",retries,nonterminating);
    for (unsigned invalid=0;invalid<11;++invalid) {
        auto native=room_interrupt_fixture(seed,3,0,7);
        if (invalid==0) native->memory[0xFB]=1;
        if (invalid==1) {
            native->memory[0x13E]=1; native->memory[0x100]=0xB4; native->memory[0x13F]=1;
        }
        if (invalid==2) native->memory[0x600]=0x60;
        if (invalid==3) {
            native->memory[0x301]=16;
            native->memory[0x310]=0xC1; native->memory[0x316]=1; // Unknown bank-six handler.
        }
        if (invalid==4) native->memory[0x421]=11;
        if (invalid==5) native->memory[0xCA89]=0;
        if (invalid==6) native->bank_six[0x10]=0;
        if (invalid==7) native->expose_prg_banks=false;
        if (invalid==8) native->unavailable_prg_address=0xA444;
        if (invalid==9) {
            auto changed=std::make_shared<std::array<std::uint8_t,16384>>(*native->bank_three);
            (*changed)[0x2C8 + 14]=0;
            native->bank_three=changed;
        }
        if (invalid==10) {
            native->memory[0x14]=0; native->memory[0x106]=3;
            native->memory[0x29]=0x58; // Actual parameter source is I/O, unlike room $4F.
        }
        const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls; MappedInput input;
        expect(!scene.try_advance_room_interrupt(*native,calls,0xA7,&input));
        expect(native->memory==before && native->writes.empty() && calls.count==0 && input.samples==0 &&
               native->controller_reads==0 && native->hardware_reads==0);
    }
    auto logical=room_interrupt_fixture(seed,3,0,7);
    SceneController logical_scene; NoGameplayCalls logical_calls; MappedInput logical_input;
    expect(logical_scene.try_advance_room_interrupt(*logical,logical_calls,0xA7,&logical_input).has_value());
    expect(logical_input.samples==1 && logical_calls.count==0 && logical->controller_reads==0 &&
           logical->memory[0x10B]==0x88 && logical->memory[0x10C]==0x22 && logical->memory[0x13A]==2);
    std::printf("Complete room interrupt ROM comparisons: %u; rejection checks: 11\n",compared);
}

void check_room_bank_six_results(const MemoryBus& seed) {
    unsigned frames=0, programs=0, snapshots=0, prefixes=0, rejects=0;
    for (const std::uint8_t phase : {3,4,5})
    for (unsigned fine=0;fine<256;++fine)
    for (const std::uint8_t held : {0,0x40,0x80,0xC0})
    for (const bool copied : {false,true}) {
        auto native=copied ? scene_program_fixture(seed,phase) : room_interrupt_fixture(seed,phase,1,7);
        native->memory[0x35]=1;
        native->memory[0x19]=static_cast<std::uint8_t>(fine);
        native->memory[0x10B]=held;
        SceneController scene;
        const auto label="bank-six scene phase/fine/held/copied "+std::to_string(phase)+"/"+
            std::to_string(fine)+"/"+std::to_string(held)+"/"+std::to_string(copied);
        if (copied) { compare_scene_program(*native,scene,0xA7,label); ++programs; }
        else { compare_room_interrupt(*native,scene,0xA7,label); ++frames; }
        if (held==0 && !copied) {
            SceneController restored; restored.restore(scene.snapshot());
            auto left=std::make_unique<MemoryBus>(), right=std::make_unique<MemoryBus>();
            scene.export_legacy_state(*left); restored.export_legacy_state(*right);
            expect(left->memory==right->memory); ++snapshots;
        }
    }
    const auto invalidate = [](MemoryBus& bus, unsigned reason) {
        if (reason==0) bus.bank_six[0x10]=0; // Changed required first JSR.
        if (reason==1) bus.bank_six[0x1D]=0; // Changed fixed return target.
        if (reason==2) {
            bus.memory[0x301]=1;
            bus.memory[0x310]=0x81; bus.memory[0x311]=0x80; bus.memory[0x312]=0x80;
            bus.memory[0x316]=1; // Keep the record out of resource collection/removal.
            // Actual type-one dispatch selects an unclassified address.
            bus.bank_six[0x2A5]=0; bus.bank_six[0x2A6]=0x20;
        }
    };
    struct Buttons final : InputSource {
        unsigned samples=0; InputFrame sample() override { ++samples; return {0x88,0x22,0x88}; }
    };
    for (const std::uint8_t phase : {3,4,5})
    for (unsigned reason=0;reason<3;++reason) {
        // A phase body has already performed its player/palette prefix when
        // the bank-six body declines. Compare that precise stopping point
        // with original instructions rather than asserting full atomicity.
        auto native=room_interrupt_fixture(seed,phase,1,7);
        native->observed_x=0xA7;
        invalidate(*native,reason);
        const std::array<std::uint8_t,5> entry{{0xA9,phase,0x4C,0x79,0xCA}};
        std::copy(entry.begin(),entry.end(),native->memory.begin()+0x680);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; scene.import_legacy_state(*native);
        NoGameplayCalls calls; Buttons input;
        const auto result=scene.advance_room_phase(*native,calls,&input);
        if (result!=RoomPhaseResult::Unsupported)
            throw std::runtime_error("bank-six rejection phase/reason/result "+std::to_string(phase)+"/"+
                std::to_string(reason)+"/"+std::to_string(static_cast<unsigned>(result)));
        run_rom(*reference,0x680,nullptr,nullptr,0xA7,nullptr,0x8010);
        compare(*native,*reference,"bank-six rejected phase prefix");
        expect(calls.count==0 && input.samples==0 && native->mapped==6 &&
            native->hardware_reads==reference->hardware_reads);
        ++prefixes;
        for (const bool copied : {false,true})
        for (const std::uint8_t incoming_x : {0,0xA7}) {
            auto atomic=copied ? scene_program_fixture(seed,phase) : room_interrupt_fixture(seed,phase,1,7);
            atomic->memory[0x35]=1;
            invalidate(*atomic,reason);
            const auto before=atomic->memory;
            SceneController retained;
            retained.restore(scene.snapshot());
            auto owner_before=std::make_unique<MemoryBus>(); retained.export_legacy_state(*owner_before);
            NoGameplayCalls rejected_calls; Buttons rejected_input;
            if (copied)
                expect(!retained.try_advance_scene_ram_program(*atomic,rejected_calls,incoming_x,&rejected_input));
            else
                expect(!retained.try_advance_room_interrupt(*atomic,rejected_calls,incoming_x,&rejected_input));
            auto owner_after=std::make_unique<MemoryBus>(); retained.export_legacy_state(*owner_after);
            expect(atomic->memory==before && atomic->writes.empty() &&
                atomic->mapped==(copied ? 5 : 0) && atomic->hardware_reads==0 &&
                atomic->controller_reads==0 && rejected_calls.count==0 && rejected_input.samples==0 &&
                owner_before->memory==owner_after->memory);
            ++rejects; ++snapshots;
        }
    }
    std::cout<<frames<<" room interrupt comparisons; "<<programs<<" copied scene programs; "
        <<prefixes<<" rejected phase prefixes; "<<rejects<<" atomic rejects; "
        <<snapshots<<" snapshots\n";
}

void check_room_transition_regions(const MemoryBus& seed) {
    unsigned compared=0;
    const auto scan = [&](unsigned room, std::uint8_t phase, std::uint8_t code,
        std::uint8_t pending, std::uint8_t latch, std::uint8_t held,
        std::uint8_t coarse, std::uint8_t fine, std::uint8_t x, std::uint8_t y) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=0;
        for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
        native->memory[0x17]=static_cast<std::uint8_t>(room); native->memory[0x14]=phase;
        native->memory[0x13]=code; native->memory[0x29]=pending; native->memory[0x1B]=latch;
        native->memory[0x10B]=held; native->memory[0x18]=coarse; native->memory[0x19]=fine;
        native->memory[0x238]=y; native->memory[0x23B]=x;
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        rooms.scan_transition_event(*native,phase,code,{y,0,0,x},held);
        run_rom(*reference,0xE089);
        compare(*native,*reference,"room transition room/phase/code/pending/latch/held/coarse/fine/x/y "+
            std::to_string(room)+"/"+std::to_string(phase)+"/"+std::to_string(code)+"/"+
            std::to_string(pending)+"/"+std::to_string(latch)+"/"+std::to_string(held)+"/"+
            std::to_string(coarse)+"/"+std::to_string(fine)+"/"+std::to_string(x)+"/"+std::to_string(y)); ++compared;
    };
    for (unsigned room=0;room<79;++room) {
        const auto list=static_cast<std::uint16_t>(seed.memory[0xE192+room*2] |
            (seed.memory[0xE193+room*2] << 8));
        const unsigned count=seed.memory[list];
        for (unsigned entry=0;entry<count;++entry) {
            const unsigned record=list+1+6*entry;
            const auto left=seed.memory[record];
            const auto right=static_cast<std::uint8_t>(left+(seed.memory[record+2] & 15));
            const auto top=static_cast<std::uint8_t>(seed.memory[record+1] << 4);
            const auto bottom=static_cast<std::uint8_t>(top+(seed.memory[record+2] & 0xF0));
            for (const auto column : {static_cast<std::uint8_t>(left-1),left,right,static_cast<std::uint8_t>(right+1)})
            for (const auto y : {static_cast<std::uint8_t>(top-1),top,bottom,static_cast<std::uint8_t>(bottom+1)})
            for (const std::uint8_t phase : {3,5,7})
            for (const std::uint8_t code : {0,2})
            for (const std::uint8_t pending : {0,0x55,0x78})
            for (const std::uint8_t latch : {0,1})
            for (const std::uint8_t held : {0,0x10})
                scan(room,phase,code,pending,latch,held,column>>4,static_cast<std::uint8_t>(column<<4),0,y);
        }
        for (const std::uint8_t coarse : {0,1,15,0xFF})
        for (const std::uint8_t fine : {0,0xFF})
        for (const std::uint8_t x : {1,0xFF})
            scan(room,3,0,0x55,0,0x10,coarse,fine,x,0x80);
    }
    std::printf("Room transition region ROM comparisons: %u\n",compared);
}

void compare_bank_six_object(MemoryBus& native, std::uint8_t type,
                            std::uint8_t incoming_x, const std::string& label) {
    const auto handler=static_cast<std::uint16_t>(native.bank_six[0x2A3+type*2] |
        (native.bank_six[0x2A4+type*2] << 8));
    auto reference=std::make_unique<MemoryBus>(native);
    RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
    actions.import_legacy_state(native); sprites.import_legacy_state(native); audio.import_legacy_state(native);
    const auto before = native.memory;
    unsigned unsafe_metadata = 0, unsafe_stream = 0;
    std::uint8_t expected_x=0;
    run_rom(*reference,handler,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,
        false,false,false,200000,false,nullptr,&unsafe_metadata,&unsafe_stream);
    const bool supported = actions.advance_bank_six_dispatched_object(native,sprites,audio,
        BankSixObjectDispatch{0,type,handler},native.memory[0x18],native.memory[0x19],
        native.memory[0x14],native.memory[0x10],incoming_x);
    if (unsafe_metadata || unsafe_stream) {
        if (supported) throw std::runtime_error(label + " accepted unsafe source");
        expect(native.memory == before && native.writes.empty() && native.hardware_reads == 0);
        return;
    }
    if (!supported) throw std::runtime_error(label + " declined finite handler");
    compare(native,*reference,label);
    if (actions.state().cpu_x_after_object!=expected_x)
        throw std::runtime_error(label+" outgoing X "+
            std::to_string(actions.state().cpu_x_after_object.value_or(0))+"/"+std::to_string(expected_x));
    RoomCodeZeroActionManager resumed; resumed.restore(actions.state());
    expect(resumed.state().cpu_x_after_object==expected_x);
}

void check_bank_six_object_registers(const MemoryBus& seed) {
    unsigned compared=0;
    for (unsigned type=0;type<40;++type) {
        const auto handler=static_cast<std::uint16_t>(seed.bank_six[0x2A3+type*2] |
            (seed.bank_six[0x2A4+type*2] << 8));
        if (handler==0xFFFF) continue;
        for (const std::uint8_t count : {1,5,15})
        for (const std::uint8_t flags : {0,0x40,0x80,0xC0})
        for (const std::uint8_t wait : {0,1,9,0x1A})
        for (const std::uint8_t direction : {0,0x10,0x40,0x80})
        for (const std::uint8_t tick : {0,1,0x0D})
        for (const std::uint8_t rng : {0,0x1F}) {
            auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
            for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
            native->memory[0]=0x10; native->memory[1]=3;
            native->memory[0x14]=3; native->memory[0x17]=1;
            native->memory[0x19]=0x20; native->memory[0x10]=tick;
            native->memory[0x108]=rng; native->memory[0x301]=count;
            native->memory[0x23B]=0x50; native->memory[0x238]=0x80;
            for (unsigned slot=0;slot<count;++slot) {
                native->memory[0x310+slot*16]=0xF0; native->memory[0x316+slot*16]=1;
            }
            native->memory[0x310]=static_cast<std::uint8_t>(flags | type);
            native->memory[0x311]=0x80; native->memory[0x312]=0x60;
            native->memory[0x314]=1; native->memory[0x318]=wait;
            native->memory[0x319]=direction; native->memory[0x31A]=0x80; native->memory[0x31B]=0x80;
            const auto label="bank-six handler type/count/flags/wait/direction/tick/rng "+
                std::to_string(type)+"/"+std::to_string(count)+"/"+std::to_string(flags)+"/"+
                std::to_string(wait)+"/"+std::to_string(direction)+"/"+std::to_string(tick)+"/"+std::to_string(rng);
            compare_bank_six_object(*native,static_cast<std::uint8_t>(type),0xA7,label);
            ++compared;
        }
    }
    std::printf("Bank-six direct handler/register ROM comparisons: %u\n",compared);
}

void check_bank_six_register_branches(const MemoryBus& seed) {
    unsigned compared=0;
    for (unsigned type=0;type<40;++type) {
        if (seed.bank_six[0x2A3+type*2]==0xFF && seed.bank_six[0x2A4+type*2]==0xFF) continue;
        for (unsigned scenario=0;scenario<9;++scenario)
        for (const std::uint8_t count : {1,5,9,15})
        for (const std::uint8_t tick : {0,1,0x0D,0x3F})
        for (unsigned rng=0;rng<32;++rng) {
            auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
            for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
            native->memory[0]=0x10; native->memory[1]=3; native->memory[0x14]=3;
            native->memory[0x17]=1; native->memory[0x19]=0x20; native->memory[0x10]=tick;
            native->memory[0x108]=static_cast<std::uint8_t>(rng); native->memory[0x301]=count;
            native->memory[0x23B]=0x50; native->memory[0x238]=0x80;
            for (unsigned slot=0;slot<count;++slot) {
                native->memory[0x310+slot*16]=0xF0; native->memory[0x316+slot*16]=1;
            }
            native->memory[0x310]=static_cast<std::uint8_t>(0xC0 | type);
            native->memory[0x311]=0x80; native->memory[0x312]=0x60;
            native->memory[0x314]=1; native->memory[0x318]=1;
            native->memory[0x31A]=0x80; native->memory[0x31B]=0x80;
            if (scenario==1) native->memory[0x318]=0;
            if (scenario>=2 && scenario<=5) {
                constexpr std::uint8_t cursors[]{4,4,6,8}, waits[]{0x28,0x24,0x18,0x38};
                native->memory[0x31E]=cursors[scenario-2]; native->memory[0x318]=waits[scenario-2];
                native->memory[0x319]=scenario==2 ? 0x60 : 0x70;
            }
            if (scenario==6) { native->memory[0x23B]=0x22; native->memory[0x318]=5; }
            if (scenario==7) { native->memory[0x316]=4; native->memory[0x31D]=10; }
            if (scenario==8) native->memory[0x319]=1;
            const auto label="bank-six register branch type/scenario/count/tick/rng "+
                std::to_string(type)+"/"+std::to_string(scenario)+"/"+std::to_string(count)+"/"+
                std::to_string(tick)+"/"+std::to_string(rng);
            compare_bank_six_object(*native,static_cast<std::uint8_t>(type),
                static_cast<std::uint8_t>(rng*7),label);
            ++compared;
        }
    }
    std::printf("Bank-six branch/register ROM comparisons: %u\n",compared);
}

void check_bank_six_register_chains(const MemoryBus& seed) {
    unsigned compared=0, rejected=0;
    for (unsigned type=0;type<40;++type) {
        if (seed.bank_six[0x2A3+type*2]==0xFF && seed.bank_six[0x2A4+type*2]==0xFF) continue;
        for (const std::uint8_t count : {3,5,9,15})
        for (const bool target_thirty_one : {false,true})
        for (unsigned scenario=0;scenario<3;++scenario)
        for (const std::uint8_t tick : {0,1,0x0D})
        for (const std::uint8_t rng : {0,8,0x1F}) {
            auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
            for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
            native->memory[0xFB]=6; native->memory[0x14]=3; native->memory[0x17]=1;
            native->memory[0x19]=7; native->memory[0x10]=tick;
            native->memory[0x108]=rng; native->memory[0x301]=count;
            native->memory[0x23B]=0x3B; native->memory[0x238]=0x80;
            for (unsigned slot=0;slot<count;++slot) {
                native->memory[0x310+16*slot]=0xF0; native->memory[0x316+16*slot]=1;
            }
            native->memory[0x310]=static_cast<std::uint8_t>(0xC0 | type);
            native->memory[0x314]=1; native->memory[0x318]=1;
            native->memory[0x31A]=0x80; native->memory[0x31B]=0x80;
            if (scenario==1) native->memory[0x319]=1; // Hidden source may compact the list.
            if (scenario==2) {
                native->memory[0x319]=0x70;
                // Only the firing families use frame four here. A one-frame
                // fixed script (for example type $27) must retain cursor zero.
                if (type==6 || type==11) {
                    native->memory[0x31E]=4; native->memory[0x318]=0x24;
                }
            }
            native->memory[0x320]=target_thirty_one ? 0xDF : 0xD8;
            native->memory[0x324]=1; native->memory[0x328]=0;
            native->memory[0x329]=target_thirty_one ? 0 : 0x80;
            native->memory[0x32A]=0x80; native->memory[0x32B]=0xC0;
            native->memory[0x32E]=target_thirty_one ? 13 : 0;
            auto reference=std::make_unique<MemoryBus>(*native);
            RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
            actions.import_legacy_state(*native); sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
            BankSixFrameContext frame{0,1,0,7,0x3B,3,tick,0};
            const auto label="bank-six register chain type/count/target/scenario/tick/rng "+
                std::to_string(type)+"/"+std::to_string(count)+"/"+std::to_string(target_thirty_one)+"/"+
                std::to_string(scenario)+"/"+std::to_string(tick)+"/"+std::to_string(rng);
            const auto before = native->memory;
            unsigned unsafe_metadata = 0, unsafe_stream = 0;
            run_rom(*reference,0x8010,nullptr,nullptr,0xA7,nullptr,0xC0E0,
                nullptr,false,false,false,200000,false,nullptr,&unsafe_metadata,&unsafe_stream);
            const bool supported = actions.try_advance_bank_six_body(*native,sprites,audio,frame);
            if (unsafe_metadata || unsafe_stream) {
                if (supported) throw std::runtime_error(label+" unsafe metadata accepted");
                expect(native->memory==before && native->writes.empty() && native->hardware_reads==0);
                ++rejected; continue;
            }
            if (!supported) throw std::runtime_error(label+" finite transaction rejected");
            compare(*native,*reference,label); ++compared;
        }
    }
    std::printf("Bank-six complete register-chain ROM comparisons: %u; unsafe rejections: %u\n",compared,rejected);
}

void check_bank_six_mask_to_sound_register(const MemoryBus& seed) {
    unsigned compared=0;
    for (unsigned variant_width=0;variant_width<8;++variant_width)
    for (unsigned interval_width=0;interval_width<4;++interval_width)
    for (unsigned tick=0;tick<256;++tick) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
        for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
        // Controlled script-data variation, with the shipped instruction
        // stream unchanged: exercise both mask loops before reverse AI sound.
        native->bank_six[0x1D78]=static_cast<std::uint8_t>(0x3F | (interval_width << 6));
        native->bank_six[0x1D79]=static_cast<std::uint8_t>(variant_width << 5);
        native->memory[0xFB]=6; native->memory[0x14]=3; native->memory[0x17]=1;
        native->memory[0x19]=7; native->memory[0x10]=static_cast<std::uint8_t>(tick);
        native->memory[0x301]=1; native->memory[0x310]=0xD8;
        native->memory[0x314]=1; native->memory[0x316]=1; native->memory[0x318]=1;
        native->memory[0x319]=0x80; native->memory[0x31A]=0x80; native->memory[0x31B]=0xC0;
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        actions.import_legacy_state(*native); sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        BankSixFrameContext frame{0,1,0,7,0,3,static_cast<std::uint8_t>(tick),0};
        expect(actions.try_advance_bank_six_body(*native,sprites,audio,frame));
        run_rom(*reference,0x8010,nullptr,nullptr,0xA7,nullptr,0xC0E0);
        compare(*native,*reference,"bank-six script mask to sound X");
        expect(native->memory[0x118]==((variant_width || interval_width) ? 0 : 1));
        expect(native->memory[0x6E1]==0x10); ++compared;
    }
    std::printf("Bank-six controlled mask/sound ROM comparisons: %u\n",compared);
}

void check_bank_six_allocation_and_spawn_cursors(const MemoryBus& seed) {
    unsigned allocations=0, cursors=0;
    for (const std::uint8_t count : {0,1,2,7,15})
    for (const std::uint8_t render_class : {0,1,2,3,4})
    for (const std::uint8_t flags : {0,1,0x1F,0x20,0x80,0xFF})
    for (const std::uint8_t rotor : {0,1,14,0xFF})
    for (const std::uint8_t type : {0x52,0xD2}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
        for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
        native->memory[0x300]=render_class; native->memory[0x301]=count;
        native->memory[0x303]=rotor;
        for (unsigned slot=0;slot<15;++slot) {
            native->memory[0x310+16*slot]=type;
            native->memory[0x313+16*slot]=0xA5;
            native->memory[0x314+16*slot]=flags;
        }
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; actions.import_legacy_state(*native);
        const auto x=actions.allocate_bank_six_object_oam(*native,render_class);
        std::uint8_t expected_x=0;
        run_rom(*reference,0x81E3,nullptr,&expected_x,0xA7,nullptr,0x8264);
        compare(*native,*reference,"bank-six OAM allocation prefix"); expect(x==expected_x);
        ++allocations;
    }
    for (const std::uint8_t room : {1,2,9,0x0A})
    for (const std::uint8_t coarse : {0,1,7,15})
    for (unsigned fine=0;fine<256;++fine) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
        native->memory[0x17]=room; native->memory[0x18]=coarse;
        native->memory[0x19]=static_cast<std::uint8_t>(fine);
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; actions.import_legacy_state(*native);
        actions.refresh_bank_six_spawn_cursors(*native,room,coarse,static_cast<std::uint8_t>(fine));
        run_rom(*reference,0x80D8);
        compare(*native,*reference,"bank-six spawn cursor scan"); ++cursors;
    }
    std::printf("Bank-six allocation/cursor ROM comparisons: %u / %u\n",allocations,cursors);
}

void check_bank_six_spawn_tail(const MemoryBus& seed) {
    unsigned compared=0;
    for (unsigned type=0;type<64;++type)
    for (const unsigned slot : {0,1,8,14}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
        const auto record=0x310+slot*16;
        native->memory[0x0A]=static_cast<std::uint8_t>(record);
        native->memory[0x0B]=3;
        native->memory[record]=static_cast<std::uint8_t>(0xC0 | type);
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; actions.import_legacy_state(*native);
        actions.finish_bank_six_spawn(*native); run_rom(*reference,0x81AA);
        compare(*native,*reference,"bank-six spawn completion tail");
        expect(actions.state().object_damage_bytes[slot]==native->memory[record+6]);
        ++compared;
    }
    std::printf("Bank-six spawn-tail ROM comparisons: %u\n",compared);
}

void check_bank_six_transactions(const MemoryBus& seed) {
    const auto prepare = [&](unsigned count, bool retiring_script) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=6;
        for (unsigned a=0;a<0x800;++a) bus->memory[a]=0;
        bus->memory[0xFB]=6; bus->memory[0x14]=3; bus->memory[0x300]=0;
        bus->memory[0x17]=1; bus->memory[0x19]=7;
        bus->memory[0x301]=static_cast<std::uint8_t>(count);
        for (unsigned slot=0;slot<count;++slot) {
            const unsigned record=0x310+16*slot;
            bus->memory[record]=0x52; bus->memory[record+4]=1; bus->memory[record+6]=1;
            bus->memory[record+8]=1; bus->memory[record+10]=0x80; bus->memory[record+11]=0x80;
        }
        bus->memory[0x310]=retiring_script ? 0xD0 : 0x12;
        if (retiring_script) bus->memory[0x319]=1;
        bus->memory[0x320]=0xD8; bus->memory[0x328]=0;
        bus->memory[0x329]=0x80; bus->memory[0x32B]=0xC0;
        return bus;
    };
    unsigned compared=0, previously_rejected=0;
    for (const unsigned count : {3,4,9,15})
    for (const bool retiring_script : {false,true})
    for (const std::uint8_t fine : {1,2,7,14})
    for (const std::uint8_t tick : {0,1,0x0D,0xFF})
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        auto native=prepare(count,retiring_script);
        native->memory[0x19]=fine; native->memory[0x10]=tick; native->memory[0x108]=rng;
        BankSixFrameContext frame{0,1,0,fine,0,3,tick,0};
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        actions.import_legacy_state(*native); sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        previously_rejected+=!actions.supports_native_bank_six_objects(*native,tick,&frame,&sprites);
        if (!actions.try_advance_bank_six_body(*native,sprites,audio,frame))
            throw std::runtime_error("bank-six transaction declined count/script/fine "+std::to_string(count)+"/"+
                std::to_string(retiring_script)+"/"+std::to_string(fine));
        run_rom(*reference,0x8010,nullptr,nullptr,0xA7,nullptr,0xC0E0);
        compare(*native,*reference,"bank-six retirement/inherited-X transaction");
        expect(native->memory[0x118]==0 && native->memory[0x6E1]==0x10);
        auto exported=std::make_unique<MemoryBus>(); RoomCodeZeroActionManager resumed;
        resumed.restore(actions.state()); resumed.export_legacy_state(*exported);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native->memory[a]);
        expect(resumed.state().object_dispatch_pointer_low==native->memory[0] &&
               exported->memory[0x301]==native->memory[0x301]);
        ++compared;
    }
    for (unsigned invalid=0;invalid<4;++invalid) {
        auto native=prepare(3,false);
        if (invalid==0) native->bank_six[0x10]=0;
        if (invalid==1) { native->memory[0x301]=16; native->memory[0x310]=0xC1; } // Unknown first handler, not a count rejection.
        if (invalid==2) native->memory[0x320]=0xC1; // Non-ROM object target $FFFF after removal.
        if (invalid==3) {
            native->memory[0x310]=0x52; // Preserve list and force a bad projected template.
            native->bank_six[0x2824]=0; native->bank_six[0x2825]=0x20;
        }
        const auto before=native->memory;
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        actions.import_legacy_state(*native); sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        BankSixFrameContext frame{0,1,0,7,0,3,0,0};
        expect(!actions.try_advance_bank_six_body(*native,sprites,audio,frame));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0);
    }
    expect(previously_rejected!=0);
    std::printf("Bank-six transaction ROM frames: %u; previously rejected: %u\n",compared,previously_rejected);
}

void check_bank_six_spawn_targets(const MemoryBus& seed) {
    std::set<std::uint16_t> targets;
    for (unsigned slot=0;slot<41;++slot) {
        const auto target=static_cast<std::uint16_t>(seed.bank_six[0x158+2*slot] | (seed.bank_six[0x159+2*slot]<<8));
        if (target!=0xFFFF) targets.insert(target);
    }
    expect(targets.size()==22);
    unsigned prefixes=0, bodies=0, frames=0, unknown=0, rejected_frames=0, no_audio=0, missing_audio=0;
    const auto fixture = [&](std::uint8_t raw, std::uint16_t target, unsigned profile) {
        constexpr std::uint8_t counts[]{0,0,5,6,7,8,1,2};
        constexpr std::uint8_t coarse[]{0,0,0xFF,0xFF,7,9,1,0};
        constexpr std::uint8_t fine[]{0,0xF0,0,0xF0,0x10,0x80,0,0xF0};
        constexpr std::uint8_t held[]{0x40,0x80,0xC0,0,0x40,0x80,0,0x40};
        auto bus=room_interrupt_fixture(seed,3,0,fine[profile]);
        bus->mapped=6; bus->memory[0xFB]=6; bus->memory[0x17]=1;
        bus->memory[0x18]=coarse[profile]; bus->memory[0x19]=fine[profile];
        bus->memory[0x10]=static_cast<std::uint8_t>(profile);
        bus->memory[0x10B]=held[profile];
        bus->memory[0x14]=(profile==3 || profile==6) ? 4 : 3;
        bus->memory[0x23B]=(profile==3 || profile==6) ? 0x60 : 0x78;
        bus->memory[0x238]=static_cast<std::uint8_t>(profile*37);
        bus->memory[0x108]=profile==3 ? 0xFF : profile==7 ? 0x1F : 0;
        bus->memory[0x138]=profile==7 ? 1 : 0;
        bus->memory[0x301]=counts[profile];
        for (unsigned slot=0;slot<counts[profile];++slot) {
            bus->memory[0x310+16*slot]=0xF0; bus->memory[0x316+16*slot]=1;
            bus->memory[0x317+16*slot]=static_cast<std::uint8_t>(0xA0+slot);
            bus->memory[0x318+16*slot]=2;
        }
        const bool right=(held[profile]&0xC0)!=0x40;
        bus->memory[0x102]=4; bus->memory[0x103]=4;
        bus->bank_six[0x3502]=0; bus->bank_six[0x3503]=0x60;
        bus->memory[0x6004]=raw;
        bus->memory[0x6005]=static_cast<std::uint8_t>(((coarse[profile]+(right ? 1 : 0))<<4) | (fine[profile]>>4));
        bus->memory[0x6006]=static_cast<std::uint8_t>(0x20+profile*29);
        bus->memory[0x6007]=profile==0 ? 0 : profile==6 ? 0x55 : 1;
        const auto offset=0x158+static_cast<std::uint8_t>(raw<<1);
        bus->bank_six[offset]=static_cast<std::uint8_t>(target);
        bus->bank_six[offset+1]=static_cast<std::uint8_t>(target>>8);
        return bus;
    };
    const auto prepare = [&](MemoryBus& bus, RoomCodeZeroActionManager& actions) {
        actions.import_legacy_state(bus);
        const auto spawn=actions.prepare_bank_six_spawn(bus,1,bus.memory[0x18],bus.memory[0x19],
            bus.memory[0x23B],bus.memory[0x14],bus.memory[0x10B]);
        expect(spawn.has_value()); return *spawn;
    };
    // Initializer control flow never executes $81AA-$8257. Thus all raw
    // byte-indexed words may be varied here, even where they overlap the
    // later completion/allocation code. Stop before completion at $8154.
    for (unsigned raw=0;raw<256;++raw)
    for (const auto target : targets)
    for (unsigned profile=0;profile<8;++profile) {
        auto native=fixture(static_cast<std::uint8_t>(raw),target,profile);
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        const auto spawn=prepare(*native,actions);
        expect(actions.initialize_bank_six_spawn(*native,sprites,spawn,native->memory[0x18],
            native->memory[0x19],native->memory[0x10B],&audio,native->memory[0x10]));
        run_rom(*reference,0x801F,nullptr,nullptr,0xA7,nullptr,0x8154);
        const auto label="spawn target/raw/profile "+std::to_string(target)+"/"+std::to_string(raw)+"/"+std::to_string(profile);
        compare(*native,*reference,label);
        expect(native->hardware_reads==reference->hardware_reads); ++prefixes;
        auto exported=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager restored_actions; restored_actions.restore(actions.state());
        SpriteMotionManager restored_sprites; restored_sprites.restore(sprites.snapshot());
        AudioSequenceManager restored_audio; restored_audio.restore(audio.snapshot());
        restored_actions.export_legacy_state(*exported);
        restored_sprites.export_legacy_state(*exported);
        restored_audio.export_legacy_state(*exported);
        expect(exported->memory==native->memory);
    }
    // Complete bodies execute the allocation/completion instructions, so
    // reassignment is confined to the real 41 data words and their aliases.
    for (unsigned slot=0;slot<41;++slot)
    for (const unsigned alias : {0u,0x80u})
    for (const auto target : targets)
    for (unsigned profile=0;profile<8;++profile) {
        auto native=fixture(static_cast<std::uint8_t>(slot+alias),target,profile);
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        actions.import_legacy_state(*native); sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        BankSixFrameContext context{0,1,native->memory[0x18],native->memory[0x19],native->memory[0x23B],
            native->memory[0x14],native->memory[0x10],native->memory[0x10B]};
        if (!actions.try_advance_bank_six_body(*native,sprites,audio,context))
            throw std::runtime_error("spawn body rejected slot/target/profile "+std::to_string(slot)+"/"+
                std::to_string(target)+"/"+std::to_string(profile));
        run_rom(*reference,0x8010,nullptr,nullptr,0xA7,nullptr,0xC0E0);
        compare(*native,*reference,"spawn target complete body"); ++bodies;
    }
    for (const std::uint8_t raw : {0,1,31,40,0x80,0x9F})
    for (const auto target : targets)
    for (const unsigned profile : {0u,1u,3u,4u,5u,7u}) {
        auto native=fixture(raw,target,profile);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        const auto result=scene.try_advance_interrupt(*native,calls,0xA7);
        if (!result) throw std::runtime_error("spawn NMI rejected raw/target/profile "+std::to_string(raw)+"/"+
            std::to_string(target)+"/"+std::to_string(profile));
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC081,nullptr,&expected_x,0xA7,nullptr,0,nullptr,false,false,false,200000,true);
        compare(*native,*reference,"spawn target full NMI");
        expect(calls.count==0 && result->cpu_x==expected_x && native->hardware_reads==reference->hardware_reads); ++frames;
    }
    // The original sound-call store is the dependency witness. Do not
    // require an audio service on gated paths that never queue a command.
    for (const auto target : targets)
    for (unsigned profile=0;profile<8;++profile) {
        auto native=fixture(0,target,profile);
        auto reference=std::make_unique<MemoryBus>(*native);
        run_rom(*reference,0x801F,nullptr,nullptr,0xA7,nullptr,0x8154);
        const bool queues=std::any_of(reference->writes.begin(),reference->writes.end(),
            [](const auto& write) { return write.first==0x118; });
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites;
        sprites.import_legacy_state(*native); const auto spawn=prepare(*native,actions);
        const auto before=native->memory; const auto writes=native->writes;
        const bool accepted=actions.initialize_bank_six_spawn(*native,sprites,spawn,native->memory[0x18],
            native->memory[0x19],native->memory[0x10B],nullptr,native->memory[0x10]);
        expect(accepted!=queues);
        if (accepted) { compare(*native,*reference,"spawn without unused audio dependency"); ++no_audio; }
        else { expect(native->memory==before && native->writes==writes); ++missing_audio; }
    }
    for (unsigned address=0;address<65536;++address) {
        if (targets.count(static_cast<std::uint16_t>(address))!=0) continue;
        auto native=fixture(0,static_cast<std::uint16_t>(address),0);
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        const auto spawn=prepare(*native,actions); const auto before=native->memory; const auto writes=native->writes;
        expect(!actions.initialize_bank_six_spawn(*native,sprites,spawn,0,0,0x40,&audio,0));
        expect(native->memory==before && native->writes==writes); ++unknown;
    }
    for (const std::uint8_t raw : {0,31,0x80,0x9F})
    for (const std::uint16_t target : {0,0x2000,0x8117,0x83A9,0xC22C,0xFFFF}) {
        auto native=fixture(raw,target,0); const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*native,calls,0xA7));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0); ++rejected_frames;
    }
    std::cout << prefixes << " spawn target prefixes; " << bodies << " complete bodies; " << frames <<
        " full NMIs; " << no_audio << " unused-audio admissions; " << missing_audio <<
        " required-audio rejects; " << unknown << " unknown initializer words; " << rejected_frames << " atomic unknown NMIs\n";
}

void check_bank_six_aligned_spawning(const MemoryBus& seed) {
    unsigned compared=0, spawned=0;
    for (const std::uint8_t coarse : {0,1,2,3})
    for (const std::uint8_t fine : {0,0x10,0x20,0x40,0x80,0xF0})
    for (const std::uint8_t phase : {3,4,5})
    for (const std::uint8_t held : {0,0x40,0x80,0xC0})
    for (const std::uint8_t rng : {0,0x1F}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=6;
        for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
        native->memory[0xFB]=6; native->memory[0x14]=phase;
        native->memory[0x17]=1; native->memory[0x18]=coarse; native->memory[0x19]=fine;
        native->memory[0x108]=rng; native->memory[0x10B]=held;
        native->memory[0x23B]=0x78;
        // Establish actual ROM cursors independently, then compare the full
        // resource/allocation/dispatch/render/spawn body against the ROM.
        run_rom(*native,0x80D8); native->writes.clear();
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        actions.import_legacy_state(*native); sprites.import_legacy_state(*native); audio.import_legacy_state(*native);
        BankSixFrameContext frame{0,1,coarse,fine,0x78,phase,0,held};
        if (!actions.try_advance_bank_six_body(*native,sprites,audio,frame))
            throw std::runtime_error("bank-six aligned spawn rejected coarse/fine "+
                std::to_string(coarse)+"/"+std::to_string(fine));
        run_rom(*reference,0x8010,nullptr,nullptr,0xA7,nullptr,0xC0E0);
        compare(*native,*reference,"bank-six aligned spawn coarse/fine/phase/held/rng "+
            std::to_string(coarse)+"/"+std::to_string(fine)+"/"+std::to_string(phase)+"/"+
            std::to_string(held)+"/"+std::to_string(rng));
        spawned+=native->memory[0x301]!=0; ++compared;
    }
    expect(spawned!=0);
    std::printf("Bank-six aligned spawn ROM frames: %u; spawned: %u\n",compared,spawned);
}

void check_bank_two_live_interrupts(const MemoryBus& seed) {
    const auto prepare = [&](std::uint8_t room, std::uint8_t rng) {
        auto bus=std::make_unique<MemoryBus>(seed);
        for (unsigned a=0;a<0x800;++a) bus->memory[a]=0;
        bus->mapped=2; bus->memory[0xFB]=2; bus->memory[0x14]=0x10;
        bus->memory[0x17]=room; bus->memory[0x108]=rng;
        bus->memory[0x38]=0xC8; bus->memory[0x3A]=0x90; bus->memory[0x3B]=1;
        SceneController setup; NoGameplayCalls calls;
        for (unsigned frame=0;bus->memory[0x14]!=0x13;++frame) {
            expect(frame<32 && setup.try_advance_bank_two_interrupt(*bus,calls));
        }
        expect(calls.count==0 && bus->mapped==2);
        bus->writes.clear(); bus->hardware_reads=bus->controller_reads=0;
        bus->sprite_waits=bus->elapsed_cycles=0;
        return bus;
    };
    unsigned compared_frames=0, raster_frames=0, returned_frames=0, failed_frames=0;
    const auto compare_frame = [&](MemoryBus& native, MemoryBus& reference, SceneController& scene,
                                   const std::string& label) {
        NoGameplayCalls calls;
        const auto waits_before=native.sprite_waits;
        const auto clock_before=native.memory[0x10];
        if (!scene.try_advance_bank_two_interrupt(native,calls))
            throw std::runtime_error("live interrupt rejected "+label);
        std::uint8_t expected_x=0; run_rom(reference,0x8010,nullptr,&expected_x,0xA7);
        compare(native,reference,"live interrupt "+label);
        expect(calls.count==0 && native.hardware_reads==reference.hardware_reads);
        expect(scene.pan_zoom().state().cpu_x_known && scene.pan_zoom().state().cpu_x_after_interrupt==expected_x);
        ++compared_frames;
        if (native.memory[0xFB]==0) ++returned_frames;
        else if (native.sprite_waits==waits_before) ++failed_frames;
        else ++raster_frames;
        expect(native.memory[0x10]==static_cast<std::uint8_t>(clock_before+(native.sprite_waits!=waits_before)));
        if (native.memory[0xFB]==2 && native.memory[0x14]==0x13) {
            auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
            resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
            for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
            for (unsigned a=0x140;a<0x160;++a) expect(exported->memory[a]==native.memory[a]);
            for (unsigned a=0x200;a<0x400;++a) {
                if (a>=0x306 && a<0x310) continue;
                expect(exported->memory[a]==native.memory[a]);
            }
            for (const unsigned a : {0x10,0x11,0x12,0x15,0x18,0x19,0x1A,0xFC,0x495,0x496,0x497,0x10B,0x10C,0x10D})
                expect(exported->memory[a]==native.memory[a]);
        }
    };
    for (unsigned room=0x50;room<=0x69;++room)
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        auto native=prepare(static_cast<std::uint8_t>(room),rng);
        native->use_controller_samples=true;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        for (unsigned tick=0;tick<256;++tick) {
            native->writes.clear(); reference->writes.clear();
            const std::uint8_t direction[]={0,0x80,0x40,0x10,0x20,0xC0,0x90,0x60};
            const auto held=static_cast<std::uint8_t>(direction[(tick/32)%8] | ((tick%8)==0 ? 1 : 0));
            for (unsigned bit=0;bit<8;++bit) {
                native->controller_samples[0][bit]=reference->controller_samples[0][bit]=(held>>bit)&1;
                native->controller_samples[1][bit]=reference->controller_samples[1][bit]=0;
            }
            if ((native->memory[0x10D] & 1)!=0) {
                for (unsigned slot=0;slot<native->memory[0x301];++slot) {
                    const unsigned record=0x310+16*slot;
                    const auto type=native->memory[record], action=native->memory[record+7];
                    const auto kind=type & 0x1F;
                    if ((type & 0xC0)!=0xC0 || native->memory[record+6]==0 ||
                        (kind==0x17 && action==0) || (kind==0x11 && (native->memory[0x4AA] & 0x80)==0) ||
                        (kind==0x12 && action!=4)) continue;
                    native->memory[0x238]=reference->memory[0x238]=static_cast<std::uint8_t>(native->memory[record+1]-2);
                    native->memory[0x23B]=reference->memory[0x23B]=static_cast<std::uint8_t>(native->memory[record+2]-2);
                    break;
                }
            }
            compare_frame(*native,*reference,scene,std::to_string(room)+"/"+std::to_string(rng)+"/"+std::to_string(tick));
            if (native->memory[0xFB]!=2 || native->memory[0x14]!=0x13) break;
        }
    }
    // Force each live-frame ending while keeping the complete prefix and
    // audio/raster tails in the comparison, including counter rollover.
    for (const std::uint8_t room : {0x50,0x69})
    for (const std::uint8_t timer : {0,0x4A,0x4F,0xFF})
    for (const std::uint8_t stage : {0,1})
    for (const std::uint8_t status : {0,1,0x80})
    for (const std::uint8_t failure_frame : {0,0x77,0x78,0xFF})
    for (const std::uint8_t health : {0,1,0xC8}) {
        auto native=prepare(room,0);
        native->memory[0x301]=0;
        for (unsigned a=0x310;a<0x400;++a) native->memory[a]=0;
        native->memory[0x495]=stage; native->memory[0x496]=timer;
        native->memory[0x497]=status; native->memory[0x498]=failure_frame;
        native->memory[0x38]=health; native->memory[0x39]=0;
        native->memory[0x4AB]=1; native->memory[0x4AA]=1;
        native->memory[0x10]=0xFF; native->memory[0x11]=0x3B; native->memory[0x12]=0xFF;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        compare_frame(*native,*reference,scene,"ending "+std::to_string(room)+"/"+std::to_string(timer)+"/"+
            std::to_string(stage)+"/"+std::to_string(status)+"/"+std::to_string(failure_frame)+"/"+std::to_string(health));
    }
    struct LogicalInput final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {0x81,0,1}; }
    };
    {
        auto native=prepare(0x50,0); SceneController scene; NoGameplayCalls calls; LogicalInput input;
        expect(scene.try_advance_bank_two_interrupt(*native,calls,&input));
        expect(input.samples==1 && native->controller_reads==0 && calls.count==0);
    }
    for (unsigned invalid=0;invalid<9;++invalid) {
        auto native=prepare(0x50,0);
        if (invalid==0) native->expose_prg_banks=false;
        if (invalid==1) native->bank_two[0xA6]=0;
        if (invalid==2) native->memory[0xC0C0]=0;
        if (invalid==3) {
            native->memory[0x301]=2; native->memory[0x310]=0xC2;
            native->memory[0x317]=3; native->memory[0x318]=native->memory[0x31E]=0;
            native->memory[0x320]=0xCB;
        }
        if (invalid==4) {
            native->memory[0x15]=0; native->memory[0x19]=8; native->memory[0x10B]=0x80;
            native->memory[0x2C]=0; native->memory[0x2D]=0x20; // Actual peripheral column source.
        }
        if (invalid==5) {
            native->memory[0x301]=1; native->memory[0x310]=0xD7;
            native->memory[0x314]=1; native->memory[0x315]=0;
            native->memory[0x319]=3; native->memory[0x31A]=0x80; native->memory[0x31B]=0x80;
            native->unavailable_prg_address=0xB22E;
        }
        if (invalid==6) { native->memory[0x301]=16; native->memory[0x300]=0xCB; } // Unknown header target.
        if (invalid==7) {
            native->memory[0x17]=0x4F; // Raw room bytes are allowed; changed entry code is not.
            native->bank_two[0x8014-0x8000]=0;
        }
        if (invalid==8) {
            native->memory[0x301]=0; native->memory[0x6E0]=0;
            native->memory[0x495]=1; // Do not queue the stage-zero stop that clears voices.
            native->memory[0x700]=native->memory[0x701]=1;
            native->memory[0x703]=0; native->memory[0x704]=0x20;
        }
        const auto before=native->memory; SceneController scene; NoGameplayCalls calls; LogicalInput input;
        if (scene.try_advance_bank_two_interrupt(*native,calls,&input))
            throw std::runtime_error("accepted invalid full-frame case "+std::to_string(invalid));
        expect(native->memory==before && native->writes.empty() && native->mapped==2 && input.samples==0 &&
               native->hardware_reads==0 && native->controller_reads==0 && calls.count==0);
    }
    expect(raster_frames!=0 && returned_frames!=0 && failed_frames!=0);
    std::printf("Complete bank-two live frames: %u (raster %u, room return %u, death return %u)\n",
        compared_frames,raster_frames,returned_frames,failed_frames);
}

void check_bank_two_composed_objects(const MemoryBus& seed) {
    {
        auto source=std::make_unique<MemoryBus>(seed); source->mapped=2;
        detail::BankedPreviewBus preview(*source,2);
        preview.write(0x35,1); preview.write(0xFB,1); write_mmc1_prg_bank(preview,1);
        expect(preview.read(0xAF00)==source->bank_one[0x2F00]);
        expect(preview.read(0x35)==1 && source->memory[0x35]!=1);
        preview.write(0xFB,2); write_mmc1_prg_bank(preview,2);
        expect(preview.read(0xBA6C)==source->bank_two[0x3A6C]);
        expect(preview.valid() && source->writes.empty() && source->mapped==2);
        source->expose_prg_banks=false; write_mmc1_prg_bank(preview,1);
        preview.read(0xAF00); expect(!preview.valid() && source->writes.empty());
        detail::BankedPreviewBus initial_missing(*source,2);
        initial_missing.read(0xBA6C); expect(!initial_missing.valid() && source->writes.empty());
    }
    for (unsigned render_class=0;render_class<256;++render_class) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0x300]=static_cast<std::uint8_t>(render_class); native->memory[0x301]=0;
        auto reference=std::make_unique<MemoryBus>(*native); RoomCodeZeroActionManager renderer;
        renderer.import_legacy_state(*native);
        const auto x=renderer.render_bank_six_objects(*native,static_cast<std::uint8_t>(render_class),0x13);
        std::uint8_t expected=0; run_rom(*reference,0xC309,nullptr,&expected,0xA7);
        compare(*native,*reference,"renderer empty CPU X"); expect(x==expected);
    }
    for (const std::uint8_t flags : {0,1,3,0x3F,0x40,0xC0})
    for (const std::uint8_t oam : {0,1,0x78,0xFC})
    for (const std::uint8_t count : {1,15})
    for (const std::uint8_t visible : {0,0x80})
    for (const std::uint8_t y : {0,0x7F,0x80,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0x14]=0x13; native->memory[0x300]=2; native->memory[0x301]=count;
        for (unsigned a=0x310;a<0x400;++a) native->memory[a]=0;
        const unsigned record=0x310+16*(count-1);
        native->memory[record]=0x57 | visible; native->memory[record+1]=y;
        native->memory[record+2]=static_cast<std::uint8_t>(~y);
        native->memory[record+3]=oam; native->memory[record+4]=flags;
        native->bank_one[0x322E]=0; native->bank_one[0x322F]=0xB8;
        native->bank_one[0x3800]=0x3D; native->bank_one[0x3801]=0xB9;
        native->bank_one[0x393E]=0x12;
        for (unsigned i=0;i<256;++i) native->bank_one[0x393F+i]=static_cast<std::uint8_t>(i*37);
        RoomCodeZeroActionManager renderer; renderer.import_legacy_state(*native);
        expect(renderer.supports_object_rendering(*native,0x13));
        auto reference=std::make_unique<MemoryBus>(*native);
        const auto x=renderer.render_bank_six_objects(*native,2,0x13);
        std::uint8_t expected=0; run_rom(*reference,0xC309,nullptr,&expected,0xA7);
        compare(*native,*reference,"renderer clip/zero-flag CPU X"); expect(x==expected);
    }
    const auto prepare = [&]() {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=2;
        bus->memory[0xFB]=2; bus->memory[0x14]=0x13; bus->memory[0x17]=0x50;
        bus->memory[0x300]=2; bus->memory[0x301]=1; bus->memory[0x35]=0;
        bus->memory[0x490]=0; bus->memory[0x497]=0; bus->memory[0x10D]=0;
        bus->memory[0x3A]=1; bus->memory[0x3B]=0; bus->memory[0x4A8]=0;
        bus->memory[0x18]=3; bus->memory[0x19]=0; bus->memory[0x1A]=0x4E;
        for (unsigned a=0x310;a<0x400;++a) bus->memory[a]=0;
        bus->memory[0x310]=0xD7; bus->memory[0x314]=1;
        bus->memory[0x319]=3; bus->memory[0x31A]=0x80; bus->memory[0x31B]=0x80;
        return bus;
    };
    {
        auto native=prepare(); native->memory[0x310]=0xC1;
        native->memory[0x35]=1; native->memory[0x31D]=8;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        const auto x=scene.advance_bank_two_object_pass(*native,0xA7); expect(x.has_value());
        std::uint8_t expected=0; run_rom(*reference,0xC0C0,nullptr,&expected,0xA7);
        compare(*native,*reference,"composed palette-bank restoration"); expect(*x==expected);
        unsigned mapper_writes=0;
        for (const auto& write : native->writes) if (write.first==0xFFFF) ++mapper_writes;
        expect(mapper_writes==20 && native->memory[0x35]==0 && native->memory[0x301]==0 && native->mapped==2);
    }
    for (unsigned invalid=0;invalid<8;++invalid) {
        auto native=prepare();
        if (invalid==0) native->expose_prg_banks=false;
        if (invalid==1) native->memory[0xC0C0]=0;
        if (invalid==2) native->unavailable_prg_address=0xB22E;
        if (invalid==3) {
            // First handler consumes RNG and appends a projectile before the
            // next unsupported type is reached. No production writes may escape.
            native->memory[0x310]=0xC2; native->memory[0x317]=3;
            native->memory[0x301]=2; native->memory[0x320]=0xCB;
        }
        if (invalid==4) {
            const auto list=static_cast<std::uint16_t>(native->bank_one[0x322E] | (native->bank_one[0x322F]<<8));
            // A zero-low-bit sprite count is supported. Its pixel stream
            // must still reject an actual peripheral read after the header.
            native->bank_one[list-0x8000]=0xFE; native->bank_one[list-0x7FFF]=0x1F;
            native->memory[0x7FE]=0x40; native->memory[0x7FF]=0x22;
        }
        if (invalid==5) native->memory[0xFB]=1;
        if (invalid==6) { native->memory[0x301]=16; native->memory[0x300]=0xCB; } // Unknown header target.
        if (invalid==7) {
            native->memory[0x310]=0xC1; native->memory[0x35]=1; native->memory[0x31D]=8;
            native->unavailable_prg_address=0xBB0C; // Bank-two palette descriptor, after switching back.
        }
        const auto before=native->memory; SceneController scene;
        expect(!scene.advance_bank_two_object_pass(*native,0xA7));
        expect(native->memory==before && native->writes.empty() && native->mapped==2 &&
               native->hardware_reads==0 && native->controller_reads==0);
    }
    // Actual $C0C0 instructions, including temporary palette bank changes,
    // run independently against this composed entry for every room list.
    for (unsigned room=0x50;room<=0x69;++room)
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed);
        for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=static_cast<std::uint8_t>(room); native->memory[0x108]=rng;
        native->memory[0x4AA]=1;
        PanZoomManager pan; RoomManager rooms; SpriteMotionManager sprites;
        pan.import_legacy_state(*native); rooms.import_legacy_state(*native); sprites.import_legacy_state(*native);
        pan.initialize_scene(*native,rooms); pan.initialize_objects(*native,sprites); pan.initialize_targets(*native);
        native->memory[0xFB]=2; native->memory[0x14]=0x13; native->memory[0x300]=2;
        native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x4E;
        native->memory[0x119]=0x80; native->memory[0x11C]=0x11;
        native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        for (unsigned tick=0;tick<512;++tick) {
            native->writes.clear(); reference->writes.clear();
            native->memory[0x10]=reference->memory[0x10]=static_cast<std::uint8_t>(tick);
            native->memory[0x19]=reference->memory[0x19]=static_cast<std::uint8_t>(tick/4);
            native->memory[0x10D]=reference->memory[0x10D]=(tick%32)==0 ? 1 : 0;
            if ((tick%32)==0) {
                for (unsigned slot=0;slot<native->memory[0x301];++slot) {
                    const unsigned record=0x310+16*slot;
                    const auto type=native->memory[record];
                    if ((type & 0xC0)!=0xC0 || native->memory[record+6]==0 ||
                        ((type & 0x1F)==0x17 && native->memory[record+7]==0)) continue;
                    native->memory[0x238]=reference->memory[0x238]=static_cast<std::uint8_t>(native->memory[record+1]-2);
                    native->memory[0x23B]=reference->memory[0x23B]=static_cast<std::uint8_t>(native->memory[record+2]-2);
                    break;
                }
            }
            const auto incoming=static_cast<std::uint8_t>(tick*11);
            const auto x=scene.advance_bank_two_object_pass(*native,incoming);
            if (!x) throw std::runtime_error("composed object pass rejected room/tick "+std::to_string(room)+"/"+std::to_string(tick));
            std::uint8_t expected=0; run_rom(*reference,0xC0C0,nullptr,&expected,incoming);
            compare(*native,*reference,"composed bank-two object pass"); expect(*x==expected);
            expect(native->mapped==2 && native->memory[0xFB]==2);
            if ((tick%64)==0) {
                auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
                resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
                for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native->memory[a]);
                for (unsigned a=0x200;a<0x400;++a) {
                    if (a>=0x306 && a<0x310) continue;
                    expect(exported->memory[a]==native->memory[a]);
                }
                for (unsigned a=0x140;a<0x160;++a) expect(exported->memory[a]==native->memory[a]);
            }
        }
    }
}

void check_bank_two_exit_and_input(const MemoryBus& seed) {
    const auto serial_samples = [](MemoryBus& bus, std::uint8_t one, std::uint8_t two) {
        bus.use_controller_samples=true;
        for (unsigned port=0;port<2;++port)
        for (unsigned bit=0;bit<8;++bit) {
            const auto held=port==0 ? one : two;
            bus.controller_samples[port][bit]=(held & (1u<<bit))!=0
                ? static_cast<std::uint8_t>(1+(bit%3)) : 0x80;
        }
    };
    for (unsigned previous=0;previous<256;++previous)
    for (unsigned held=0;held<256;++held) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->memory[0x10B]=static_cast<std::uint8_t>(previous);
        native->memory[0x10C]=static_cast<std::uint8_t>(~previous);
        serial_samples(*native,static_cast<std::uint8_t>(held),static_cast<std::uint8_t>(held*37));
        auto reference=std::make_unique<MemoryBus>(*native);
        poll_controllers(*native); std::uint8_t x=0; run_rom(*reference,0xC2D9,nullptr,&x,0xA7);
        compare(*native,*reference,"serial controller instruction writes"); expect(x==1);
        expect(native->controller_reads==16 && native->memory[0x10B]==held &&
               native->memory[0x10D]==static_cast<std::uint8_t>(held & ~previous));
    }
    const auto prepare = [&](std::uint8_t room) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=2;
        bus->memory[0xFB]=2; bus->memory[0x14]=0x13; bus->memory[0x17]=room;
        bus->memory[0x301]=0; bus->memory[0x497]=0;
        bus->memory[0x495]=1; bus->memory[0x496]=0;
        for (unsigned a=0x600;a<0x800;++a) bus->memory[a]=0;
        serial_samples(*bus,0x81,0x42);
        return bus;
    };
    const auto compare_exit = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene; NoAudioCalls audio_calls;
        const auto before_failure=native.memory[0x497];
        const auto result=scene.advance_bank_two_exit_tail(native,audio_calls,0xA7); expect(result.has_value());
        std::uint8_t x=0; std::uint16_t stop=0;
        run_rom(*reference,0x80BE,nullptr,&x,0xA7,&stop);
        compare(native,*reference,"bank-two exit tail"); expect(result->cpu_x==x && audio_calls.count==0);
        const auto expected=(stop==0x811B) ? PanZoomExitRoute::RasterSplit :
            (before_failure & 0x80)!=0 ? PanZoomExitRoute::InterruptReturn : PanZoomExitRoute::RoomReturn;
        expect(result->route==expected);
        expect(native.controller_reads==((before_failure & 0x80)!=0 ? 0u : 16u));
        const auto saved=scene.snapshot();
        expect(saved.input.player_one_held==native.memory[0x10B]);
        expect(saved.opening.prg_bank_shadow==native.memory[0xFB]);
        if (result->route==PanZoomExitRoute::RoomReturn) {
            expect(saved.room.transition_active==1 && saved.room.pending_room==native.memory[0x29]);
            expect(saved.room.packed_initial_scroll==native.memory[0x2A] &&
                   saved.room.spawn_coordinate==native.memory[0x2B]);
            expect(static_cast<std::uint8_t>(saved.phase_state.phase)==native.memory[0x14]);
            expect(native.mapped==2 && native.memory[0xFB]==0);
        } else if (native.memory[0xFB]==2) {
            auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
            resumed.restore(saved); resumed.export_legacy_state(*exported);
            for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
            for (unsigned a=0x140;a<0x160;++a) expect(exported->memory[a]==native.memory[a]);
            for (const unsigned a : {0x495,0x496,0x497,0x10B,0x10C,0x10D})
                expect(exported->memory[a]==native.memory[a]);
        }
    };
    for (const std::uint8_t room : {0x50,0x51,0x68,0x69})
    for (unsigned frame=0;frame<256;++frame)
    for (const std::uint8_t stage : {0,1,0xFF})
    for (const std::uint8_t status : {0,1,0x80})
    for (const std::uint8_t count : {0,1,0xFF}) {
        auto native=prepare(room); native->memory[0x496]=static_cast<std::uint8_t>(frame);
        native->memory[0x495]=stage; native->memory[0x497]=status;
        native->memory[0x301]=count; compare_exit(*native);
    }
    for (unsigned room=0x50;room<=0x69;++room)
    for (const std::uint8_t frame : {0,0x49,0x4A,0x4B,0x4F,0x50,0xFE,0xFF})
    for (const std::uint8_t stage : {0,1}) {
        auto native=prepare(static_cast<std::uint8_t>(room));
        native->memory[0x496]=frame; native->memory[0x495]=stage; compare_exit(*native);
    }
    // Failure completion changes only the logical bank before this tail.
    for (unsigned status=0x80;status<256;++status)
    for (unsigned mask=0;mask<256;++mask) {
        auto native=prepare(0x69); native->memory[0x497]=static_cast<std::uint8_t>(status);
        native->memory[0xFE]=static_cast<std::uint8_t>(mask); native->memory[0xFB]=5;
        compare_exit(*native);
    }
    // $818E's byte-index arithmetic is independently checked for every room
    // byte; the scene entry deliberately accepts only the 26 gameplay rooms.
    for (unsigned room=0;room<256;++room) {
        auto native=prepare(static_cast<std::uint8_t>(room));
        auto reference=std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; RoomManager rooms; PhaseManager phases; OpeningEngineManager opening;
        pan.import_legacy_state(*native); rooms.import_legacy_state(*native);
        phases.import_legacy_state(*native); opening.import_legacy_state(*native);
        pan.schedule_room_return(*native,rooms,phases,opening);
        std::uint8_t x=0; run_rom(*reference,0x818E,nullptr,&x,0xA7);
        compare(*native,*reference,"bank-two return tuple"); expect(x==0xA7);
    }
    for (unsigned room=0x50;room<=0x69;++room) {
        auto native=prepare(static_cast<std::uint8_t>(room));
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        expect(scene.return_from_bank_two_room(*native)); run_rom(*reference,0x818E);
        compare(*native,*reference,"scene return tuple");
        const auto saved=scene.snapshot();
        expect(saved.room.pending_room==native->memory[0x29] && saved.room.transition_active==1);
        expect(saved.opening.prg_bank_shadow==0 && native->mapped==2);
    }
    struct LogicalInput final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {0x81,0x42,1}; }
    };
    for (const std::uint8_t status : {0,0x80}) {
        auto native=prepare(0x50); native->memory[0x301]=1; native->memory[0x497]=status;
        SceneController scene; NoAudioCalls audio; LogicalInput input;
        expect(scene.advance_bank_two_exit_tail(*native,audio,0xA7,&input).has_value());
        expect(input.samples==((status & 0x80)!=0 ? 0u : 1u) && native->controller_reads==0);
        if (status==0) expect(scene.snapshot().input.player_one_pressed==1);
    }
    for (unsigned invalid=0;invalid<6;++invalid) {
        auto native=prepare(0x50);
        if (invalid==0) native->memory[0xFB]=1;
        if (invalid==1) native->memory[0x14]=0x12;
        if (invalid==2) {
            native->memory[0x17]=0x4F;
            native->bank_two[0xBF]=0x96; // Wrong failure-status operand, not a room bound.
        }
        if (invalid==3) native->bank_two[0xBE]=0;
        if (invalid==4) { native->memory[0xFB]=5; native->memory[0x497]=1; }
        if (invalid==5) { native->mapped=5; native->memory[0xFB]=5; native->memory[0x497]=0x80; }
        const auto before=native->memory; SceneController scene; NoAudioCalls audio; LogicalInput input;
        expect(!scene.advance_bank_two_exit_tail(*native,audio,0xA7,&input));
        expect(native->writes.empty() && native->memory==before && input.samples==0 &&
               audio.count==0 && native->controller_reads==0 && native->hardware_reads==0);
    }
}

void check_bank_two_live_events(const MemoryBus& seed) {
    const auto prepare = [&](unsigned variant) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=2;
        bus->memory[0xFB]=2; bus->memory[0x14]=0x13; bus->memory[0x17]=0x69;
        bus->memory[0x4AA]=static_cast<std::uint8_t>(variant);
        bus->memory[0x301]=1; bus->memory[0x4AB]=0; bus->memory[0x495]=0;
        return bus;
    };
    const auto compare_variant = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto incoming=static_cast<std::uint8_t>(native.memory[0x10]*11);
        const auto x=scene.advance_bank_two_special_variant(native,incoming); expect(x.has_value());
        std::uint8_t expected=0; run_rom(*reference,0x8488,nullptr,&expected,incoming);
        compare(native,*reference,"room69 variant"); expect(*x==expected);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
        for (const unsigned a : {0x301,0x495,0x496,0x4AA,0x4AB,0x4AC,0x108})
            expect(exported->memory[a]==native.memory[a]);
    };
    for (const std::uint8_t variant : {1,2,3,4,0x81,0x82,0x83,0x84})
    for (unsigned frame=0;frame<256;++frame)
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        auto native=prepare(variant); native->memory[0x10]=static_cast<std::uint8_t>(frame);
        native->memory[0x108]=rng; compare_variant(*native);
    }
    for (const std::uint8_t variant : {1,2,3,4,0x81,0x82,0x83,0x84})
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t frame : {0,2,0xFF}) {
        auto native=prepare(variant); native->memory[0x10]=frame;
        native->memory[0x108]=static_cast<std::uint8_t>(rng); compare_variant(*native);
    }
    for (unsigned variant=0;variant<256;++variant)
    for (const std::uint8_t count : {0,1,2,15})
    for (const std::uint8_t work : {1,0xFF}) {
        auto native=prepare(variant); native->memory[0x301]=count;
        native->memory[0x4AB]=work; compare_variant(*native);
    }
    for (const std::uint8_t variant : {6,0x86})
    for (unsigned y=0;y<256;++y)
    for (const std::uint8_t frame : {0,1,3,4})
    for (const std::uint8_t count : {0,1,15})
    for (const std::uint8_t exit : {0,1,0xFF}) {
        auto native=prepare(variant); native->memory[0x31B]=static_cast<std::uint8_t>(y);
        native->memory[0x10]=frame; native->memory[0x301]=count;
        native->memory[0x495]=exit; compare_variant(*native);
    }
    for (const std::uint8_t variant : {6,0x86})
    for (unsigned frame=0;frame<256;++frame)
    for (const std::uint8_t y : {0,0x4F,0x50,0xFF}) {
        auto native=prepare(variant); native->memory[0x31B]=y;
        native->memory[0x10]=static_cast<std::uint8_t>(frame); compare_variant(*native);
    }
    // Reuse the actual $8A0F entry with arbitrary valid list lengths and both
    // compact record forms. Slot zero and untouched record bytes must survive.
    for (const std::uint8_t variant : {1,2,3,4})
    for (const std::uint8_t count : {0,1,14})
    for (const std::uint8_t type : {0x44,0x45,0x51}) {
        auto native=prepare(variant);
        native->bank_two[0x571+2*(variant-1)]=0;
        native->bank_two[0x572+2*(variant-1)]=0xB8;
        native->bank_two[0x3800]=count;
        const unsigned stride=type==0x51 ? 10 : 3;
        for (unsigned i=0;i<count;++i) {
            const unsigned start=0x3801+stride*i;
            native->bank_two[start]=type;
            for (unsigned j=1;j<stride;++j) native->bank_two[start+j]=static_cast<std::uint8_t>(i*37+j*13);
        }
        compare_variant(*native);
    }
    for (unsigned invalid=0;invalid<6;++invalid) {
        auto native=prepare(1);
        if (invalid==0) native->bank_two[0x571]=native->bank_two[0x572]=0;
        if (invalid==1) native->bank_two[0x579]=15;
        if (invalid==2) {
            native->bank_two[0x571]=0xFF; native->bank_two[0x572]=0xBF;
            native->bank_two[0x3FFF]=2;
        }
        if (invalid==3) native->memory[0x4AA]=5; // Actual peripheral source $5104.
        if (invalid==4) native->memory[0x301]=16;
        if (invalid==5) native->memory[0xFB]=1;
        if (invalid==0 || invalid==1 || invalid==2 || invalid==4) {
            // Zero-page input, fifteen records, a fixed-bank crossing and
            // an ignored non-one live count are all defined ROM behavior.
            compare_variant(*native);
            continue;
        }
        const auto before=native->memory; SceneController scene;
        expect(!scene.advance_bank_two_special_variant(*native,0xA7));
        expect(native->writes.empty() && native->memory==before && native->hardware_reads==0);
    }
    const auto compare_direction = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_bank_two_target_direction(native,0xA7); expect(x.has_value());
        std::uint8_t expected=0; run_rom(*reference,0x87AC,nullptr,&expected,0xA7);
        compare(native,*reference,"last target direction"); expect(*x==expected);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x2DC;a<0x2E0;++a) expect(exported->memory[a]==native.memory[a]);
    };
    const auto prepare_direction = [&]() {
        auto bus=prepare(1); bus->memory[0x17]=0x50; bus->memory[0x301]=0;
        bus->memory[0x310]=0x40;
        for (unsigned a=0x4A0;a<0x4A8;++a) bus->memory[a]=0xFF;
        bus->memory[0x4A0]=1;
        return bus;
    };
    for (const std::uint8_t coarse : {0,1,2,3,4,0xFF})
    for (unsigned fine=0;fine<256;++fine)
    for (const std::uint8_t page : {0,1,2,3,0x83,0xFF})
    for (const unsigned position : {0u,(fine+255)&255,fine,(fine+0xF8)&255,0x80u,0xFFu})
    for (const std::uint8_t frame : {0,8}) {
        auto native=prepare_direction(); native->memory[0x18]=coarse;
        native->memory[0x19]=static_cast<std::uint8_t>(fine); native->memory[0x319]=page;
        native->memory[0x31A]=static_cast<std::uint8_t>(position); native->memory[0x10]=frame;
        compare_direction(*native);
    }
    for (unsigned value=0;value<256;++value)
    for (unsigned slot=0;slot<8;++slot)
    for (const std::uint8_t type : {0x40,0xC0})
    for (const std::uint8_t room : {0x50,0x69}) {
        auto native=prepare_direction(); native->memory[0x4A0]=0xFF;
        native->memory[0x4A0+slot]=static_cast<std::uint8_t>(value);
        native->memory[0x310]=type; native->memory[0x17]=room;
        compare_direction(*native);
    }
    for (unsigned value=0;value<256;++value) {
        auto native=prepare_direction(); native->memory[0x4A0]=0x7F;
        native->memory[0x4A1]=0x7F; native->memory[0x4A2]=3;
        native->memory[0x19]=static_cast<std::uint8_t>(value);
        native->memory[0x10]=8; compare_direction(*native);
    }
}

void check_bank_one_returning_actors(const MemoryBus& seed) {
    const auto prepare = [&](unsigned kind, unsigned action, unsigned stage, unsigned wait) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=1;
        bus->memory[0xFB]=1; bus->memory[0x14]=0x13; bus->memory[0x17]=0x55;
        bus->memory[0]=0x10; bus->memory[1]=3; bus->memory[0x35]=0;
        bus->memory[0x300]=2; bus->memory[0x301]=1;
        for (unsigned a=0x310;a<0x400;++a) bus->memory[a]=0;
        for (unsigned slot=0;slot<15;++slot) bus->memory[0x310+16*slot]=0xD7;
        bus->memory[0x310]=static_cast<std::uint8_t>(0xC0 | kind);
        bus->memory[0x311]=0x40; bus->memory[0x312]=0x80;
        bus->memory[0x317]=static_cast<std::uint8_t>(action);
        bus->memory[0x318]=static_cast<std::uint8_t>(wait);
        bus->memory[0x319]=3; bus->memory[0x31A]=0x90; bus->memory[0x31B]=0x80;
        bus->memory[0x31C]=3; bus->memory[0x31D]=0;
        bus->memory[0x31E]=static_cast<std::uint8_t>(stage);
        bus->memory[0x18]=3; bus->memory[0x19]=0; bus->memory[0x1A]=0x4E;
        bus->memory[0xFC]=0x38;
        return bus;
    };
    const auto compare_actor = [](MemoryBus& native, unsigned kind) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto action=native.memory[0x317], stage=native.memory[0x31E];
        const auto x=scene.advance_pan_zoom_object(native,0xA7);
        if (!x) throw std::runtime_error("returning actor rejected "+std::to_string(kind)+"/"+
            std::to_string(action)+"/"+std::to_string(stage));
        std::uint8_t expected_x=0; run_rom(*reference,kind==6 ? 0x97B7 : 0x99E0,nullptr,&expected_x,0xA7);
        compare(native,*reference,"returning actor "+std::to_string(kind)+"/"+
            std::to_string(action)+"/"+std::to_string(stage)); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
        for (const unsigned a : {0x35,0xFC,0x108,0x301}) expect(exported->memory[a]==native.memory[a]);
    };
    constexpr unsigned lengths_six[]{6,2,1,1,5,2,2,2,6,2,1,1,5,2,2,2,1};
    constexpr unsigned lengths_seven[]{3,3,2,2,2,2,5,3,3,3,2,2,2,2,5,3,1};
    for (const unsigned kind : {6,7})
    for (unsigned action=0;action<17;++action)
    for (unsigned stage=0;stage<=(kind==6 ? lengths_six[action] : lengths_seven[action]);++stage)
    for (const std::uint8_t wait : {0,1,0x40,0xFF})
    for (const std::uint8_t flags : {0,0x20,0x80,0xA0})
    for (const std::uint8_t visible : {0,0x80})
    for (const std::uint8_t count : {1,15})
    for (const std::uint8_t frame : {0,1,0xFF}) {
        const auto limit=kind==6 ? lengths_six[action] : lengths_seven[action];
        if (wait!=0 && stage>=limit) continue;
        auto native=prepare(kind,action | flags,stage,wait);
        native->memory[0x310]=static_cast<std::uint8_t>(kind | 0x40 | visible);
        native->memory[0x301]=count; native->memory[0x10]=frame; compare_actor(*native,kind);
    }
    // All RNG cursor values, both directions, and the full-list allocation path.
    for (const unsigned kind : {6,7})
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t action : {0,4,5,0x10,0x80,0x84,0x85,0x90})
    for (const std::uint8_t count : {1,14,15}) {
        const unsigned low=action & 0x1F;
        const unsigned length=kind==6 ? lengths_six[low] : lengths_seven[low];
        auto native=prepare(kind,action,length-1,0); native->memory[0x108]=static_cast<std::uint8_t>(rng);
        native->memory[0x301]=count; compare_actor(*native,kind);
    }
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t action : {0x10,0x90})
    for (const std::uint8_t vertical : {0,0xEC,0xEF,0xFF})
    for (const std::uint8_t frame : {0,0x1F,0xFF}) {
        auto native=prepare(6,action,0,0); native->memory[0x108]=static_cast<std::uint8_t>(rng);
        native->memory[0x1A]=vertical; native->memory[0x10]=frame; compare_actor(*native,6);
    }
    for (unsigned action=0;action<17;++action)
    for (const std::uint8_t flags : {0,0x80})
    for (const std::uint8_t timer : {0,1,2,0x80,0xFF})
    for (const std::uint8_t frame : {0,0x10,0x30})
    for (const std::uint8_t home : {0,0xFF})
    for (const std::uint8_t type : {0x47,0xC7}) {
        auto native=prepare(7,action | flags,lengths_seven[action]-1,0);
        native->memory[0x31D]=timer; native->memory[0x31C]=home;
        native->memory[0x310]=type; native->memory[0x10]=frame; compare_actor(*native,7);
    }
    for (const std::uint8_t coarse : {0,3,0xFF})
    for (const std::uint8_t fine : {0,1,0x1F,0x20,0x21,0xDF,0xE0,0xEF,0xF0,0xFF})
    for (const std::uint8_t home : {0,3,0x13,0x23,0x33,0xE3,0xF3,0xFF})
    for (const std::uint8_t timer : {0,1,0xFF})
    for (const std::uint8_t action : {0x10,0x90}) {
        auto native=prepare(6,action,0,0); native->memory[0x18]=coarse;
        native->memory[0x19]=fine; native->memory[0x31C]=home; native->memory[0x31D]=timer;
        compare_actor(*native,6);
    }
    for (const std::uint8_t x : {0,0x2F,0x30,0xCF,0xD0,0xFF})
    for (const std::uint8_t scroll : {0,0x37,0x38,0xFF})
    for (const std::uint8_t type : {0x47,0xC7})
    for (const std::uint8_t stage : {0,1,0xFF})
    for (const std::uint8_t timer : {0,1,0x80}) {
        auto native=prepare(7,0x90,stage,0); native->memory[0x310]=type;
        native->memory[0x312]=x; native->memory[0xFC]=scroll; native->memory[0x1A]=0;
        native->memory[0x31D]=timer; compare_actor(*native,7);
    }
    for (const std::uint8_t action : {4,0x0C,0x84,0x8C})
    for (const std::uint8_t y : {0,0x0B,0x0C,0xFF})
    for (const std::uint8_t home : {0,3,0xF3,0xFF})
    for (const std::uint8_t count : {1,14,15}) {
        auto native=prepare(6,action,3,0); native->memory[0x31B]=y;
        native->memory[0x31C]=home; native->memory[0x301]=count; compare_actor(*native,6);
    }
    for (const unsigned kind : {6,7})
    for (unsigned action=0;action<17;++action)
    for (unsigned stage=0;stage<256;++stage) {
        auto native=prepare(kind,action,stage,0); compare_actor(*native,kind);
    }
    for (unsigned invalid=0;invalid<4;++invalid) {
        auto native=prepare(invalid<2 ? 6 : 7,4,3,0);
        if (invalid==0) { native->bank_one[0x1912]=2; native->bank_one[0x1913]=0x20; }
        if (invalid==1) { native->bank_one[0x320C]=0; native->bank_one[0x320D]=0x20; }
        if (invalid>=2) {
            native->memory[0x317]=0x86; native->memory[0x31E]=4;
            if (invalid==2) { native->bank_one[0x320E]=0; native->bank_one[0x320F]=0x20; }
            else { native->memory[0x301]=2; native->memory[0x320]=0xCB; }
        }
        const auto before=native->memory; SceneController scene;
        const auto result=invalid==3 ? scene.advance_pan_zoom_objects(*native)
                                    : scene.advance_pan_zoom_object(*native,0xA7);
        expect(!result && native->writes.empty() && native->memory==before && native->hardware_reads==0);
    }
}

void check_bank_one_type_zero_actor(const MemoryBus& seed) {
    const auto prepare = [&](unsigned action, unsigned stage, unsigned wait) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=1;
        bus->memory[0xFB]=1; bus->memory[0x14]=0x13; bus->memory[0x17]=0x5F;
        bus->memory[0]=0x10; bus->memory[1]=3; bus->memory[0x35]=0;
        bus->memory[0x300]=2; bus->memory[0x301]=1;
        for (unsigned a=0x310;a<0x400;++a) bus->memory[a]=0;
        for (unsigned slot=0;slot<15;++slot) bus->memory[0x310+16*slot]=0xD7;
        bus->memory[0x310]=0xC0; bus->memory[0x311]=0x40; bus->memory[0x312]=0x80;
        bus->memory[0x317]=static_cast<std::uint8_t>(action);
        bus->memory[0x318]=static_cast<std::uint8_t>(wait);
        bus->memory[0x319]=3; bus->memory[0x31A]=0x90; bus->memory[0x31B]=0x80;
        bus->memory[0x31E]=static_cast<std::uint8_t>(stage);
        bus->memory[0x18]=3; bus->memory[0x19]=0; bus->memory[0x1A]=0x4E;
        return bus;
    };
    const auto compare_actor = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7); expect(x.has_value());
        std::uint8_t expected_x=0; run_rom(*reference,0x9231,nullptr,&expected_x,0xA7);
        compare(native,*reference,"type zero actor"); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
        for (const unsigned a : {0x35,0x108,0x301}) expect(exported->memory[a]==native.memory[a]);
    };
    constexpr unsigned lengths[]{4,10,6};
    for (unsigned action=0;action<3;++action)
    for (unsigned stage=0;stage<=lengths[action];++stage)
    for (const std::uint8_t wait : {0,1,0x3F,0x40,0xFF})
    for (const std::uint8_t type : {0x40,0xC0})
    for (const std::uint8_t work : {0,0x80})
    for (const std::uint8_t count : {1,14,15})
    for (const std::uint8_t frame : {0,1,7,0xFF}) {
        if (wait!=0 && stage>=lengths[action]) continue;
        auto native=prepare(action,stage,wait);
        native->memory[0x310]=type; native->memory[0x31C]=work;
        native->memory[0x301]=count; native->memory[0x10]=frame; compare_actor(*native);
    }
    // Both RNG calls, including the first draw when allocation is already full.
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t stage : {3,4})
    for (const std::uint8_t count : {1,14,15})
    for (const std::uint8_t x : {0,0xF8,0xFF}) {
        auto native=prepare(1,stage,0); native->memory[0x108]=static_cast<std::uint8_t>(rng);
        native->memory[0x301]=count; native->memory[0x31A]=x; compare_actor(*native);
    }
    // $926E compares full page/action bytes and resets X only in room $5F.
    for (const std::uint8_t room : {0x50,0x5E,0x5F,0x60})
    for (const std::uint8_t page : {0,3,0x83,0xFF})
    for (const std::uint8_t x : {0,0x10,0xCF,0xD0,0xFF})
    for (const std::uint8_t flags : {0,0x20,0x80}) {
        auto native=prepare(2 | flags,5,0); native->memory[0x17]=room;
        native->memory[0x319]=page; native->memory[0x31A]=x; compare_actor(*native);
    }
    // Wrapping stage indexing uses the original 6502 eight-bit arithmetic.
    for (unsigned action=0;action<3;++action)
    for (unsigned stage=0;stage<256;++stage) {
        auto native=prepare(action,stage,0); compare_actor(*native);
    }
    for (unsigned invalid=0;invalid<3;++invalid) {
        auto native=prepare(1,3,0);
        if (invalid==0) { native->bank_one[0x1309]=2; native->bank_one[0x130A]=0x20; }
        if (invalid==1) { native->bank_one[0x3200]=0; native->bank_one[0x3201]=0x20; }
        if (invalid==2) { native->memory[0x301]=2; native->memory[0x320]=0xCB; }
        const auto before=native->memory; SceneController scene;
        const auto result=invalid==2 ? scene.advance_pan_zoom_objects(*native)
                                    : scene.advance_pan_zoom_object(*native,0xA7);
        expect(!result && native->writes.empty() && native->memory==before && native->hardware_reads==0);
    }
}

void check_bank_one_scripted_actors(const MemoryBus& seed) {
    const auto prepare = [&](unsigned kind, unsigned count) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        native->memory[0]=0x10; native->memory[1]=3; native->memory[0x35]=0;
        native->memory[0x301]=static_cast<std::uint8_t>(count); native->memory[0x300]=2;
        for (unsigned a=0x310;a<0x400;++a) native->memory[a]=0;
        for (unsigned slot=0;slot<15;++slot) native->memory[0x310+16*slot]=0xD7;
        native->memory[0x310]=static_cast<std::uint8_t>(kind | 0xC0);
        native->memory[0x311]=0x40; native->memory[0x312]=0x80;
        native->memory[0x319]=3; native->memory[0x31A]=0x90; native->memory[0x31B]=0x80;
        native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x4E;
        return native;
    };
    const auto compare_actor = [](MemoryBus& native, unsigned kind) {
        const auto entry=kind==2 ? 0x8F59 : kind==8 ? 0x9C47 : kind==0x0D ? 0x9EE8 : 0x9DB9;
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7);
        if (!x) throw std::runtime_error("declined scripted kind/action/stage/wait/count "+std::to_string(kind)+"/"+
            std::to_string(native.memory[0x317])+"/"+std::to_string(native.memory[0x31E])+"/"+
            std::to_string(native.memory[0x318])+"/"+std::to_string(native.memory[0x301]));
        std::uint8_t expected_x=0; run_rom(*reference,static_cast<std::uint16_t>(entry),nullptr,&expected_x,0xA7);
        compare(native,*reference,"scripted actor "+std::to_string(kind)); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x140;a<0x160;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
        for (const unsigned a : {0x35,0x108,0x301}) expect(exported->memory[a]==native.memory[a]);
    };
    constexpr unsigned limits_two[]{4,3,7,1,5,7,2,4};
    for (unsigned action=0;action<8;++action)
    for (unsigned stage=0;stage<=limits_two[action];++stage)
    for (const std::uint8_t wait : {0,1,0x3F,0x40,0x41,0x7F,0x80,0xFF})
    for (const unsigned count : {1,14,15})
    for (const std::uint8_t type : {0x42,0xC2})
    for (const std::uint8_t rng : {0,0x1F,0xFF})
    for (const std::uint8_t work : {0,0x80})
    for (const std::uint8_t frame : {0,1,0xFF})
    for (const std::uint8_t flags : {0,0x80}) {
        if ((wait & 0x3F)!=0 && stage>=limits_two[action]) continue;
        auto native=prepare(2,count); native->memory[0x310]=type;
        native->memory[0x317]=static_cast<std::uint8_t>(action | flags); native->memory[0x31E]=static_cast<std::uint8_t>(stage);
        native->memory[0x318]=wait; native->memory[0x108]=rng; native->memory[0x31C]=work; native->memory[0x10]=frame;
        compare_actor(*native,2);
    }
    constexpr unsigned limits_eight[]{3,25,27};
    constexpr unsigned limits_nine[]{3,1,1,1};
    for (const unsigned kind : {8,9,0x0D})
    for (unsigned action=kind==0x0D ? 1 : 0;action<(kind==8 ? 3u : kind==9 ? 4u : 2u);++action) {
        const unsigned limit=kind==8 ? limits_eight[action] : kind==9 ? limits_nine[action] : 12;
        for (unsigned stage=0;stage<=limit;++stage)
        for (const std::uint8_t wait : {0,1,0x10,0x11,0x20,0x21,0xFF})
        for (const unsigned count : {1,14,15})
        for (const std::uint8_t high : {0,0x80})
        for (const std::uint8_t rng : {0,0x1F,0xFF})
        for (const std::uint8_t work : {0,0x80})
        for (const std::uint8_t frame : {0,1,0xFF}) {
            if (wait!=0 && stage>=limit) continue;
            auto native=prepare(kind,count); native->memory[0x310]=static_cast<std::uint8_t>(kind | 0x40 | high);
            native->memory[0x317]=static_cast<std::uint8_t>(action); native->memory[0x31E]=static_cast<std::uint8_t>(stage);
            native->memory[0x318]=wait; native->memory[0x108]=rng; native->memory[0x31C]=work; native->memory[0x10]=frame;
            compare_actor(*native,kind);
        }
    }
    for (unsigned action=0;action<4;++action)
    for (unsigned wait=0;wait<256;++wait)
    for (const unsigned count : {1,14,15})
    for (const std::uint8_t type : {0x4A,0xCA})
    for (const std::uint8_t work : {0,0x80})
    for (const std::uint8_t frame : {0,1,0xFF}) {
        auto native=prepare(0x0A,count); native->memory[0x310]=type;
        native->memory[0x317]=static_cast<std::uint8_t>(action); native->memory[0x318]=static_cast<std::uint8_t>(wait);
        native->memory[0x31C]=work; native->memory[0x10]=frame; compare_actor(*native,0x0A);
    }
    for (const std::uint8_t coarse : {0,3,0xFF})
    for (const std::uint8_t fine : {0,0x2F,0x30,0x7F,0x80,0xBF,0xC0,0xFF})
    for (const std::uint8_t page : {0,3,0xFF})
    for (const std::uint8_t x : {0,0x2F,0x30,0x7F,0x80,0xBF,0xC0,0xFF})
    for (const std::uint8_t screen_x : {0,0x80})
    for (const std::uint8_t work : {0,0x80})
    for (const std::uint8_t timer : {0,1,2,0xFF})
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        auto native=prepare(0x0D,1); native->memory[0x18]=coarse; native->memory[0x19]=fine;
        native->memory[0x319]=page; native->memory[0x31A]=x; native->memory[0x312]=screen_x;
        native->memory[0x31C]=work; native->memory[0x31D]=timer; native->memory[0x108]=rng;
        compare_actor(*native,0x0D);
    }
}

void check_bank_one_scripted_boundaries(const MemoryBus& seed) {
    const auto prepare = [&](unsigned kind, unsigned count) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        native->memory[0]=0x10; native->memory[1]=3; native->memory[0x35]=0;
        native->memory[0x301]=static_cast<std::uint8_t>(count); native->memory[0x300]=2;
        for (unsigned a=0x310;a<0x400;++a) native->memory[a]=0;
        for (unsigned slot=0;slot<15;++slot) native->memory[0x310+16*slot]=0xD7;
        native->memory[0x310]=static_cast<std::uint8_t>(kind | 0xC0);
        native->memory[0x311]=0x40; native->memory[0x312]=0x80;
        native->memory[0x319]=3; native->memory[0x31A]=0x90; native->memory[0x31B]=0x80;
        native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x4E;
        return native;
    };
    const auto compare_boundary = [](MemoryBus& native, unsigned kind) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7); expect(x.has_value());
        const auto entry=kind==2 ? 0x8F59 : kind==8 ? 0x9C47 : kind==9 ? 0x9DB9 : 0x9EE8;
        std::uint8_t expected_x=0; run_rom(*reference,static_cast<std::uint16_t>(entry),nullptr,&expected_x,0xA7);
        compare(native,*reference,"scripted actor boundary "+std::to_string(kind)); expect(*x==expected_x);
    };
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t action : {1,2,3})
    for (const std::uint8_t wait : {0x10,0x11,0x20,0x21})
    for (const unsigned count : {1,14,15})
    for (const std::uint8_t type : {0x49,0xC9})
    for (const std::uint8_t work : {0,0x80}) {
        auto native=prepare(9,count); native->memory[0x310]=type; native->memory[0x317]=action;
        native->memory[0x318]=wait; native->memory[0x31C]=work; native->memory[0x10]=3;
        native->memory[0x108]=static_cast<std::uint8_t>(rng); compare_boundary(*native,9);
    }
    for (unsigned rng=0;rng<=32;++rng)
    for (const std::uint8_t stage : {3,5})
    for (const std::uint8_t page : {0,3,0xFC,0xFF})
    for (const std::uint8_t x : {0,0xFD,0xFE,0xFF})
    for (const std::uint8_t y : {0,0xF5,0xFF})
    for (const unsigned count : {1,14,15}) {
        auto native=prepare(0x0D,count); native->memory[0x317]=1; native->memory[0x31E]=stage;
        native->memory[0x319]=page; native->memory[0x31A]=x; native->memory[0x31B]=y;
        native->memory[0x108]=static_cast<std::uint8_t>(rng); compare_boundary(*native,0x0D);
    }
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t screen_x : {0,0x80})
    for (const std::uint8_t vertical : {0,0xEC,0xED,0xF0,0xFF})
    for (const std::uint8_t x : {0,0x90,0xFF})
    for (const std::uint8_t work : {0,0x80})
    for (const std::uint8_t timer : {0,1}) {
        auto native=prepare(0x0D,1); native->memory[0x108]=static_cast<std::uint8_t>(rng);
        native->memory[0x312]=screen_x; native->memory[0x1A]=vertical; native->memory[0x31A]=x;
        native->memory[0x31C]=work; native->memory[0x31D]=timer; compare_boundary(*native,0x0D);
    }
    for (const unsigned kind : {2,8,9,0x0D})
    for (unsigned action=kind==0x0D ? 1 : 0;action<(kind==2 ? 8u : kind==8 ? 3u : kind==9 ? 4u : 2u);++action)
    for (unsigned stage=0;stage<256;++stage) {
        auto native=prepare(kind,1); native->memory[0x317]=static_cast<std::uint8_t>(action);
        native->memory[0x31E]=static_cast<std::uint8_t>(stage); compare_boundary(*native,kind);
    }
    for (unsigned invalid=0;invalid<4;++invalid) {
        auto native=prepare(invalid<2 ? 8 : 0x0D,1);
        if (invalid==0) { native->bank_one[0x1CD4]=2; native->bank_one[0x1CD5]=0x20; }
        if (invalid==1) {
            native->memory[0x31E]=0; // Marker creation before invalid projection.
            native->bank_one[0x3210]=0; native->bank_one[0x3211]=0x20;
        }
        if (invalid>=2) {
            native->memory[0x301]=2; native->memory[0x320]=0xCB;
            native->memory[0x317]=1; native->memory[0x31E]=3;
            if (invalid==3) { native->bank_one[0x321A]=0; native->bank_one[0x321B]=0x20; }
        }
        const auto before=native->memory; SceneController scene;
        const auto result=invalid==2 ? scene.advance_pan_zoom_objects(*native)
                                    : scene.advance_pan_zoom_object(*native,0xA7);
        expect(!result && native->writes.empty() && native->memory==before && native->hardware_reads==0);
    }
}

void check_bank_one_original_normal_rooms(const MemoryBus& seed) {
    for (unsigned room_index=0x50;room_index<0x69;++room_index)
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        const auto room=static_cast<std::uint8_t>(room_index);
        auto native=std::make_unique<MemoryBus>(seed);
        for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=room; native->memory[0x108]=rng;
        PanZoomManager pan; RoomManager rooms; SpriteMotionManager sprites;
        pan.import_legacy_state(*native); rooms.import_legacy_state(*native); sprites.import_legacy_state(*native);
        pan.initialize_scene(*native,rooms); pan.initialize_objects(*native,sprites);
        native->mapped=1; native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x300]=2;
        native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x4E;
        native->memory[0xFC]=0x4E;
        native->memory[0x119]=0x80; native->memory[0x11C]=0x11;
        native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        bool saw_hit_effect=false;
        for (unsigned tick=0;tick<1024;++tick) {
            native->writes.clear(); reference->writes.clear();
            native->memory[0x10]=reference->memory[0x10]=static_cast<std::uint8_t>(tick);
            native->memory[0x19]=reference->memory[0x19]=static_cast<std::uint8_t>(tick/4);
            const std::uint8_t pressed=(tick%64)==0 ? 1 : 0;
            native->memory[0x10D]=reference->memory[0x10D]=pressed;
            if (pressed!=0) {
                for (unsigned slot=0;slot<native->memory[0x301];++slot) {
                    const auto type=native->memory[0x310+16*slot], kind=static_cast<std::uint8_t>(type & 0x1F);
                    if ((type & 0xC0)!=0xC0 || (kind!=0 && kind!=4 && kind!=5 && kind!=6 && kind!=7 && kind!=8)) continue;
                    if (native->memory[0x316+16*slot]==0) continue;
                    native->memory[0x238]=reference->memory[0x238]=static_cast<std::uint8_t>(native->memory[0x311+16*slot]-2);
                    native->memory[0x23B]=reference->memory[0x23B]=static_cast<std::uint8_t>(native->memory[0x312+16*slot]-2);
                    break;
                }
            }
            const auto shot_x=scene.advance_pan_zoom_shot_frame(*native,0xA7); expect(shot_x.has_value());
            std::uint8_t expected_x=0; run_rom(*reference,0xAF00,nullptr,&expected_x,0xA7);
            compare(*native,*reference,"original normal-room shot"); expect(*shot_x==expected_x);
            const auto object_x=scene.advance_pan_zoom_objects(*native);
            if (!object_x) throw std::runtime_error("normal room/tick rejected "+std::to_string(room)+"/"+std::to_string(tick));
            run_rom(*reference,0x8D00,nullptr,&expected_x,expected_x);
            compare(*native,*reference,"original normal-room objects"); expect(*object_x==expected_x);
            RoomCodeZeroActionManager renderer; renderer.import_legacy_state(*native);
            renderer.render_bank_six_objects(*native,2,0x13); run_rom(*reference,0xC309);
            compare(*native,*reference,"original normal-room rendering");
            // Bank-two direction work follows the bank-one render pass. This
            // fixture changes the mapped view explicitly; it is not $C0C0.
            native->mapped=reference->mapped=2;
            native->memory[0xFB]=reference->memory[0xFB]=2;
            const auto direction_x=scene.advance_bank_two_target_direction(*native,0xA7);
            expect(direction_x.has_value());
            run_rom(*reference,0x87AC,nullptr,&expected_x,0xA7);
            compare(*native,*reference,"normal-room target direction"); expect(*direction_x==expected_x);
            native->mapped=reference->mapped=1;
            native->memory[0xFB]=reference->memory[0xFB]=1;
            for (unsigned slot=0;slot<native->memory[0x301];++slot)
                if ((native->memory[0x310+16*slot] & 0x3F)==0x10) saw_hit_effect=true;
        }
        if (room==0x67) expect(saw_hit_effect);
    }
}

void check_bank_one_mixed_scripted_lifecycle(const MemoryBus& seed) {
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        native->memory[0x300]=2; native->memory[0x301]=4; native->memory[0x35]=0;
        native->memory[0x108]=rng; native->memory[0x3A]=1; native->memory[0x18]=3; native->memory[0x1A]=0x20;
        for (unsigned a=0x310;a<0x400;++a) native->memory[a]=0;
        constexpr std::uint8_t kinds[]{2,9,0x0D,0};
        for (unsigned slot=0;slot<4;++slot) {
            native->memory[0x310+16*slot]=kinds[slot] | 0xC0;
            native->memory[0x311+16*slot]=0x40; native->memory[0x312+16*slot]=0x80;
            native->memory[0x319+16*slot]=3; native->memory[0x31A+16*slot]=0x90;
            native->memory[0x31B+16*slot]=0x80; native->memory[0x31C+16*slot]=0x80;
        }
        native->memory[0x317]=3; native->memory[0x327]=1; native->memory[0x328]=0x11;
        native->memory[0x337]=1; native->memory[0x33E]=3;
        native->memory[0x347]=1; native->memory[0x34E]=3;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        bool saw_child=false, saw_marker=false;
        for (unsigned tick=0;tick<512;++tick) {
            native->writes.clear(); reference->writes.clear();
            native->memory[0x10]=reference->memory[0x10]=static_cast<std::uint8_t>(tick+3);
            native->memory[0x19]=reference->memory[0x19]=static_cast<std::uint8_t>(tick/8);
            const auto x=scene.advance_pan_zoom_objects(*native);
            if (!x) throw std::runtime_error("mixed scripted pass rejected tick "+std::to_string(tick));
            std::uint8_t expected_x=0; run_rom(*reference,0x8D00,nullptr,&expected_x,0xA7);
            compare(*native,*reference,"mixed scripted dispatch"); expect(*x==expected_x);
            RoomCodeZeroActionManager renderer; renderer.import_legacy_state(*native);
            renderer.render_bank_six_objects(*native,2,0x13); run_rom(*reference,0xC309);
            compare(*native,*reference,"mixed scripted renderer");
            for (unsigned slot=0;slot<native->memory[0x301];++slot) {
                const auto kind=native->memory[0x310+16*slot] & 0x3F;
                if (kind==3) saw_child=true;
                if (kind==1) saw_marker=true;
            }
        }
        expect(saw_child && saw_marker);
    }
}

void check_bank_one_normal_entrants(const MemoryBus& seed) {
    const auto prepare = [&](std::uint8_t type, unsigned count) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x51;
        native->memory[0]=0x10; native->memory[1]=3; native->memory[0x35]=0;
        native->memory[0x301]=static_cast<std::uint8_t>(count); native->memory[0x300]=2;
        for (unsigned a=0x310;a<0x400;++a) native->memory[a]=0;
        for (unsigned slot=0;slot<15;++slot) native->memory[0x310+16*slot]=0xD7;
        native->memory[0x310]=type; native->memory[0x312]=0x80;
        native->memory[0x319]=3; native->memory[0x31A]=0x90; native->memory[0x31B]=0x40;
        native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x4E;
        return native;
    };
    const auto compare_entrant = [](MemoryBus& native, std::uint16_t target) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7);
        if (!x) throw std::runtime_error("declined entrant target/action/stage/wait/count " +
            std::to_string(target)+"/"+std::to_string(native.memory[0x317])+"/"+
            std::to_string(native.memory[0x31E])+"/"+std::to_string(native.memory[0x318])+"/"+
            std::to_string(native.memory[0x301]));
        std::uint8_t expected_x=0; run_rom(*reference,target,nullptr,&expected_x,0xA7);
        compare(native,*reference,"normal entrant target/action/stage "+std::to_string(target)+"/"+
            std::to_string(reference->memory[0x317])+"/"+std::to_string(reference->memory[0x31E]));
        expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x140;a<0x160;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
        for (const unsigned a : {0x35,0x108,0x301}) expect(exported->memory[a]==native.memory[a]);
    };
    constexpr unsigned limits_four[]{8,16,5,5,1};
    constexpr unsigned limits_five[]{3,5,5,4,5,5,4,4,1};
    for (const unsigned kind : {4,5})
    for (unsigned action=0;action<(kind==4 ? 5u : 9u);++action) {
        const unsigned limit=kind==4 ? limits_four[action] : limits_five[action];
        for (unsigned stage=0;stage<=limit;++stage)
        for (const std::uint8_t wait : {0,1,0xFF})
        for (const unsigned count : {1,14,15})
        for (const std::uint8_t high : {0,0x80})
        for (const std::uint8_t rng : {0,0x1E,0x1F,0xFF})
        for (const std::uint8_t frame : {0,7,0xFF}) {
            if (wait!=0 && stage>=limit) continue;
            auto native=prepare(static_cast<std::uint8_t>(kind | 0x40 | high),count);
            native->memory[0x317]=static_cast<std::uint8_t>(action); native->memory[0x31E]=static_cast<std::uint8_t>(stage);
            native->memory[0x318]=wait; native->memory[0x108]=rng; native->memory[0x10]=frame;
            compare_entrant(*native,kind==4 ? 0x9360 : 0x9583);
        }
    }
    constexpr unsigned child_limits[]{7,7,8,8,6,6,6,6,6,6,6,6,5,5};
    for (unsigned action=0;action<14;++action)
    for (unsigned stage=0;stage<=child_limits[action];++stage)
    for (const std::uint8_t wait : {0,1,0x3F,0x40,0x41,0x7F,0x80,0xFF})
    for (const unsigned count : {1,14,15})
    for (const std::uint8_t type : {0x43,0xC3})
    for (const std::uint8_t flags : {0,0x80})
    for (const std::uint8_t frame : {0,1,0xFF}) {
        if ((wait & 0x3F)!=0 && stage>=child_limits[action]) continue;
        auto native=prepare(type,count); native->memory[0x317]=static_cast<std::uint8_t>(action | flags);
        native->memory[0x31E]=static_cast<std::uint8_t>(stage); native->memory[0x318]=wait;
        native->memory[0x10]=frame; compare_entrant(*native,0x90A6);
    }
    for (const unsigned kind : {4,5})
    for (unsigned fine=0;fine<256;++fine)
    for (const std::uint8_t x : {0,0x2F,0x30,0x7F,0x80,0xBF,0xC0,0xFF})
    for (const std::uint8_t page : {0,3,0xFF})
    for (const std::uint8_t coarse : {0,3,0xFF})
    for (const std::uint8_t screen_x : {0,0x80}) {
        auto native=prepare(static_cast<std::uint8_t>(kind | 0xC0),1);
        native->memory[0x317]=kind==4 ? 4 : 8;
        native->memory[0x19]=static_cast<std::uint8_t>(fine); native->memory[0x18]=coarse;
        native->memory[0x31A]=x; native->memory[0x319]=page; native->memory[0x312]=screen_x;
        native->memory[0x108]=static_cast<std::uint8_t>(fine);
        compare_entrant(*native,kind==4 ? 0x9360 : 0x9583);
    }
}

void check_bank_one_entrant_carry_and_lifecycle(const MemoryBus& seed) {
    const auto prepare = [&](unsigned kind) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x51;
        native->memory[0]=0x10; native->memory[1]=3; native->memory[0x35]=0;
        native->memory[0x301]=1; native->memory[0x300]=2; native->memory[0x3A]=1;
        for (unsigned a=0x310;a<0x400;++a) native->memory[a]=0;
        for (unsigned slot=0;slot<15;++slot) native->memory[0x310+16*slot]=0xD7;
        native->memory[0x310]=static_cast<std::uint8_t>(kind | 0xC0);
        native->memory[0x312]=0x80; native->memory[0x319]=3; native->memory[0x31A]=0x90;
        native->memory[0x31B]=0x40; native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x4E;
        return native;
    };
    const auto compare_boundary = [](MemoryBus& native, unsigned kind) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7); expect(x.has_value());
        std::uint8_t expected_x=0; run_rom(*reference,kind==4 ? 0x9360 : 0x9583,nullptr,&expected_x,0xA7);
        compare(native,*reference,"entrant carry boundary"); expect(*x==expected_x);
    };
    for (const unsigned kind : {4,5})
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t fine : {0,0x3F,0x40,0x7F,0x80,0xBF,0xC0,0xFF})
    for (const std::uint8_t coarse : {0,3,0xFF})
    for (const std::uint8_t screen_x : {0,0x80}) {
        auto native=prepare(kind); native->memory[0x317]=kind==4 ? 4 : 8;
        const unsigned position=unsigned(fine)+(kind==4 ? 0x90 : 0x50);
        native->memory[0x31A]=static_cast<std::uint8_t>(position);
        native->memory[0x319]=static_cast<std::uint8_t>((coarse+(position >> 8)) & 3);
        native->memory[0x18]=coarse; native->memory[0x19]=fine;
        native->memory[0x312]=screen_x; native->memory[0x108]=static_cast<std::uint8_t>(rng);
        compare_boundary(*native,kind);
    }
    for (const unsigned kind : {4,5})
    for (unsigned vertical=0;vertical<256;++vertical)
    for (unsigned frame=0;frame<64;++frame) {
        auto native=prepare(kind); native->memory[0x317]=0; native->memory[0x31E]=kind==4 ? 7 : 2;
        native->memory[0x1A]=static_cast<std::uint8_t>(vertical); native->memory[0x31B]=static_cast<std::uint8_t>(vertical);
        native->memory[0x10]=static_cast<std::uint8_t>(frame);
        compare_boundary(*native,kind);
    }
    for (unsigned invalid=0;invalid<4;++invalid) {
        auto native=prepare(invalid==0 ? 3 : 4);
        if (invalid==0) { native->bank_one[0x10D9]=2; native->bank_one[0x10DA]=0x20; }
        if (invalid==1) {
            native->memory[0x317]=1; native->memory[0x31E]=6; // Projectile before bad image selection.
            native->bank_one[0x3208]=0; native->bank_one[0x3209]=0x20;
        }
        if (invalid>=2) {
            native->memory[0x301]=2; native->memory[0x320]=0xCB;
            native->memory[0x317]=invalid==2 ? 1 : 0; native->memory[0x31E]=invalid==2 ? 6 : 0;
        }
        const auto before=native->memory; SceneController scene;
        const auto result=invalid>=2 ? scene.advance_pan_zoom_objects(*native)
                                    : scene.advance_pan_zoom_object(*native,0xA7);
        expect(!result && native->writes.empty() && native->memory==before && native->hardware_reads==0);
    }
    for (const std::uint8_t vertical : {0,0x4E})
    for (const std::uint8_t rng : {0,0x1F,0xFF}) {
        auto native=prepare(4); native->memory[0x301]=2; native->memory[0x108]=rng;
        native->memory[0x310]=0x44; native->memory[0x317]=4; native->memory[0x318]=0x10;
        native->memory[0x320]=0x45; native->memory[0x327]=8; native->memory[0x328]=0x10;
        native->memory[0x329]=3; native->memory[0x32A]=0x90;
        native->memory[0x1A]=vertical;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        bool spawned=false, saw_marker=false;
        for (unsigned tick=0;tick<1024;++tick) {
            native->writes.clear(); reference->writes.clear();
            native->memory[0x10]=reference->memory[0x10]=static_cast<std::uint8_t>(tick);
            native->memory[0x19]=reference->memory[0x19]=static_cast<std::uint8_t>(tick/4);
            const auto x=scene.advance_pan_zoom_objects(*native);
            if (!x) throw std::runtime_error("entrant pass rejected tick "+std::to_string(tick));
            std::uint8_t expected_x=0; run_rom(*reference,0x8D00,nullptr,&expected_x,0xA7);
            compare(*native,*reference,"connected entrant objects tick "+std::to_string(tick)); expect(*x==expected_x);
            RoomCodeZeroActionManager renderer; renderer.import_legacy_state(*native);
            renderer.render_bank_six_objects(*native,2,0x13); run_rom(*reference,0xC309);
            compare(*native,*reference,"connected entrant render tick "+std::to_string(tick));
            for (unsigned slot=0;slot<native->memory[0x301];++slot) {
                const auto type=native->memory[0x310+16*slot] & 0x3F;
                if (type==3) spawned=true;
                if (type==1) saw_marker=true;
            }
        }
        expect(spawned);
        if (vertical==0) expect(saw_marker);
    }
}

void check_bank_one_linked_objects(const MemoryBus& seed) {
    const auto prepare = [&](std::uint8_t type, unsigned slot) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0x301]=static_cast<std::uint8_t>(slot+1); native->memory[0x300]=2;
        native->memory[0x35]=0; native->memory[0]=static_cast<std::uint8_t>(0x10+16*slot);
        native->memory[1]=3;
        for (unsigned i=0;i<15;++i) {
            native->memory[0x310+16*i]=0xD7; native->memory[0x315+16*i]=0;
            native->memory[0x31C+16*i]=1;
            native->memory[0x31E + 16*i]=0;
        }
        native->memory[0x310+16*slot]=type; native->memory[0x317+16*slot]=0;
        native->memory[0x318+16*slot]=0; native->memory[0x31E + 16*slot]=0;
        native->memory[0x319+16*slot]=3; native->memory[0x31A+16*slot]=0xF0;
        return native;
    };
    const auto compare_linked = [](MemoryBus& native, std::uint16_t entry) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7);
        if (!x) throw std::runtime_error("declined linked handler/source/action/stage/wait " +
            std::to_string(entry)+"/"+std::to_string(native.memory[0])+"/"+
            std::to_string(native.memory[(native.memory[0] | 0x300)+7])+"/"+
            std::to_string(native.memory[(native.memory[0] | 0x300)+14])+"/"+
            std::to_string(native.memory[(native.memory[0] | 0x300)+8]));
        std::uint8_t expected_x=0; run_rom(*reference,entry,nullptr,&expected_x,0xA7);
        compare(native,*reference,"linked handler "+std::to_string(entry)); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x140;a<0x160;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
        for (const unsigned a : {0x35,0x108,0x301}) expect(exported->memory[a]==native.memory[a]);
    };
    for (const std::uint8_t action : {0,1})
    for (unsigned stage=0;stage<=(action==0 ? 7u : 10u);++stage)
    for (const std::uint8_t wait : {0,1,9,0x0A,0x15,0x16,0x25,0x26,0xFF})
    for (const std::uint8_t rng : {0,0x1F,0xFF})
    for (const unsigned slot : {0,13})
    for (const std::uint8_t page : {0,3,0xFC,0xFF})
    for (const std::uint8_t frame : {0,1,0xFF}) {
        if (wait!=0 && stage>=(action==0 ? 7u : 10u)) continue;
        auto native=prepare(0xD3,slot); native->memory[0x317+16*slot]=action;
        native->memory[0x31E + 16*slot]=static_cast<std::uint8_t>(stage);
        native->memory[0x318+16*slot]=wait; native->memory[0x319+16*slot]=page;
        native->memory[0x329+16*slot]=page; native->memory[0x10]=frame; native->memory[0x108]=rng;
        compare_linked(*native,0xA2CA);
    }
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t x : {0,0x0F,0x10,0xEF,0xF0,0xFF})
    for (const std::uint8_t next_x : {0,0x0F,0xF0,0xFF})
    for (const std::uint8_t page : {0,3,0xFC,0xFF}) {
        auto native=prepare(0xD3,0); native->memory[0x31A]=x; native->memory[0x32A]=next_x;
        native->memory[0x319]=page; native->memory[0x329]=page;
        native->memory[0x108]=static_cast<std::uint8_t>(rng);
        compare_linked(*native,0xA2CA);
    }
    constexpr unsigned limits[]{18,19,61,11};
    for (unsigned action=0;action<4;++action)
    for (unsigned stage=0;stage<=limits[action];++stage)
    for (const std::uint8_t wait : {0,1,0xFF})
    for (const unsigned slot : {0,12})
    for (const std::uint8_t variant : {0,1,2,3,4,0x83})
    for (const std::uint8_t page : {0,2,3,0xFF})
    for (const std::uint8_t type : {0x54,0xD4}) {
        if (wait!=0 && stage>=limits[action]) continue;
        auto native=prepare(type,slot); native->memory[0x317+16*slot]=static_cast<std::uint8_t>(action);
        native->memory[0x31E + 16*slot]=static_cast<std::uint8_t>(stage);
        native->memory[0x318+16*slot]=wait; native->memory[0x4AA]=variant; native->memory[0x319+16*slot]=page;
        compare_linked(*native,0xA42E);
    }
    for (const unsigned slot : {0,2,12})
    for (const unsigned old_marker : {0,1,2})
    for (const unsigned count : {14,15})
    for (const std::uint8_t stage : {8,0x20,0x32})
    for (const std::uint8_t type : {0x54,0xD4}) {
        auto native=prepare(type,slot); native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x317+16*slot]=2; native->memory[0x31E + 16*slot]=stage;
        if (old_marker!=0) {
            const unsigned old=slot==0 ? 1 : old_marker==1 ? 0 : 13;
            native->memory[0x310+16*old]=0xC1; native->memory[0x35]=1;
        }
        compare_linked(*native,0xA42E);
    }
}

void check_bank_one_linked_boundaries(const MemoryBus& seed) {
    const auto prepare = [&](std::uint8_t type, unsigned slot) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0x301]=static_cast<std::uint8_t>(slot+1); native->memory[0x300]=2;
        native->memory[0x35]=0; native->memory[0]=static_cast<std::uint8_t>(0x10+16*slot); native->memory[1]=3;
        for (unsigned i=0;i<15;++i) {
            native->memory[0x310+16*i]=0xD7; native->memory[0x315+16*i]=0;
            native->memory[0x31C+16*i]=1; native->memory[0x31E + 16*i]=0;
        }
        native->memory[0x310+16*slot]=type; native->memory[0x317+16*slot]=0;
        native->memory[0x318+16*slot]=0;
        return native;
    };
    const auto compare_boundary = [](MemoryBus& native, std::uint16_t entry) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7); expect(x.has_value());
        std::uint8_t expected_x=0; run_rom(*reference,entry,nullptr,&expected_x,0xA7);
        compare(native,*reference,"linked byte boundary"); expect(*x==expected_x);
    };
    for (unsigned variant=0;variant<16;++variant)
    for (unsigned page=0;page<256;++page) {
        auto native=prepare(0xD4,0); native->memory[0x317]=3; native->memory[0x31E]=10;
        native->memory[0x319]=static_cast<std::uint8_t>(page);
        native->memory[0x4AA]=static_cast<std::uint8_t>(variant);
        compare_boundary(*native,0xA42E);
    }
    for (unsigned stage=0;stage<256;++stage)
    for (const unsigned slot : {0,13,14})
    for (const std::uint8_t action : {0,1}) {
        auto native=prepare(0xD3,slot); native->memory[0x317+16*slot]=action;
        native->memory[0x31E + 16*slot]=static_cast<std::uint8_t>(stage);
        compare_boundary(*native,0xA2CA);
    }
    for (unsigned stage=0;stage<256;++stage)
    for (const std::uint8_t action : {0,1,2,3}) {
        auto native=prepare(0xD4,0); native->memory[0x317]=action;
        native->memory[0x31E]=static_cast<std::uint8_t>(stage);
        compare_boundary(*native,0xA42E);
    }
    for (unsigned invalid=0;invalid<4;++invalid) {
        auto native=prepare(invalid==0 ? 0xD3 : 0xD4,invalid==0 ? 14 : 0);
        if (invalid==0) {
            // The last ordinary record's physical neighbour is retained
            // $0400 scratch. Its former array-bound rejection is now a match.
            compare_boundary(*native,0xA2CA);
            continue;
        }
        if (invalid==1) {
            native->memory[0x317]=2;
            native->bank_one[0x24CA]=2; native->bank_one[0x24CB]=0x20;
        }
        if (invalid>=2) {
            native->memory[0x301]=2; native->memory[0x320]=0xCB;
            native->memory[0x310]=invalid==2 ? 0xD3 : 0xD4;
            native->memory[0x317]=invalid==2 ? 0 : 2;
            native->memory[0x31E]=invalid==2 ? 6 : 8;
        }
        const auto before=native->memory; SceneController scene;
        const auto result=invalid>=2 ? scene.advance_pan_zoom_objects(*native)
                                    : scene.advance_pan_zoom_object(*native,0xA7);
        expect(!result && native->writes.empty() && native->memory==before && native->hardware_reads==0);
        expect(native->mapped==1);
    }
}

void check_bank_one_room_sixty_nine(const MemoryBus& seed) {
    for (unsigned variant=0;variant<=6;++variant) {
        auto native=std::make_unique<MemoryBus>(seed);
        for (unsigned a=0;a<0x800;++a) native->memory[a]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=0x69; native->memory[0x4AA]=static_cast<std::uint8_t>(variant);
        PanZoomManager pan; RoomManager rooms; SpriteMotionManager sprites;
        pan.import_legacy_state(*native); rooms.import_legacy_state(*native); sprites.import_legacy_state(*native);
        pan.initialize_scene(*native,rooms); pan.initialize_objects(*native,sprites);
        native->mapped=1; native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x300]=2;
        native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x4E;
        native->memory[0x119]=0x80; native->memory[0x11C]=0x11;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        unsigned fired=0, expanded=0;
        for (unsigned tick=0;tick<1024;++tick) {
            native->writes.clear(); reference->writes.clear();
            native->memory[0x10]=reference->memory[0x10]=static_cast<std::uint8_t>(tick);
            const std::uint8_t pressed=(tick%32)==0 ? 1 : 0;
            native->memory[0x10D]=reference->memory[0x10D]=pressed;
            if (pressed!=0) {
                ++fired;
                for (unsigned slot=0;slot<native->memory[0x301];++slot) {
                    const auto type=native->memory[0x310+16*slot];
                    if ((type & 0xC0)!=0xC0 || (type & 0x1F)<0x11 || (type & 0x1F)>0x17) continue;
                    // Aim at a currently vulnerable target rather than the
                    // static type-$17 record at the front of the ROM list.
                    const auto kind=type & 0x1F;
                    const auto action=native->memory[0x317+16*slot];
                    if (native->memory[0x316+16*slot]==0 || (kind==0x17 && action==0)) continue;
                    if (kind==0x11 && (native->memory[0x4AA] & 0x80)==0) continue;
                    if (kind==0x12 && action!=4) continue;
                    native->memory[0x238]=reference->memory[0x238]=static_cast<std::uint8_t>(native->memory[0x311+16*slot]-2);
                    native->memory[0x23B]=reference->memory[0x23B]=static_cast<std::uint8_t>(native->memory[0x312+16*slot]-2);
                    break;
                }
            }
            const auto incoming=static_cast<std::uint8_t>(tick*11);
            const auto shot_x=scene.advance_pan_zoom_shot_frame(*native,incoming);
            if (!shot_x) throw std::runtime_error("room69 shot rejected variant/tick "+std::to_string(variant)+"/"+std::to_string(tick));
            std::uint8_t expected_shot=0; run_rom(*reference,0xAF00,nullptr,&expected_shot,incoming);
            compare(*native,*reference,"room69 shot variant/tick "+std::to_string(variant)+"/"+std::to_string(tick));
            expect(*shot_x==expected_shot);
            const auto object_x=scene.advance_pan_zoom_objects(*native);
            if (!object_x) throw std::runtime_error("room69 objects rejected variant/tick "+std::to_string(variant)+"/"+std::to_string(tick));
            std::uint8_t expected_objects=0; run_rom(*reference,0x8D00,nullptr,&expected_objects,expected_shot);
            compare(*native,*reference,"room69 object variant/tick "+std::to_string(variant)+"/"+std::to_string(tick));
            expect(*object_x==expected_objects);
            RoomCodeZeroActionManager renderer; renderer.import_legacy_state(*native);
            renderer.render_bank_six_objects(*native,2,0x13);
            run_rom(*reference,0xC309,nullptr,nullptr,expected_objects);
            compare(*native,*reference,"room69 renderer variant/tick "+std::to_string(variant)+"/"+std::to_string(tick));
            if (variant!=0) {
                native->mapped=reference->mapped=2;
                native->memory[0xFB]=reference->memory[0xFB]=2;
                const auto variant_x=scene.advance_bank_two_special_variant(*native,incoming);
                expect(variant_x.has_value());
                std::uint8_t expected_variant=0;
                run_rom(*reference,0x8488,nullptr,&expected_variant,incoming);
                compare(*native,*reference,"room69 live variant"); expect(*variant_x==expected_variant);
                const auto countdown_x=scene.advance_bank_two_special_countdown(*native,*variant_x);
                expect(countdown_x.has_value());
                run_rom(*reference,0x8938,nullptr,&expected_variant,expected_variant);
                compare(*native,*reference,"room69 variant/countdown"); expect(*countdown_x==expected_variant);
                native->mapped=reference->mapped=1;
                native->memory[0xFB]=reference->memory[0xFB]=1;
            }
            if (native->memory[0x301]>5) ++expanded;
        }
        expect(fired==32);
        if (variant<3) expect(expanded!=0);
    }
}

void check_bank_one_special_objects(const MemoryBus& seed) {
    const auto prepare = [&](std::uint8_t type, unsigned count) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0]=0x10; native->memory[1]=3; native->memory[0x35]=0;
        native->memory[0x301]=static_cast<std::uint8_t>(count); native->memory[0x300]=2;
        native->memory[0x4AD]=0; native->memory[0x4AA]=0;
        for (unsigned slot=0;slot<15;++slot) {
            native->memory[0x310+16*slot]=0xD7; native->memory[0x315+16*slot]=0;
        }
        native->memory[0x310]=type; native->memory[0x317]=0; native->memory[0x318]=0;
        native->memory[0x319]=3; native->memory[0x31A]=0xFC; native->memory[0x31B]=0x50;
        native->memory[0x31C]=0; native->memory[0x31D]=0; native->memory[0x31E]=0;
        return native;
    };
    const auto compare_special = [](MemoryBus& native) {
        const auto type=native.memory[0x310] & 0x3F;
        const auto target=type==1 ? 0x8DFF : type==0x12 ? 0xA0AB : type==0x15 ? 0xA686 : 0xA71D;
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object(native,0xA7);
        if (!x) throw std::runtime_error("declined special object type/action/stage/wait/count/variant/rng " +
            std::to_string(type)+"/"+std::to_string(reference->memory[0x317])+"/"+
            std::to_string(reference->memory[0x31E])+"/"+std::to_string(reference->memory[0x318])+"/"+
            std::to_string(reference->memory[0x301])+"/"+std::to_string(reference->memory[0x4AA])+"/"+
            std::to_string(reference->memory[0x108]));
        std::uint8_t expected_x=0; run_rom(*reference,static_cast<std::uint16_t>(target),nullptr,&expected_x,0xA7);
        compare(native,*reference,"special object type/stage/action "+std::to_string(type)+"/"+
            std::to_string(reference->memory[0x31E])+"/"+std::to_string(reference->memory[0x317]));
        expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned address=0;address<10;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x140;address<0x160;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x310;address<0x400;++address) expect(exported->memory[address]==native.memory[address]);
        for (const unsigned address : {0x35,0x108,0x301,0x4AA,0x4AB,0x4AC,0x4AD})
            expect(exported->memory[address]==native.memory[address]);
    };
    for (unsigned counter=0;counter<256;++counter)
    for (const std::uint8_t delay : {0,1,0xFF})
    for (const std::uint8_t region : {0,1,0x80,0xFF})
    for (const unsigned count : {1,5}) {
        auto native=prepare(0xC1,count); native->memory[0x31C]=delay;
        native->memory[0x31D]=static_cast<std::uint8_t>(counter); native->memory[0x31E]=region;
        compare_special(*native);
    }
    constexpr unsigned limits[]{23,18,23,17,13};
    for (unsigned action=0;action<5;++action)
    for (unsigned stage=0;stage<=limits[action];++stage)
    for (const std::uint8_t wait : {0,1,0xFF})
    for (const std::uint8_t variant : {0,1,2,3,0x80,0x83})
    for (const unsigned count : {1,11,12,15})
    for (const std::uint8_t rng : {0,0x1F,0xFF})
    for (const std::uint8_t active : {0,1}) {
        if (wait!=0 && stage>=limits[action]) continue; // Waiting stages precede the terminal count.
        auto native=prepare(0xD2,count); native->memory[0x317]=static_cast<std::uint8_t>(action);
        native->memory[0x31E]=static_cast<std::uint8_t>(stage); native->memory[0x318]=wait;
        native->memory[0x4AA]=variant; native->memory[0x108]=rng; native->memory[0x4AD]=active;
        compare_special(*native);
    }
    for (unsigned rng=0;rng<256;++rng)
    for (const std::uint8_t variant : {0,1,2,3,4,6,0x80,0x83,0xFF})
    for (const std::uint8_t side : {0,0x80})
    for (const unsigned count : {1,12}) {
        auto native=prepare(0xD2,count); native->memory[0x317]=4; native->memory[0x31E]=12;
        native->memory[0x108]=static_cast<std::uint8_t>(rng); native->memory[0x4AA]=variant;
        native->memory[0x31C]=side; compare_special(*native);
    }
    for (unsigned counter=0;counter<256;++counter)
    for (const std::uint8_t action : {0,2})
    for (const std::uint8_t variant : {0,1,3,0x80,0x83}) {
        auto native=prepare(0xD2,1); native->memory[0x317]=action; native->memory[0x31E]=22;
        native->memory[0x4AC]=static_cast<std::uint8_t>(counter); native->memory[0x4AA]=variant;
        compare_special(*native);
    }
    for (const std::uint8_t action : {0,1,2})
    for (unsigned stage=0;stage<=2;++stage)
    for (const std::uint8_t wait : {0,1,0xFF})
    for (unsigned rng=0;rng<256;++rng)
    for (const unsigned count : {1,11,12,15})
    for (const std::uint8_t active : {0,1}) {
        if (wait!=0 && stage>=2) continue;
        auto native=prepare(0xD5,count); native->memory[0x317]=action;
        native->memory[0x31E]=static_cast<std::uint8_t>(stage); native->memory[0x318]=wait;
        native->memory[0x108]=static_cast<std::uint8_t>(rng); native->memory[0x4AD]=active;
        compare_special(*native);
    }
    for (const std::uint8_t frame : {0,1})
    for (const std::uint8_t action : {0,2,4,6})
    for (unsigned step=0;step<=0x20;++step)
    for (const std::uint8_t variant : {0,4,0x84})
    for (const std::uint8_t type : {0x56,0xD6})
    for (const unsigned count : {1,5})
    for (const std::uint8_t anchor : {0,0x7F,0xFF}) {
        auto native=prepare(type,count); native->memory[0x317]=action;
        native->memory[0x318]=static_cast<std::uint8_t>(step); native->memory[0x10]=frame;
        native->memory[0x4AA]=variant; native->memory[0x31D]=anchor;
        native->memory[0x31C]=0xFF; native->memory[0x31E]=0xFE;
        compare_special(*native);
    }
}

void check_bank_one_impact_dispatch(const MemoryBus& seed) {
    const auto prepare = [&](unsigned count) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        native->memory[0x35]=0; native->memory[0x300]=2;
        native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x3A]=native->memory[0x3B]=native->memory[0x10]=0;
        for (unsigned slot=0;slot<15;++slot) {
            native->memory[0x310+16*slot]=0xD7; native->memory[0x315+16*slot]=0;
            native->memory[0x31C+16*slot]=1; native->memory[0x31D+16*slot]=0xFF;
        }
        return native;
    };
    const auto compare_dispatch = [](MemoryBus& native) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_objects(native); expect(x.has_value());
        std::uint8_t expected_x=0; run_rom(*reference,0x8D00,nullptr,&expected_x,0xA7);
        compare(native,*reference,"impact allocation/dispatch"); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x140;a<0x160;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
        expect(exported->memory[0x35]==native.memory[0x35] && exported->memory[0x301]==native.memory[0x301]);
    };
    for (unsigned fine=0;fine<256;++fine)
    for (const std::uint8_t coarse : {0,1,3,0xFF})
    for (const std::uint8_t vertical : {0,0x4E,0xFF}) {
        auto native=prepare(0); native->memory[0x18]=coarse;
        native->memory[0x19]=static_cast<std::uint8_t>(fine); native->memory[0x1A]=vertical;
        compare_dispatch(*native);
    }
    for (unsigned count=1;count<=15;++count)
    for (const std::uint8_t fine : {0,0x4F,0x50,0xFF})
    for (const std::uint8_t coarse : {0,1,3,0xFF})
    for (const std::uint8_t vertical : {0,0x4E,0xFF})
    for (const unsigned old_marker : {0,1,2}) {
        auto native=prepare(count); native->memory[0x18]=coarse;
        native->memory[0x19]=fine; native->memory[0x1A]=vertical;
        if (old_marker!=0) {
            const unsigned slot=old_marker==1 ? 0 : count-1;
            native->memory[0x310+16*slot]=0xC1; native->memory[0x35]=1;
        }
        compare_dispatch(*native);
    }
    for (const std::uint8_t type : {0x56,0xD6})
    for (const unsigned old_marker : {0,1,2})
    for (const std::uint8_t action : {4,6})
    for (const std::uint8_t variant : {0,4,0x84}) {
        auto native=prepare(5); native->memory[0x17]=0x69;
        native->memory[0x330]=type; native->memory[0x337]=action; native->memory[0x338]=0x20;
        native->memory[0x4AA]=variant;
        if (old_marker!=0) {
            const unsigned slot=old_marker==1 ? 0 : 4;
            native->memory[0x310+16*slot]=0xC1; native->memory[0x35]=1;
        }
        compare_dispatch(*native);
    }
    // Connected group: the parent creates children; the same dispatcher
    // advances their trajectories, conversion/removal and palette lifecycle.
    for (const std::uint8_t anchor : {0x80,0xFC}) {
        auto native=prepare(1); native->memory[0x17]=0x69;
        native->memory[0x310]=0xD2; native->memory[0x317]=4;
        native->memory[0x318]=0; native->memory[0x31E]=5;
        native->memory[0x319]=3; native->memory[0x31A]=anchor; native->memory[0x31B]=0x50;
        native->memory[0x18]=3; native->memory[0x19]=0; native->memory[0x1A]=0x20;
        native->memory[0x4AA]=0; native->memory[0x4AD]=0;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        for (unsigned tick=0;tick<100;++tick) {
            native->writes.clear(); reference->writes.clear();
            native->memory[0x10]=reference->memory[0x10]=static_cast<std::uint8_t>(tick);
            const auto x=scene.advance_pan_zoom_objects(*native); expect(x.has_value());
            std::uint8_t expected_x=0; run_rom(*reference,0x8D00,nullptr,&expected_x);
            compare(*native,*reference,"connected burst/impact tick "+std::to_string(tick)); expect(*x==expected_x);
            if (tick==0) expect(native->memory[0x301]==5 && native->memory[0x4AD]==1);
        }
        expect(native->memory[0x301]==1 && native->memory[0x4AD]==0 && native->memory[0x35]==0);
    }
}

void check_bank_one_impact_guards_and_palette(const MemoryBus& seed) {
    // Check every descriptor byte against actual $C4EB instructions, including
    // the intermediate high-byte stores that the former native hook hid.
    for (unsigned descriptor=0;descriptor<256;++descriptor) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x17]=0x50;
        native->bank_two[0x3B0C]=static_cast<std::uint8_t>(descriptor);
        native->bank_two[0x3B0D]=static_cast<std::uint8_t>(descriptor ^ 0xFF);
        auto reference=std::make_unique<MemoryBus>(*native);
        RoomManager rooms; rooms.import_legacy_state(*native); rooms.load_palette(*native);
        std::uint8_t expected_x=0; run_rom(*reference,0xC4EB,nullptr,&expected_x);
        compare(*native,*reference,"palette descriptor "+std::to_string(descriptor)); expect(expected_x==0x20);
    }
    for (unsigned invalid=0;invalid<3;++invalid) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0]=0x10; native->memory[1]=3; native->memory[0x301]=1;
        native->memory[0x310]=0xD6; native->memory[0x317]=4; native->memory[0x318]=0x20;
        native->memory[0x10]=0; native->memory[0x4AA]=0; native->memory[0x35]=0;
        if (invalid==0) { native->memory[0x35]=1; native->memory[0x330]=0xC1; }
        if (invalid==1) {
            native->memory[0x310]=0xD2; native->memory[0x318]=0; native->memory[0x31E]=5;
            native->memory[0x4AD]=0; native->bank_one[0x3224]=0; native->bank_one[0x3225]=0x20;
        }
        if (invalid==2) {
            native->memory[0x310]=0xC1; native->memory[0x31C]=0; native->memory[0x31D]=8;
            native->memory[0x320]=0xCB; native->memory[0x330]=0xD7; native->memory[0x301]=3;
        }
        if (invalid==0) {
            // An old physical marker outside the live count is a defined
            // replacement case, now handled by the same typed compactor.
            auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
            const auto result=scene.advance_pan_zoom_object(*native,0);
            std::uint8_t expected_x=0; run_rom(*reference,0xA71D,nullptr,&expected_x,0);
            expect(result && *result==expected_x);
            compare(*native,*reference,"ordinary actor replaces stale physical marker");
            continue;
        }
        const auto before=native->memory;
        SceneController scene;
        const auto result=invalid==2 ? scene.advance_pan_zoom_objects(*native)
                                    : scene.advance_pan_zoom_object(*native,0);
        expect(!result && native->writes.empty() && native->memory==before && native->hardware_reads==0);
        expect(native->mapped==1);
    }
}

void check_shot_stream_sources(const MemoryBus& seed) {
    unsigned prefixes=0, interrupts=0, rejected=0;
    const auto select_stream = [](MemoryBus& bus, std::uint8_t stage, std::uint16_t source) {
        const unsigned index=static_cast<std::uint8_t>(stage<<1);
        bus.bank_one[0x314A+index]=static_cast<std::uint8_t>(source);
        bus.bank_one[0x314B+index]=static_cast<std::uint8_t>(source>>8);
    };
    const auto prepare = [&](std::uint16_t source, std::uint8_t stage,
                              std::uint8_t count, std::uint8_t anchor, bool mutable_source) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=1;
        if (mutable_source) {
            const unsigned storage=source<0x2000 ? source&0x7FF : source;
            for (unsigned i=0;i<256;++i)
                bus->memory[storage+i]=static_cast<std::uint8_t>(count+37*i);
            bus->memory[storage]=count; bus->memory[storage+1]=7;
        }
        bus->memory[0xFB]=1; bus->memory[0x14]=0x13;
        bus->memory[0x490]=1; bus->memory[0x491]=static_cast<std::uint8_t>(stage-1);
        bus->memory[0x492]=1; bus->memory[0x493]=anchor;
        bus->memory[0x494]=static_cast<std::uint8_t>(anchor^0xFF);
        select_stream(*bus,stage,source);
        return bus;
    };
    const auto compare_prefix = [&](MemoryBus& native, std::uint16_t source) {
        auto reference=std::make_unique<MemoryBus>(native); reference->mirror_cpu_ram=true;
        SceneController scene; const auto x=scene.advance_pan_zoom_shot_animation(native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xB013,nullptr,&expected_x,0xA7);
        compare(native,*reference,"shot stream source "+std::to_string(source));
        expect(*x==expected_x && native.hardware_reads==0 && native.controller_reads==0);
        SceneController restored; restored.restore(scene.snapshot());
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        for (unsigned i=0;i<4;++i) expect(exported->memory[i]==native.memory[i]);
        for (unsigned i=0x200;i<0x300;++i) expect(exported->memory[i]==native.memory[i]);
        for (unsigned i=0x490;i<0x495;++i) expect(exported->memory[i]==native.memory[i]);
        ++prefixes;
    };
    for (const std::uint16_t source : {0x0200,0x0230,0x0250,0x02FE,0x0300,
            0x0490,0x0491,0x0492,0x0493,0x0600,0x0E00,0x1600,0x1E00,0x6000,0x7F00})
    for (unsigned count=0;count<256;++count)
    for (const std::uint8_t stage : {0,1,3,0x80,0xFF})
    for (const std::uint8_t anchor : {0,0xFF}) {
        auto native=prepare(source,stage,static_cast<std::uint8_t>(count),anchor,true);
        compare_prefix(*native,source);
    }
    // Original vector/code bytes are read as data; do not patch them.
    for (const std::uint16_t source : {0x7FFF,0xFF00,0xFF80,0xFFFE,0xFFFF,0})
    for (unsigned stage=0;stage<256;++stage) {
        if (stage==4) continue; // B013 ends the animation instead of rendering.
        for (const std::uint8_t anchor : {0,0xFF}) {
            auto native=prepare(source,static_cast<std::uint8_t>(stage),0,anchor,false);
            compare_prefix(*native,source);
        }
    }
    for (const std::uint16_t source : {0x0200,0x0250,0x0600,0x0E00,0x1E00,0x6000,0xFFFE,0xFFFF})
    for (const std::uint8_t anchor : {0,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mirror_cpu_ram=true;
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=0x50; native->memory[0x38]=0xC8;
        native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick=0;native->memory[0x14]!=0x13;++tick)
            expect(tick<32 && scene.try_advance_bank_two_interrupt(*native,calls));
        if (source<0x8000) {
            const unsigned storage=source<0x2000 ? source&0x7FF : source;
            const std::array<std::uint8_t,10> data{{2,1,0,7,0,0,1,8,0,1}};
            for (unsigned i=0;i<data.size();++i) native->memory[storage+i]=data[i];
        }
        native->memory[0x490]=1; native->memory[0x491]=0; native->memory[0x492]=1;
        native->memory[0x493]=anchor; native->memory[0x494]=anchor;
        for (unsigned stage=1;stage<=3;++stage) select_stream(*native,stage,source);
        native->use_controller_samples=true;
        std::uint8_t cpu_x=0xA7;
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,
                "shot stream full interrupt "+std::to_string(source)+"/"+std::to_string(tick)).cpu_x;
            ++interrupts;
        }
    }
    for (const std::uint16_t source : {0x2000,0x3FFF,0x4016,0x5FFD,0x0100,0x0900,0x1FFE,0x1FFC}) {
        auto native=prepare(source,1,0,0,false);
        native->memory[0x7FC]=native->memory[0x7FD]=native->memory[0x7FE]=native->memory[0x7FF]=2;
        const auto before=native->memory;
        SceneController scene; const auto x=scene.advance_pan_zoom_shot_animation(*native,0xA7);
        expect(!x && native->memory==before && native->writes.empty() &&
            native->hardware_reads==0 && native->controller_reads==0);
        ++rejected;
    }
    std::printf("%u shot-stream prefixes and %u complete interrupts matched ROM; %u atomic rejections\n",
        prefixes,interrupts,rejected);
}

void check_pan_zoom_script_sources(const MemoryBus& seed) {
    unsigned prefixes=0, handlers=0, interrupts=0, rejected=0;
    auto source_seed=std::make_unique<MemoryBus>(seed);
    for (unsigned i=0x6000;i<0x8000;++i)
        source_seed->memory[i]=static_cast<std::uint8_t>(i*37+11);
    const auto prepare = [&](std::uint16_t source, std::uint8_t stage, std::uint8_t frame) {
        auto bus=std::make_unique<MemoryBus>(*source_seed); bus->mapped=1;
        bus->memory[0xFB]=1; bus->memory[0x14]=0x13;
        bus->memory[0]=0x10; bus->memory[1]=3;
        bus->memory[2]=static_cast<std::uint8_t>(source);
        bus->memory[3]=static_cast<std::uint8_t>(source>>8);
        bus->memory[0x31E]=stage; bus->memory[0x10]=frame;
        return bus;
    };
    const auto check_prefix = [&](std::uint16_t source, std::uint8_t stage,
                                  std::uint8_t frame, bool countdown) {
        auto native=prepare(source,stage,frame);
        auto reference=std::make_unique<MemoryBus>(*native); reference->mirror_cpu_ram=true;
        SceneController scene;
        const auto x=scene.advance_pan_zoom_object_script(*native,0xA7,countdown);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,countdown ? 0x9ABA : 0xA957,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"script CPU source "+std::to_string(source)+
            " stage "+std::to_string(stage));
        expect(*x==expected_x && native->hardware_reads==0 && native->controller_reads==0);
        auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
        for (unsigned i=0;i<10;++i) expect(exported->memory[i]==native->memory[i]);
        for (unsigned i=0x310;i<0x320;++i) expect(exported->memory[i]==native->memory[i]);
        ++prefixes;
    };
    // Whole 256-byte source windows outside CPU-stack RAM: all four mirrors.
    for (unsigned mirror=0;mirror<0x2000;mirror+=0x800)
    for (unsigned base=0;base<=0x700;++base) {
        if (base!=0 && base<0x200) continue;
        for (const std::uint8_t stage : {0,1,63,64,127,255})
        for (const bool countdown : {false,true})
            check_prefix(static_cast<std::uint16_t>(mirror+base),stage,
                static_cast<std::uint8_t>(base+stage),countdown);
    }
    for (const std::uint16_t source : {0x6000,0x60FF,0x7F00,0x7FFF,0xFFFE,0xFFFF})
    for (unsigned stage=0;stage<256;++stage)
    for (const bool countdown : {false,true})
        check_prefix(source,static_cast<std::uint8_t>(stage),
            static_cast<std::uint8_t>(stage*17),countdown);
    // Graphic reads at $04 must observe the ASL mask stores on their reread.
    for (unsigned source=0;source<16;++source)
    for (const std::uint8_t stage : {0,1,64})
    for (const std::uint8_t frame : {0,1,0xFF})
    for (const bool countdown : {false,true})
        check_prefix(static_cast<std::uint16_t>(source),stage,frame,countdown);

    // A060 selects a mutable script through its action table. Execute the
    // original complete handler, including stage load, movement and projection.
    for (const std::uint16_t source : {0x030F,0x0316,0x0317,0x0600,0x0E00,0x6000})
    for (const std::uint8_t stage : {0,1,63,64,255})
    for (const std::uint8_t frame : {0,1,0xFF}) {
        auto native=prepare(source,stage,frame);
        native->memory[0x301]=1; native->memory[0x310]=0xD1;
        // Source $0316 reads duration from action $0317 and then graphic
        // from wait $0318. Use action one so loading writes a new value.
        const std::uint8_t action=source==0x0316 ? 1 : 0;
        native->memory[0x317]=action; native->memory[0x318]=0;
        // Completion may reset action to zero and reselect the same script.
        for (unsigned selector=0;selector<=action;++selector) {
            native->bank_one[0x209D + 2*selector]=static_cast<std::uint8_t>(source);
            native->bank_one[0x209E + 2*selector]=static_cast<std::uint8_t>(source>>8);
        }
        auto reference=std::make_unique<MemoryBus>(*native); reference->mirror_cpu_ram=true;
        SceneController scene; const auto x=scene.advance_pan_zoom_object(*native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xA060,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"mutable script complete A060 handler");
        expect(*x==expected_x); ++handlers;
    }
    for (const std::uint16_t source : {0x0600,0x0E00,0x1600,0x1E00,0x6000}) {
        auto native=std::make_unique<MemoryBus>(seed);
        native->mirror_cpu_ram=true;
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=0x50; native->memory[0x38]=0xC8;
        native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick=0;native->memory[0x14]!=0x13;++tick)
            expect(tick<32 && scene.try_advance_bank_two_interrupt(*native,calls));
        native->memory[0x301]=1;
        for (unsigned i=0;i<16;++i) native->memory[0x310+i]=0;
        native->memory[0x310]=0xD1; native->memory[0x31A]=0x60; native->memory[0x31B]=0x40;
        const unsigned storage=source<0x2000 ? source&0x7FF : source;
        const std::array<std::uint8_t,5> script{{1,2,0,1,0}};
        for (unsigned i=0;i<script.size();++i) native->memory[storage+i]=script[i];
        native->bank_one[0x209D]=static_cast<std::uint8_t>(source);
        native->bank_one[0x209E]=static_cast<std::uint8_t>(source>>8);
        native->use_controller_samples=true;
        std::uint8_t cpu_x=0xA7;
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,
                "RAM pan/zoom script interrupt "+std::to_string(source)+"/"+std::to_string(tick)).cpu_x;
            ++interrupts;
        }
    }
    for (const std::uint16_t source : {0x2000,0x3FFF,0x4014,0x4016,0x5FFD,0x0100,0x0900,0x1FFC,0x1FFD}) {
        auto native=prepare(source,0,0);
        // Force movement so the late boundary operands are actually read.
        native->memory[0x7FD]=native->memory[0x7FE]=native->memory[0x7FF]=0;
        const auto before=native->memory;
        SceneController scene; const auto x=scene.advance_pan_zoom_object_script(*native,0xA7,true);
        expect(!x && native->memory==before && native->writes.empty() &&
            native->hardware_reads==0 && native->controller_reads==0);
        ++rejected;
    }
    std::printf("%u pan/zoom script prefixes, %u complete handlers and %u interrupts matched ROM; %u atomic source rejections\n",
        prefixes,handlers,interrupts,rejected);
}

void check_bank_one_scripts(const MemoryBus& seed) {
    const auto prepare = [&](unsigned slot) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0]=static_cast<std::uint8_t>(0x10+16*slot); native->memory[1]=3;
        native->memory[2]=0; native->memory[3]=0xB8;
        for (unsigned i=0;i<256;++i) native->bank_one[0x3800+i]=static_cast<std::uint8_t>(i*37+11);
        return native;
    };
    const auto compare_script = [](MemoryBus& native, bool countdown) {
        auto reference=std::make_unique<MemoryBus>(native); SceneController scene;
        const auto x=scene.advance_pan_zoom_object_script(native,0xA7,countdown);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,countdown ? 0x9ABA : 0xA957,nullptr,&expected_x,0xA7);
        compare(native,*reference,"object script stage/frame "+std::to_string(native.memory[0x31E])+"/"+std::to_string(native.memory[0x10]));
        expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native.memory[a]);
    };
    for (unsigned stage=0;stage<256;++stage)
    for (unsigned frame=0;frame<256;++frame)
    for (const bool countdown : {false,true}) {
        const unsigned slot=stage%15; auto native=prepare(slot);
        native->memory[0x31E + 16*slot]=static_cast<std::uint8_t>(stage);
        native->memory[0x10]=static_cast<std::uint8_t>(frame);
        compare_script(*native,countdown);
    }
    for (unsigned dx=0;dx<256;++dx)
    for (unsigned x=0;x<256;++x) {
        auto native=prepare(0); native->memory[0x31E]=1;
        native->memory[0x31A]=static_cast<std::uint8_t>(x);
        native->memory[0x319]=static_cast<std::uint8_t>(x | 0xFC);
        native->bank_one[0x3805]=0; native->bank_one[0x3806]=0;
        native->bank_one[0x3807]=static_cast<std::uint8_t>(dx); native->bank_one[0x3808]=0xFA;
        compare_script(*native,true);
    }
}

void check_bank_one_script_handlers(const MemoryBus& seed) {
    for (const std::uint8_t type : {0x0C,0x10,0x11,0x17})
    for (unsigned stage=0;stage<256;++stage)
    for (const std::uint8_t action : {0,1})
    for (const std::uint8_t remove : {0,1})
    for (const unsigned slot : {0,13}) {
        const unsigned count=type==0x10 ? 9 : type==0x0C ? 5 : 1;
        for (const std::uint8_t wait : {0,1,2,0xFF}) {
            if (wait!=0 && stage>=count) continue;
            auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
            native->memory[0xFB]=1; native->memory[0x14]=0x13;
            native->memory[0]=static_cast<std::uint8_t>(0x10+16*slot); native->memory[1]=3;
            native->memory[0x301]=static_cast<std::uint8_t>(slot+1);
            native->memory[0x310+16*slot]=static_cast<std::uint8_t>(type | 0xC0);
            native->memory[0x315+16*slot]=0; native->memory[0x317+16*slot]=action;
            native->memory[0x318+16*slot]=wait; native->memory[0x31C+16*slot]=remove;
            native->memory[0x31E + 16*slot]=static_cast<std::uint8_t>(stage);
            native->memory[0x10]=static_cast<std::uint8_t>(stage*13);
            auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
            const auto x=scene.advance_pan_zoom_object(*native,0xA7);
            expect(x.has_value()); std::uint8_t expected_x=0;
            const auto target=type==0x0C ? 0x9E98 : type==0x10 ? 0xA007 : type==0x11 ? 0xA060 : 0xA953;
            run_rom(*reference,static_cast<std::uint16_t>(target),nullptr,&expected_x,0xA7);
            compare(*native,*reference,"script handler type/stage "+std::to_string(type)+"/"+std::to_string(stage));
            expect(*x==expected_x);
            auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
            for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native->memory[a]);
            for (unsigned a=0x310;a<0x400;++a) expect(exported->memory[a]==native->memory[a]);
            expect(exported->memory[0x301]==native->memory[0x301]);
        }
    }
}

void check_bank_one_object_dispatch(const MemoryBus& seed) {
    for (unsigned count=0;count<=15;++count)
    for (unsigned rotor=0;rotor<256;++rotor)
    for (const bool mixed : {false,true}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x17]=(rotor & 1) ? 0x69 : 0x50;
        native->memory[0x3A]=1; native->memory[0x3B]=0;
        native->memory[0x10]=static_cast<std::uint8_t>(rotor);
        native->memory[0x301]=static_cast<std::uint8_t>(count); native->memory[0x300]=2;
        native->memory[0x303]=static_cast<std::uint8_t>(rotor);
        constexpr std::uint8_t types[]{0xCC,0xD0,0xD1,0xD7};
        for (unsigned slot=0;slot<15;++slot) {
            const auto type=mixed ? types[slot%4] : 0xD7;
            native->memory[0x310+16*slot]=static_cast<std::uint8_t>(type);
            native->memory[0x314+16*slot]=4; native->memory[0x315+16*slot]=0;
            native->memory[0x317+16*slot]=1; native->memory[0x318+16*slot]=0;
            native->memory[0x31C+16*slot]=1;
            native->memory[0x31E + 16*slot]=type==0xCC ? 4 : type==0xD0 ? 8 : 0;
        }
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        const auto x=scene.advance_pan_zoom_objects(*native);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0x8D00,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"full object dispatch count/rotor "+std::to_string(count)+"/"+std::to_string(rotor));
        expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned a=0;a<10;++a) expect(exported->memory[a]==native->memory[a]);
        for (unsigned a=0x300;a<0x400;++a) if (a<0x306 || a>=0x310)
            expect(exported->memory[a]==native->memory[a]);
    }
}

void check_bank_one_script_guards_and_lifecycle(const MemoryBus& seed) {
    const auto prepare = [&]() {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        native->memory[0]=0x10; native->memory[1]=3; native->memory[0x301]=1;
        native->memory[0x300]=2; native->memory[0x3A]=1; native->memory[0x3B]=0;
        native->memory[0x310]=0xD7; native->memory[0x315]=0; native->memory[0x318]=1;
        native->memory[0x317]=0; native->memory[0x31E]=0;
        return native;
    };
    for (unsigned invalid=0;invalid<11;++invalid) {
        auto native=prepare(); SceneController scene; std::optional<std::uint8_t> result;
        if (invalid==0) native->memory[0x310]=0xCB;
        if (invalid==1) { native->memory[0x301]=16; native->memory[0x300]=0xCB; }
        if (invalid==3) {
            native->memory[0x310]=0xD1; native->bank_one[0x209D]=2; native->bank_one[0x209E]=0x20;
        }
        if (invalid==4) {
            // The first handler queues its stage-four sound in preflight.
            // A later unsupported handler must still leave production untouched.
            native->memory[0x310]=0xD0; native->memory[0x318]=0; native->memory[0x31E]=3;
            native->memory[0x320]=0xCB; native->memory[0x301]=2;
        }
        if (invalid==5) {
            native->memory[0x3A]=0; native->memory[0x10]=0; native->memory[0x35]=1;
            native->memory[0x330]=0xC1; // Stale markers themselves are supported.
            native->unavailable_prg_address=0xBB0C; // Actual missing palette data.
        }
        if (invalid==6) { native->bank_one[0xDFD]=0; native->bank_one[0xDFE]=0; }
        if (invalid==9) native->memory[0x14]=3;
        if (invalid==10) { native->bank_one[0x322E]=0; native->bank_one[0x322F]=0x20; }
        if (invalid==2) {
            native->memory[0]=0x11;
            result=scene.advance_pan_zoom_object(*native,0);
        } else if (invalid==7 || invalid==8) {
            native->memory[2]=2; native->memory[3]=0x20;
            if (invalid==8) native->memory[0]=0;
            result=scene.advance_pan_zoom_object_script(*native,0,true);
        } else result=scene.advance_pan_zoom_objects(*native);
        expect(!result && native->writes.empty() && native->hardware_reads==0);
    }
    auto native=prepare(); native->memory[0x301]=4;
    constexpr std::uint8_t types[]{0xD7,0xD0,0xCC,0xD1};
    for (unsigned slot=0;slot<4;++slot) {
        native->memory[0x310+16*slot]=types[slot];
        native->memory[0x314+16*slot]=2; native->memory[0x315+16*slot]=0;
        native->memory[0x317+16*slot]=1; native->memory[0x318+16*slot]=4;
        native->memory[0x31C+16*slot]=1; native->memory[0x31E + 16*slot]=0;
    }
    native->memory[0x33E]=4; native->memory[0x338]=1;
    auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
    unsigned tick=0;
    do {
        native->writes.clear(); reference->writes.clear();
        native->memory[0x10]=reference->memory[0x10]=static_cast<std::uint8_t>(tick);
        const auto x=scene.advance_pan_zoom_objects(*native); expect(x.has_value());
        std::uint8_t expected_x=0; run_rom(*reference,0x8D00,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"connected script objects tick "+std::to_string(tick)); expect(*x==expected_x);
        expect(++tick<512);
    } while (native->memory[0x301]>2 || tick<32);
    expect(native->memory[0x310]==0x57 || native->memory[0x310]==0xD7);
    expect((native->memory[0x320] & 0x3F)==0x11 && native->memory[0x327]==0);
}

void check_hit_record_overflow(const MemoryBus& seed) {
    unsigned compared=0;
    for (const std::uint8_t room : {0x50,0x69})
    for (unsigned following_type=0;following_type<256;++following_type)
    for (const std::uint8_t x_offset : {0,3,7,0xFB,0xFC,0xFD,0xFE,0xFF})
    for (const std::uint8_t page : {0,3,0xFC,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=room;
        native->memory[0x301]=15;
        for (unsigned slot=0;slot<15;++slot) native->memory[0x314+16*slot]=0;
        native->memory[0x3F0]=room==0x69 ? 0xD3 : 0xC9;
        native->memory[0x3F4]=0x80; native->memory[0x3F6]=1;
        native->memory[0x400]=static_cast<std::uint8_t>(following_type);
        native->memory[0x409]=page; native->memory[0x40A]=x_offset;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; const auto result=scene.resolve_pan_zoom_object_hits(*native,0xA7);
        if (!result) throw std::runtime_error("last-slot hit rejected");
        std::uint8_t expected_x=0;
        run_rom(*reference,room==0x69 ? 0xAB27 : 0xAF6E,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"overflow hit "+std::to_string(room)+"/"+
            std::to_string(following_type)+"/"+std::to_string(x_offset)+"/"+std::to_string(page));
        expect(*result==expected_x && native->memory[0x301]==15);
        const auto& tail=scene.pan_zoom().state().overflow_record;
        for (unsigned offset=0;offset<16;++offset)
            expect(tail.byte(offset)==native->memory[0x400+offset]);
        SceneController restored; restored.restore(scene.snapshot());
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        for (unsigned address=0x3F0;address<0x410;++address)
            expect(exported->memory[address]==native->memory[address]);
        ++compared;
    }
    unsigned connected=0;
    for (const std::uint8_t room : {0x50,0x69})
    for (const std::uint8_t following_type : {0,0xD3})
    for (const std::uint8_t x_offset : {0,3,7,0xFB,0xFC,0xFD,0xFE,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed);
        for (unsigned address=0;address<0x800;++address) native->memory[address]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=room;
        native->memory[0x38]=0xC8; native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick=0;native->memory[0x14]!=0x13;++tick)
            expect(tick<32 && scene.try_advance_bank_two_interrupt(*native,calls));
        native->memory[0x301]=15;
        for (unsigned slot=0;slot<15;++slot) {
            for (unsigned offset=0;offset<16;++offset) native->memory[0x310+16*slot+offset]=0;
            native->memory[0x310+16*slot]=0x50; // Hidden, waiting hit effect.
            native->memory[0x314+16*slot]=2;
            native->memory[0x318+16*slot]=0xFF;
        }
        native->memory[0x3F0]=room==0x69 ? 0xD3 : 0xC9;
        native->memory[0x3F1]=0x40; native->memory[0x3F2]=0x60;
        native->memory[0x3F6]=1; native->memory[0x3FF]=0x22;
        native->memory[0x400]=following_type; native->memory[0x409]=0xFF;
        native->memory[0x40A]=x_offset;
        native->memory[0x490]=1; native->memory[0x492]=2;
        native->memory[0x238]=0x3E; native->memory[0x23B]=0x5E;
        native->memory[0x10D]=1; native->memory[0x4AA]=0x80; native->memory[0x4AB]=0;
        native->use_controller_samples=true;
        std::uint8_t cpu_x=0xA7;
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,"overflow full interrupt "+
                std::to_string(room)+"/"+std::to_string(following_type)+"/"+
                std::to_string(x_offset)+"/"+std::to_string(tick)).cpu_x;
            if (tick==0) expect(native->memory[0x400]==
                (room==0x50 || following_type==0xD3 ? 0xD0 : following_type));
            ++connected;
        }
    }
    for (unsigned reason=0;reason<2;++reason) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0x301]=reason==0 ? 16 : 15;
        for (unsigned slot=0;slot<15;++slot) native->memory[0x314+16*slot]=0;
        native->memory[0x3F0]=0xD3; native->memory[0x3F4]=0x80; native->memory[0x3F6]=1;
        if (reason==0) native->bank_one[0x2BA2]=0; // Changed target with an oversized count.
        if (reason==1) native->bank_one[0x2BA1]=0; // Changed $13 response word.
        const auto before=native->memory;
        SceneController scene;
        expect(!scene.resolve_pan_zoom_object_hits(*native,0xA7));
        expect(native->memory==before && native->writes.empty());
    }
    std::cout << compared << " overflow hit responses and " << connected << " connected interrupts matched ROM\n";
}

void check_split_header_aliases(const MemoryBus& seed) {
    unsigned compared = 0, allocations = 0;
    for (const unsigned count : {13,14,15})
    for (unsigned slot = 0; slot < count; ++slot)
    for (unsigned x = 0; x < 256; ++x)
    for (const std::uint8_t page : {0,3,0xFF}) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = 1;
        native->memory[0xFB] = 1; native->memory[0x14] = 0x13;
        native->memory[0x17] = 0x69; native->memory[0x4AA] = 0x80;
        native->memory[0x301] = static_cast<std::uint8_t>(count);
        for (unsigned offset = 0; offset < 10; ++offset)
            native->memory[0x306 + offset] = static_cast<std::uint8_t>(x + 17*offset);
        for (unsigned i = 0; i < 15; ++i) {
            native->memory[0x310 + 16*i] = 0x50;
            native->memory[0x314 + 16*i] = 0;
        }
        for (unsigned offset = 0; offset < 16; ++offset)
            native->memory[0x400 + offset] = static_cast<std::uint8_t>(x + 37*offset);
        const unsigned record = 0x310 + 16*slot;
        native->memory[record] = 0xD2;
        native->memory[record + 4] = 0x80;
        native->memory[record + 6] = 1;
        native->memory[record + 7] = 4;
        native->memory[record + 9] = page;
        native->memory[record + 10] = static_cast<std::uint8_t>(x);
        native->memory[record + 11] = static_cast<std::uint8_t>(x*13);
        auto reference = std::make_unique<MemoryBus>(*native);
        SceneController scene;
        const auto result = scene.resolve_pan_zoom_object_hits(*native, 0xA7);
        if (!result) throw std::runtime_error("split header responder rejected");
        std::uint8_t expected_x = 0;
        run_rom(*reference, 0xAB27, nullptr, &expected_x, 0xA7);
        compare(*native, *reference, "split header " + std::to_string(count) + "/" +
            std::to_string(slot) + "/" + std::to_string(x) + "/" + std::to_string(page));
        expect(*result == expected_x && *result == 0);
        expect(native->memory[0x301] == (count == 13 ? 14 : 0xFF));
        const auto& typed = scene.pan_zoom().state();
        expect(typed.object_count == native->memory[0x301] &&
               typed.render_class == native->memory[0x300] &&
               typed.object_handler == (native->memory[0x304] | (native->memory[0x305] << 8)));
        for (unsigned offset = 0; offset < 10; ++offset)
            expect(typed.object_header_work[offset] == native->memory[0x306 + offset]);
        SceneController restored; restored.restore(scene.snapshot());
        auto exported = std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        for (unsigned address = 0x300; address < 0x410; ++address)
            expect(exported->memory[address] == native->memory[address]);
        if (count>=14 && (slot==0 || slot==count-1) && (x==0 || x==255) && page==0) {
            native->writes.clear();
            compare_oam_allocation_prefix(*native,true);
            expect(native->memory[0x301]==0xFF);
            native->writes.clear();
            compare_hit_marking(*native,true);
            ++allocations;
        }
        ++compared;
    }
    unsigned shot_passes = 0;
    for (const unsigned count : {14,15})
    for (const unsigned slot : {0u,count - 1})
    for (const std::uint8_t x : {0,8,0xFF}) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = 1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0x301]=static_cast<std::uint8_t>(count);
        for (unsigned i=0;i<15;++i) {
            native->memory[0x310+16*i]=0x50;
            native->memory[0x314+16*i]=0;
        }
        const unsigned record=0x310+16*slot;
        native->memory[record]=0xD2; native->memory[record+1]=0x40;
        native->memory[record+2]=0x60; native->memory[record+4]=1;
        native->memory[record+6]=1; native->memory[record+7]=4;
        native->memory[record+10]=x; native->memory[record+15]=0x22;
        native->memory[0x490]=1; native->memory[0x491]=0; native->memory[0x492]=10;
        native->memory[0x497]=0; native->memory[0x10D]=1;
        native->memory[0x119]=0x80; native->memory[0x11C]=0x11;
        native->memory[0x238]=0x3E; native->memory[0x23B]=0x5E;
        native->memory[0x4AA]=0x80;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; const auto result=scene.advance_pan_zoom_shot_frame(*native,0xA7);
        if (!result) throw std::runtime_error("crowded split shot pass rejected");
        std::uint8_t expected_x=0; run_rom(*reference,0xAF00,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"crowded split complete shot pass");
        expect(*result==expected_x && native->memory[0x301]==0xFF);
        ++shot_passes;
    }
    for (unsigned reason=0;reason<2;++reason) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0x301]=reason==0 ? 16 : 14;
        for (unsigned slot=0;slot<15;++slot) native->memory[0x314+16*slot]=0;
        native->memory[0x3E0]=0xD2; native->memory[0x3E4]=0x80;
        native->memory[0x3E6]=1; native->memory[0x3E7]=4;
        if (reason==0) native->bank_one[0x2BA0]=0; // Changed target, not a count rejection.
        if (reason==1) native->bank_one[0x2B9F]=0; // Changed split response word.
        const auto before=native->memory;
        SceneController scene;
        expect(!scene.resolve_pan_zoom_object_hits(*native,0xA7));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0);
    }
    std::cout << compared << " split/header responses and " << shot_passes
              << " complete shot passes matched original ROM; " << allocations
              << " wrapped-count allocation and hit-marking continuations and 2 atomic rejections passed\n";
}

void check_room_collision_counts(const MemoryBus& seed) {
    unsigned matched = 0;
    constexpr std::array<std::uint16_t,8> entries{{
        0xFBE0,0xF804,0xFA47,0xFA8E,0xF984,0xFB00,0xFC1A,0xFD18
    }};
    const auto check = [&](MemoryBus& native, unsigned routine, bool stale_header_cache) {
        auto reference = std::make_unique<MemoryBus>(native);
        RoomCodeZeroActionManager actions; AudioSequenceManager audio;
        actions.import_legacy_state(native); audio.import_legacy_state(native);
        if (stale_header_cache) {
            auto state = actions.state();
            state.object_x[15] = static_cast<std::uint8_t>(state.object_dispatch_cursor ^ 0xFF);
            actions.restore(state);
        }
        switch (routine) {
        case 0: actions.clear_object_contact_flags(native); break;
        case 1: actions.scan_object_collisions(native); break;
        case 2: actions.resolve_object_hits(native,audio); break;
        case 3: actions.advance_object_hit_reactions(native); break;
        case 4: actions.resolve_player_damage(native,audio); break;
        case 5: actions.advance_room_code_zero(native,audio,native.memory[0x10]); break;
        case 6: actions.advance_room_code_one(native,audio,native.memory[0x10]); break;
        case 7: actions.advance_room_code_two(native,audio,native.memory[0x10]); break;
        }
        run_rom(*reference,entries[routine],nullptr,nullptr,0xA7,nullptr,0,nullptr,
            false,false,false,2000000);
        const auto label = "room collision routine/count/case " + std::to_string(routine) + "/" +
            std::to_string(reference->memory[0x301]) + "/" + std::to_string(matched);
        compare(native,*reference,label);
        auto exported = std::make_unique<MemoryBus>(); RoomCodeZeroActionManager resumed;
        resumed.restore(actions.state()); resumed.export_legacy_state(*exported);
        for (unsigned address = 0x300; address < 0x500; ++address)
            if (exported->memory[address] != native.memory[address])
                throw std::runtime_error(label + " lost retained byte " + std::to_string(address));
        for (unsigned address = 0x119; address <= 0x127; ++address)
            if (address != 0x11D) // Unowned gap after the primary hitbox.
                expect(exported->memory[address] == native.memory[address]);
        ++matched;
    };
    for (unsigned routine = 0; routine < entries.size(); ++routine)
    for (unsigned count = 0; count < 256; ++count)
    for (unsigned pattern = 0; pattern < 12; ++pattern) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = 0;
        for (unsigned address = 0; address < 0x800; ++address)
            native->memory[address] = static_cast<std::uint8_t>(address*37 + pattern*17);
        native->memory[0xFB] = 0; native->memory[0x14] = 3;
        native->memory[0x301] = static_cast<std::uint8_t>(count);
        native->memory[0x302] = static_cast<std::uint8_t>(pattern*23);
        native->memory[0x10] = static_cast<std::uint8_t>(pattern);
        native->memory[0x114] = pattern == 11 ? 1 : 0;
        native->memory[0x115] = pattern == 10 ? 1 : 0;
        native->memory[0x36] = static_cast<std::uint8_t>(pattern%5);
        native->memory[0x38] = static_cast<std::uint8_t>(pattern*19);
        for (unsigned hitbox = 0; hitbox < 3; ++hitbox) {
            native->memory[0x119+5*hitbox] = pattern < 4 ? 0 : static_cast<std::uint8_t>(0x80 >> hitbox);
            native->memory[0x11A+5*hitbox] = static_cast<std::uint8_t>(pattern*23);
            native->memory[0x11B+5*hitbox] = static_cast<std::uint8_t>(pattern*29);
            native->memory[0x11C+5*hitbox] = static_cast<std::uint8_t>(pattern*31);
            native->memory[0x11D+5*hitbox] = static_cast<std::uint8_t>(pattern*23);
        }
        for (unsigned slot = 0; slot < 16; ++slot) {
            const unsigned record = slot == 15 ? 0x300 : 0x310+16*slot;
            constexpr std::uint8_t types[]{0,9,0x16,0x18,0x22,0x25,0x27,0x3F};
            native->memory[record] = static_cast<std::uint8_t>(0xC0 | types[(slot+pattern)%8]);
            if (slot != 15) {
                native->memory[record+1] = static_cast<std::uint8_t>(pattern*23+slot);
                native->memory[record+2] = static_cast<std::uint8_t>(pattern*29+slot);
            }
            native->memory[record+4] = static_cast<std::uint8_t>((pattern*0x20+slot) & 0xFF);
            native->memory[record+6] = static_cast<std::uint8_t>(slot*17+pattern);
            native->memory[record+15] = static_cast<std::uint8_t>(pattern*31+slot);
        }
        check(*native,routine,pattern == 9);
    }
    unsigned interrupts = 0, programs = 0;
    const auto initialize_objects = [&](MemoryBus& bus, std::uint8_t count) {
        bus.memory[0x301] = count;
        // The room body replaces $0300 with its render selector. Its zero
        // damage byte then follows the real resource conversion to $D0.
        bus.memory[0x306] = 0; bus.memory[0x30A] = 0xE0; bus.memory[0x30B] = 0x40;
        for (unsigned slot = 0; slot < 15; ++slot) {
            bus.memory[0x310+16*slot] = 0x30;
            bus.memory[0x316+16*slot] = 1;
        }
    };
    for (const std::uint8_t phase : {3,4,5})
    for (unsigned count = 0; count < 256; ++count)
    for (const std::uint8_t hold : {0,1}) {
        auto native = room_interrupt_fixture(seed,phase,hold,7);
        initialize_objects(*native,static_cast<std::uint8_t>(count));
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"room count phase/count/hold " +
            std::to_string(phase) + "/" + std::to_string(count) + "/" + std::to_string(hold));
        ++interrupts;
    }
    for (const std::uint8_t phase : {3,4,5})
    for (const std::uint8_t count : {0,1,15,16,17,31,127,255})
    for (const std::uint8_t tick : {0,255})
    for (const std::uint8_t hold : {0,1}) {
        auto native = scene_program_fixture(seed,phase);
        native->memory[0x35] = hold; native->memory[0x10] = tick;
        initialize_objects(*native,count);
        SceneController scene;
        compare_scene_program(*native,scene,0xA7,"copied room count " + std::to_string(count));
        ++programs;
    }
    for (const std::uint8_t phase : {3,4,5})
    for (const std::uint8_t count : {16,31,255})
    for (const std::uint8_t type : {9,0x12})
    for (const std::uint8_t hold : {0,1}) {
        auto native = room_interrupt_fixture(seed,phase,hold,7);
        initialize_objects(*native,count);
        native->memory[0x310] = static_cast<std::uint8_t>(0xC0 | type);
        native->memory[0x311] = 0x80; native->memory[0x312] = 0x78;
        native->memory[0x314] = 1; native->memory[0x31F] = 0x44;
        native->memory[0x318] = 1;
        native->memory[0x31A] = 0x80; native->memory[0x31B] = 0x80;
        SceneController scene;
        compare_room_interrupt(*native,scene,0xA7,"active collision/resource/dispatch count " + std::to_string(count));
        ++interrupts;
    }
    std::printf("Fixed collision raw-count ROM comparisons: %u; complete interrupts: %u; copied programs: %u\n",
        matched,interrupts,programs);
}

void check_bank_six_dispatch_counts(const MemoryBus& seed) {
    unsigned matched = 0, rejected = 0, cycles = 0, unsafe = 0;
    const auto prepare = [&](std::uint8_t count, std::uint8_t rotor) {
        auto bus = std::make_unique<MemoryBus>(seed); bus->mapped = 6;
        for (unsigned a = 0; a < 0x800; ++a) bus->memory[a] = 0;
        bus->memory[0xFB] = 6; bus->memory[0x14] = 3;
        bus->memory[0x17] = 1; bus->memory[0x19] = 8;
        bus->memory[0x300] = 0x30; bus->memory[0x301] = count;
        bus->memory[0x303] = rotor; bus->memory[0x306] = 1;
        for (unsigned slot = 0; slot < 15; ++slot) {
            bus->memory[0x310 + 16*slot] = 0x30;
            bus->memory[0x316 + 16*slot] = 1;
        }
        return bus;
    };
    const auto check = [&](MemoryBus& native, const std::string& label) {
        auto reference = std::make_unique<MemoryBus>(native);
        const auto before = native.memory;
        RoomCodeZeroActionManager actions; SpriteMotionManager sprites; AudioSequenceManager audio;
        actions.import_legacy_state(native); sprites.import_legacy_state(native); audio.import_legacy_state(native);
        const BankSixFrameContext frame{native.memory[0x300],1,native.memory[0x18],native.memory[0x19],0,3,0,0};
        bool cycle = false; unsigned unsafe_metadata = 0, unsafe_stream = 0;
        try {
            run_rom(*reference,0x8010,nullptr,nullptr,0xA7,nullptr,0xC0E0,
                nullptr,false,false,false,200000000,false,&cycle,&unsafe_metadata,&unsafe_stream,true);
        } catch (const std::exception& e) { throw std::runtime_error(label + ": " + e.what()); }
        const bool supported = actions.try_advance_bank_six_body(native,sprites,audio,frame);
        if (cycle || unsafe_metadata || unsafe_stream) {
            if (supported) throw std::runtime_error(label + " accepted unsafe/cyclic ROM pass");
            expect(native.memory == before && native.writes.empty() && native.hardware_reads == 0);
            cycles += cycle; unsafe += unsafe_metadata != 0 || unsafe_stream != 0;
            ++rejected; return;
        }
        if (!supported) throw std::runtime_error(label + " declined finite ROM pass");
        compare(native,*reference,label);
        auto exported = std::make_unique<MemoryBus>();
        RoomCodeZeroActionManager resumed; resumed.restore(actions.state()); resumed.export_legacy_state(*exported);
        for (unsigned address = 0x300; address < 0x500; ++address)
            if (exported->memory[address] != native.memory[address])
                throw std::runtime_error(label + " lost typed retained byte " + std::to_string(address));
        ++matched;
    };
    for (unsigned count = 0; count < 256; ++count)
    for (const std::uint8_t rotor : {0,15,16,254,255}) {
        auto native = prepare(static_cast<std::uint8_t>(count),rotor);
        check(*native,"bank-six inert count/rotor " + std::to_string(count) + "/" + std::to_string(rotor));
    }
    for (unsigned type = 0; type < 40; ++type) {
        if (seed.bank_six[0x2A3+2*type] == 0xFF && seed.bank_six[0x2A4+2*type] == 0xFF) continue;
        for (const std::uint8_t count : {16,31,255})
        for (const std::uint8_t wait : {0,1,255}) {
            auto native = prepare(count,0);
            native->memory[0x310] = static_cast<std::uint8_t>(0xC0 | type);
            native->memory[0x311] = 0x40; native->memory[0x312] = 0x60;
            native->memory[0x314] = 1; native->memory[0x318] = wait;
            native->memory[0x31A] = 0x60; native->memory[0x31B] = 0x40;
            check(*native,"bank-six actor type/count/wait " + std::to_string(type) + "/" +
                std::to_string(count) + "/" + std::to_string(wait));
        }
    }
    for (unsigned type = 0; type < 40; ++type) {
        if (seed.bank_six[0x2A3+2*type] == 0xFF && seed.bank_six[0x2A4+2*type] == 0xFF) continue;
        for (const std::uint8_t count : {16,31,255})
        for (const std::uint8_t wait : {0,1,255})
        for (const std::uint8_t fine : {0,1,16,96}) {
            auto native = prepare(count,0);
            native->memory[0x300] = static_cast<std::uint8_t>(0xC0 | type);
            native->memory[0x308] = wait;
            native->memory[0x30A] = fine; native->memory[0x30B] = 0x40;
            check(*native,"bank-six header type/count/wait " + std::to_string(type) + "/" +
                std::to_string(count) + "/" + std::to_string(wait) + "/" + std::to_string(fine));
        }
    }
    for (const std::uint8_t count : {16,17,31,255}) {
        auto native = prepare(count,0); native->memory[0x306] = 0;
        check(*native,"bank-six resource header conversion " + std::to_string(count));
    }
    for (const std::uint8_t count : {0,16,255})
    for (const std::uint8_t coordinate : {0,1}) {
        auto native = prepare(count,0); native->memory[0x19] = 1;
        native->bank_six[0x3502] = 0; native->bank_six[0x3503] = 6;
        for (unsigned address = 0x600; address < 0x700; ++address) native->memory[address] = coordinate;
        check(*native,"bank-six spawn Y cycle " + std::to_string(count) + "/" + std::to_string(coordinate));
    }
    for (const std::uint8_t count : {1,16,255})
    for (const std::uint16_t source : {0x0100,0x2000,0x5000}) {
        auto native = prepare(count,0);
        native->memory[0x310] = 0xD2; native->memory[0x314] = 1;
        native->memory[0x31A] = 0x60; native->memory[0x31B] = 0x40;
        native->bank_six[0x2824] = static_cast<std::uint8_t>(source);
        native->bank_six[0x2825] = static_cast<std::uint8_t>(source >> 8);
        check(*native,"bank-six unsafe projection " + std::to_string(count) + "/" + std::to_string(source));
    }
    expect(cycles != 0 && unsafe != 0);
    std::printf("Bank-six raw-count body ROM matches: %u; atomic rejections: %u (%u cycles, %u unsafe sources)\n",
        matched,rejected,cycles,unsafe);
}

void check_bank_six_allocation_bytes(const MemoryBus& seed) {
    unsigned matched = 0;
    const auto prepare = [&](std::uint8_t count, std::uint8_t rotor, std::uint8_t cursor) {
        auto bus = std::make_unique<MemoryBus>(seed);
        bus->mapped = 6; bus->memory[0xFB] = 6; bus->memory[0x14] = 3;
        bus->memory[0x300] = 2; bus->memory[0x301] = count; bus->memory[0x303] = rotor;
        bus->memory[0xC34B] = cursor;
        for (unsigned record = 0; record < 16; ++record)
            for (unsigned field = 0; field < 16; ++field)
                bus->memory[0x310+16*record+field] = 0;
        return bus;
    };
    const auto compare_allocation = [&](MemoryBus& native) {
        auto reference = std::make_unique<MemoryBus>(native);
        RoomCodeZeroActionManager actions; actions.import_legacy_state(native);
        const auto result = actions.allocate_bank_six_object_oam(native, native.memory[0x300]);
        std::uint8_t expected_x = 0;
        run_rom(*reference, 0x81E3, nullptr, &expected_x, 0xA7, nullptr, 0x8264);
        compare(native, *reference, "bank-six indexed allocation " + std::to_string(matched));
        expect(result == expected_x && native.hardware_reads == 0);
        expect(actions.state().object_dispatch_pointer_low == native.memory[0]);
        if ((matched & 127) == 0) {
            auto exported = std::make_unique<MemoryBus>(); actions.export_legacy_state(*exported);
            for (unsigned address = 0x300; address < 0x410; ++address)
                expect(exported->memory[address] == native.memory[address]);
        }
        ++matched;
    };
    for (unsigned count = 0; count < 256; ++count)
    for (unsigned rotor = 0; rotor < 256; ++rotor)
    for (unsigned pattern = 0; pattern < 2; ++pattern) {
        auto native = prepare(static_cast<std::uint8_t>(count), static_cast<std::uint8_t>(rotor),
            static_cast<std::uint8_t>(count+17*rotor));
        for (unsigned record = 0; record < 16; ++record) {
            constexpr std::uint8_t flags[]{0, 1, 0x1F, 0x20, 0xFF};
            const unsigned address = 0x310+16*record;
            native->memory[address] = pattern == 0 || (record & 1) == 0 ? 0x40 : 0xC0;
            native->memory[address+4] = pattern == 0 ? 0x20 : flags[(record+count)%5];
            native->memory[address+5] = static_cast<std::uint8_t>((record+rotor)%3);
        }
        compare_allocation(*native);
    }
    for (const std::uint8_t index : {0, 15, 16, 31, 32, 127, 128, 254})
    for (const std::uint8_t cursor : {0, 1, 0x3F, 0xFC, 0xFF})
    for (unsigned flags = 0; flags < 256; ++flags)
    for (const std::uint8_t graphic : {0, 0x80})
    for (const std::uint8_t type : {0x40, 0xC0}) {
        auto native = prepare(255, static_cast<std::uint8_t>(index-1), cursor);
        for (unsigned record = 0; record < 16; ++record) native->memory[0x310+16*record] = 0x40;
        const unsigned selected = 0x310+16*(index & 15);
        native->memory[selected] = type;
        native->memory[selected+4] = static_cast<std::uint8_t>(flags);
        native->memory[selected+5] = graphic;
        compare_allocation(*native);
    }
    for (unsigned render = 0; render < 256; ++render)
    for (const std::uint8_t count : {0, 16, 31, 255})
    for (const std::uint8_t rotor : {0, 15, 16, 254, 255}) {
        auto native = prepare(count, rotor, 0x20);
        native->memory[0x300] = static_cast<std::uint8_t>(render);
        for (unsigned record = 0; record < 16; ++record) {
            native->memory[0x310+16*record] = 0xC0;
            native->memory[0x314+16*record] = 2; native->memory[0x315+16*record] = 1;
        }
        compare_allocation(*native);
    }
    std::printf("%u bank-six indexed allocation prefixes matched ROM\n", matched);
}

void check_object_streams(const MemoryBus& seed) {
    unsigned matched = 0, rejected = 0, variants = 0, variant_rejections = 0;
    unsigned setups = 0, setup_rejections = 0, long_ppu = 0;
    const auto prepare = [&](std::uint16_t source, std::uint8_t destination) {
        auto bus = std::make_unique<MemoryBus>(seed);
        for (unsigned address = 0; address < 2048; ++address)
            bus->memory[address] = static_cast<std::uint8_t>(address & 3);
        bus->mapped = 2; bus->memory[0xFB] = 2; bus->memory[0x14] = 0x10;
        bus->memory[0x17] = 0x50; bus->memory[0x4AA] = 3;
        bus->memory[0] = static_cast<std::uint8_t>(source);
        bus->memory[1] = static_cast<std::uint8_t>(source >> 8);
        bus->memory[2] = destination; bus->memory[3] = 3;
        return bus;
    };
    const auto fill_stream = [](MemoryBus& bus, std::uint8_t count, unsigned format) {
        for (unsigned offset = 0; offset < 256; ++offset)
            bus.bank_two[0x3800+offset] = static_cast<std::uint8_t>(13*offset+7);
        unsigned cursor = 1;
        while (cursor < 256) {
            const auto type = format == 0 ? 0x50 : format == 1 ? 0x44 : 0x45;
            bus.bank_two[0x3800+cursor] = static_cast<std::uint8_t>(type);
            cursor += format == 0 ? 10 : 3;
        }
        bus.bank_two[0x3800] = count;
    };
    const auto compare_stream = [&](MemoryBus& native, bool initialize = false) {
        auto reference = std::make_unique<MemoryBus>(native); reference->mirror_cpu_ram = true;
        const auto before = native.memory;
        PanZoomManager pan; pan.import_legacy_state(native);
        SpriteMotionManager sprites; sprites.import_legacy_state(native);
        const auto result = initialize ? pan.initialize_objects(native, sprites)
                                      : pan.decode_object_stream(native, sprites, 0xA7);
        std::uint8_t expected_x = 0; unsigned unsafe_reads = 0;
        run_rom(*reference, initialize ? 0x89E2 : 0x8A0F, nullptr, &expected_x, 0xA7,
            nullptr, 0, nullptr, false, false, false, 2000000, false, nullptr, nullptr, &unsafe_reads);
        const auto label = "object stream " + std::to_string(before[0] | (before[1] << 8)) + "/" +
            std::to_string(before[2]) + "/" + std::to_string(matched+rejected);
        if (result.has_value() != (unsafe_reads == 0)) throw std::runtime_error(label + " admission mismatch");
        if (!result) {
            expect(native.memory == before && native.writes.empty());
            expect(native.hardware_reads == 0 && native.controller_reads == 0);
            ++rejected;
        } else {
            compare(native, *reference, label);
            if (*result != expected_x) throw std::runtime_error(label + " CPU X mismatch");
            if ((matched & 63) == 0) {
                auto exported = std::make_unique<MemoryBus>(); pan.export_legacy_state(*exported);
                for (unsigned address = 0; address < 8; ++address)
                    expect(exported->memory[address] == native.memory[address]);
                for (unsigned address = 0x300; address < 0x400; ++address)
                    expect(exported->memory[address] == native.memory[address]);
            }
            ++matched;
        }
    };
    for (unsigned count = 0; count < 256; ++count)
    for (const std::uint8_t destination : {0, 1, 0x10, 0x20, 0xF0, 0xFD, 0xFE, 0xFF})
    for (unsigned format = 0; format < 3; ++format) {
        auto native = prepare(0xB800, destination);
        fill_stream(*native, static_cast<std::uint8_t>(count), format);
        compare_stream(*native);
    }
    for (unsigned destination = 0; destination < 256; ++destination)
    for (const std::uint8_t count : {1, 15, 16, 31, 255})
    for (unsigned format = 0; format < 3; ++format) {
        auto native = prepare(0xB800, static_cast<std::uint8_t>(destination));
        fill_stream(*native, count, format); compare_stream(*native);
    }
    for (unsigned source = 0; source < 0x2000; ++source)
    for (const std::uint8_t destination : {0, 0x10, 0xF0}) {
        auto native = prepare(static_cast<std::uint16_t>(source), destination);
        compare_stream(*native);
    }
    // $44/$45 reread their type after overwriting $06/$07. These sources
    // also make INC $02 and coordinate scratch visible within the packet.
    for (const std::uint16_t source : {4, 5, 6, 7, 8})
    for (const std::uint8_t destination : {0, 0xFE, 0xFF})
    for (const std::uint8_t type : {0x44, 0x45})
    for (const std::uint8_t count : {1, 2, 15, 255}) {
        auto native = prepare(source, destination);
        native->memory[source] = count; native->memory[source+1] = type;
        native->memory[source+2] = 0xA5; native->memory[source+3] = 0xE2;
        compare_stream(*native);
    }
    // Input can be the same object page being expanded. Later packets must
    // observe earlier output, including header writes after destination wrap.
    for (const std::uint16_t source : {0x300, 0x310, 0x3F0, 0x600, 0xE00, 0x1E00})
    for (const std::uint8_t destination : {0, 0x10, 0xF0})
    for (const std::uint8_t count : {1, 2, 15, 16, 31, 255})
    for (unsigned format = 0; format < 3; ++format) {
        auto native = prepare(source, destination); fill_stream(*native, count, format);
        for (unsigned offset = 0; offset < 256; ++offset)
            native->memory[(source+offset) & 0x7FF] = native->bank_two[0x3800+offset];
        compare_stream(*native);
    }
    for (const std::uint16_t source : {0x1FFF, 0x2000, 0x5FFF, 0x6000, 0x7FFF,
                                       0x8000, 0xBFFF, 0xC000, 0xFFFE, 0xFFFF})
    for (const std::uint8_t destination : {0, 0x10, 0xFF}) {
        auto native = prepare(source, destination); compare_stream(*native);
    }
    for (unsigned rng = 0; rng < 256; ++rng)
    for (const std::uint8_t variant : {0, 1, 2, 3, 0x80, 0xFF})
    for (unsigned format = 0; format < 3; ++format) {
        auto native = prepare(0xB800, 0x10); fill_stream(*native, 1, format);
        native->memory[0x17] = 0x69; native->memory[0x4AA] = variant;
        native->memory[0x108] = static_cast<std::uint8_t>(rng);
        compare_stream(*native);
    }
    for (const std::uint16_t source : {0, 2, 4, 5, 6, 7, 0x300, 0x310, 0x600,
                                       0xE00, 0x1600, 0x1E00, 0x6000, 0xB800})
    for (const std::uint8_t count : {0, 1, 16, 31, 255}) {
        auto native = prepare(source, 0x10); fill_stream(*native, count, 1);
        native->bank_two[0xB16] = static_cast<std::uint8_t>(source);
        native->bank_two[0xB17] = static_cast<std::uint8_t>(source >> 8);
        if (source < 0x2000) native->memory[source & 0x7FF] = count;
        else if (source < 0x8000) native->memory[source] = count;
        compare_stream(*native, true);
    }
    for (const std::uint8_t variant : {1, 2, 3, 4})
    for (const std::uint16_t source : {0, 2, 4, 5, 6, 7, 0x300, 0x310, 0x600,
                                       0xE00, 0x6000, 0xB800, 0x1FFF, 0x2000})
    for (const std::uint8_t count : {0, 1, 15, 16, 31, 255}) {
        auto native = prepare(source, 0x20); fill_stream(*native, count, 2);
        native->memory[0x17] = 0x69; native->memory[0x14] = 0x13;
        native->memory[0x4AA] = variant; native->memory[0x4AB] = 0;
        if (source < 0x2000) native->memory[source & 0x7FF] = count;
        else if (source < 0x8000) native->memory[source] = count;
        native->memory[0x301] = 1;
        const unsigned pointer = 0x571 + 2*(variant-1);
        native->bank_two[pointer] = static_cast<std::uint8_t>(source);
        native->bank_two[pointer+1] = static_cast<std::uint8_t>(source >> 8);
        auto reference = std::make_unique<MemoryBus>(*native); reference->mirror_cpu_ram = true;
        const auto before = native->memory;
        SceneController scene;
        const auto result = scene.advance_bank_two_special_variant(*native, 0xA7);
        std::uint8_t expected_x = 0; unsigned unsafe_reads = 0;
        run_rom(*reference, 0x8488, nullptr, &expected_x, 0xA7, nullptr, 0, nullptr,
            false, false, false, 2000000, false, nullptr, nullptr, &unsafe_reads);
        const auto label = "ordered live variant " + std::to_string(variant) + "/" + std::to_string(source);
        if (result.has_value() != (unsafe_reads == 0)) throw std::runtime_error(label + " admission mismatch");
        if (!result) {
            expect(native->memory == before && native->writes.empty()); ++variant_rejections;
        } else {
            compare(*native, *reference, label); expect(*result == expected_x); ++variants;
        }
    }
    const auto compare_setup = [&](MemoryBus& native, bool long_stream = false) {
        auto reference = std::make_unique<MemoryBus>(native); reference->mirror_cpu_ram = true;
        const auto before = native.memory;
        PanZoomManager pan; pan.import_legacy_state(native);
        const auto admitted_prefix = pan.supports_setup(native);
        expect(native.memory == before && native.writes.empty() && native.hardware_reads == 0);
        SceneController scene; NoGameplayCalls calls;
        const auto result = scene.try_advance_bank_two_interrupt(native, calls);
        std::uint8_t expected_x = 0; unsigned unsafe_reads = 0;
        run_rom(*reference, 0x8010, nullptr, &expected_x, 0xA7, nullptr, 0, nullptr,
            false, false, false, 2000000, false, nullptr, nullptr, &unsafe_reads);
        if (result != (unsafe_reads == 0) || result != admitted_prefix)
            throw std::runtime_error("ordered setup admission mismatch " + std::to_string(setups+setup_rejections));
        expect(calls.count == 0);
        if (!result) {
            expect(native.memory == before && native.writes.empty());
            expect(native.hardware_reads == 0 && native.controller_reads == 0);
            ++setup_rejections;
        } else {
            compare(native, *reference, "ordered complete setup " + std::to_string(setups));
            expect(scene.pan_zoom().state().cpu_x_known &&
                scene.pan_zoom().state().cpu_x_after_interrupt == expected_x);
            expect(native.hardware_reads == reference->hardware_reads);
            ++setups; if (long_stream) ++long_ppu;
        }
    };
    for (const std::uint8_t room : {0x50, 0x69})
    for (const std::uint16_t source : {0, 2, 4, 5, 6, 7, 0x200, 0x300, 0x310,
                                       0x600, 0xE00, 0x1600, 0x1E00, 0x6000, 0xB800, 0x1FFF})
    for (const std::uint8_t count : {0, 1, 16, 31, 255}) {
        auto native = std::make_unique<MemoryBus>(seed); native->mirror_cpu_ram = true;
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 2; native->memory[0xFB] = 2; native->memory[0x14] = 0x10;
        native->memory[0x17] = room; native->memory[0x38] = 0xC8; native->memory[0x3A] = 0x90;
        const unsigned pointer = 0xB16 + 2*(room-0x50);
        native->bank_two[pointer] = static_cast<std::uint8_t>(source);
        native->bank_two[pointer+1] = static_cast<std::uint8_t>(source >> 8);
        fill_stream(*native, count, 1);
        if (source < 0x2000) native->memory[source & 0x7FF] = count;
        else if (source < 0x8000) native->memory[source] = count;
        compare_setup(*native);
    }
    for (const std::uint8_t room : {0x50, 0x69})
    for (const unsigned packets : {257u, 1024u}) {
        auto native = std::make_unique<MemoryBus>(seed);
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 2; native->memory[0xFB] = 2; native->memory[0x14] = 0x10;
        native->memory[0x17] = room; native->memory[0x38] = 0xC8; native->memory[0x3A] = 0x90;
        native->bank_two[0x27B] = 0; native->bank_two[0x27C] = 0x60;
        for (unsigned packet = 0; packet < packets; ++packet) {
            const unsigned address = 0x6000+4*packet;
            native->memory[address] = 0x21; native->memory[address+1] = 0x10;
            native->memory[address+2] = 0x41; native->memory[address+3] = 7;
        }
        native->memory[0x6000+4*packets] = 0xFF;
        compare_setup(*native, true);
    }
    check_bank_two_live_events(seed);
    std::printf("%u ordered object-stream prefixes matched ROM; %u atomic unsafe-source rejections; "
        "%u live variants; %u rejected variants; %u complete setups; %u rejected setups; %u long PPU setups\n",
        matched, rejected, variants, variant_rejections, setups, setup_rejections, long_ppu);
}

void check_header_actors(const MemoryBus& seed) {
    unsigned matched = 0, rejected = 0, passes = 0, pass_cycles = 0, pass_unsafe = 0;
    unsigned markers = 0, interrupts = 0, interrupt_rejections = 0;
    for (unsigned kind = 0; kind < 24; ++kind) {
        if (kind == 0x0B || kind == 0x0E || kind == 0x0F) continue;
        for (unsigned action = 0; action < 32; ++action)
        for (const std::uint8_t stage : {0, 1, 4, 7, 0xFF})
        for (const std::uint8_t wait : {0, 1, 0x10, 0x20, 0xFF})
        for (const std::uint8_t visible : {0, 0x80})
        for (const std::uint8_t count : {0, 16, 255}) {
            auto native = std::make_unique<MemoryBus>(seed);
            for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
            native->mapped = 1; native->memory[0xFB] = 1; native->memory[0x14] = 0x13;
            native->memory[0x17] = (action & 1) != 0 ? 0x69 : 0x50;
            native->memory[0x38] = 0xC8; native->memory[0x3A] = 1;
            native->memory[0] = 0; native->memory[1] = 3;
            native->memory[0x300] = static_cast<std::uint8_t>(0x40 | kind | visible);
            native->memory[0x301] = count; native->memory[0x302] = 0x60;
            native->memory[0x303] = 0x60; native->memory[0x304] = 1;
            native->memory[0x307] = static_cast<std::uint8_t>(action);
            native->memory[0x308] = wait; native->memory[0x30A] = 0x60;
            native->memory[0x30B] = 0x40; native->memory[0x30D] = 0x20;
            native->memory[0x30E] = stage; native->memory[0x30F] = 0x11;
            native->memory[0x108] = static_cast<std::uint8_t>(kind+7*action+wait);
            native->memory[0x4AA] = 1;
            const auto frame = static_cast<std::uint8_t>(7*action+stage);
            native->memory[0x10] = frame;
            auto reference = std::make_unique<MemoryBus>(*native);
            reference->mirror_cpu_ram = true;
            const auto target = static_cast<std::uint16_t>(native->bank_one[0xDCF+2*kind] |
                (native->bank_one[0xDD0+2*kind] << 8));
            const auto before = native->memory;
            PanZoomManager pan; pan.import_legacy_state(*native);
            AudioSequenceManager audio; audio.import_legacy_state(*native);
            SpriteMotionManager sprites; sprites.import_legacy_state(*native);
            RoomManager rooms; rooms.import_legacy_state(*native);
            const auto result = pan.advance_object(*native, audio, sprites, rooms, frame, 0xA7);
            std::uint8_t expected_x = 0; unsigned unsafe_reads = 0;
            run_rom(*reference, target, nullptr, &expected_x, 0xA7, nullptr, 0, nullptr,
                false, false, false, 2000000, false, nullptr, &unsafe_reads);
            const auto label = "header actor " + std::to_string(kind) + "/" + std::to_string(action) +
                "/" + std::to_string(stage) + "/" + std::to_string(wait) + "/" + std::to_string(count);
            if (result.has_value() != (unsafe_reads == 0))
                throw std::runtime_error(label + " admission mismatch");
            if (!result) {
                expect(native->memory == before && native->writes.empty());
                expect(native->hardware_reads == 0 && native->controller_reads == 0);
                ++rejected;
            } else {
                compare(*native, *reference, label);
                if (*result != expected_x) throw std::runtime_error(label + " CPU X mismatch");
                if ((matched & 63) == 0) {
                    auto exported = std::make_unique<MemoryBus>(); pan.export_legacy_state(*exported);
                    for (unsigned address = 0x300; address < 0x4E0; ++address)
                        expect(exported->memory[address] == native->memory[address]);
                }
                ++matched;
            }
        }
    }
    for (unsigned kind = 0; kind < 24; ++kind) {
        if (kind == 0x0B || kind == 0x0E || kind == 0x0F) continue;
        for (const std::uint8_t count : {16, 17, 31, 255})
        for (const std::uint8_t action : {0, 3, 0x10, 0x80})
        for (const std::uint8_t wait : {0, 1, 0xFF})
        for (const std::uint8_t visible : {0, 0x80}) {
            auto native = std::make_unique<MemoryBus>(seed);
            for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
            native->mapped = 1; native->memory[0xFB] = 1; native->memory[0x14] = 0x13;
            native->memory[0x17] = 0x69; native->memory[0x3A] = 1;
            native->memory[0x300] = static_cast<std::uint8_t>(0x40 | kind | visible);
            native->memory[0x301] = count; native->memory[0x307] = action;
            native->memory[0x308] = wait; native->memory[0x30A] = 0x60;
            native->memory[0x30B] = 0x40; native->memory[0x30D] = 0x20;
            native->memory[0x4AA] = 1;
            for (unsigned slot = 0; slot < 15; ++slot) {
                const unsigned address = 0x310+16*slot;
                native->memory[address] = 0xD7; native->memory[address+4] = 1;
                native->memory[address+10] = 0x60; native->memory[address+11] = 0x40;
            }
            native->bank_one[0x322E] = 0; native->bank_one[0x322F] = 0xB8;
            for (unsigned variant = 0; variant < 32; ++variant) {
                native->bank_one[0x3800+2*variant] = 0;
                native->bank_one[0x3801+2*variant] = 0xB9;
            }
            native->bank_one[0x3900] = 1;
            auto reference = std::make_unique<MemoryBus>(*native); reference->mirror_cpu_ram = true;
            const auto before = native->memory;
            PanZoomManager pan; pan.import_legacy_state(*native);
            AudioSequenceManager audio; audio.import_legacy_state(*native);
            SpriteMotionManager sprites; sprites.import_legacy_state(*native);
            RoomManager rooms; rooms.import_legacy_state(*native);
            const auto result = pan.advance_objects(*native, audio, sprites, rooms, 1, 0);
            std::uint8_t expected_x = 0; unsigned unsafe_reads = 0; bool cycle = false;
            run_rom(*reference, 0x8D00, nullptr, &expected_x, 0xA7, nullptr, 0, nullptr,
                false, false, false, 8000000, false, result ? nullptr : &cycle, &unsafe_reads);
            const auto label = "header dispatch " + std::to_string(kind) + "/" + std::to_string(count) +
                "/" + std::to_string(action) + "/" + std::to_string(wait) + "/" + std::to_string(visible);
            if (!result) {
                if (!cycle && unsafe_reads == 0) throw std::runtime_error(label + " unexplained rejection");
                expect(native->memory == before && native->writes.empty());
                if (unsafe_reads != 0) ++pass_unsafe; else ++pass_cycles;
            } else {
                compare(*native, *reference, label);
                if (*result != expected_x) throw std::runtime_error(label + " CPU X mismatch");
                ++passes;
            }
        }
    }
    // Replacement scans all fifteen physical records, including stale
    // markers beyond the live count. A header actor can replace any of them.
    for (const std::uint8_t count : {0, 1, 2, 15, 16, 255})
    for (unsigned old = 0; old < 15; ++old) {
        auto native = std::make_unique<MemoryBus>(seed);
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 1; native->memory[0xFB] = 1; native->memory[0x14] = 0x13;
        native->memory[0x17] = 0x50; native->memory[0x35] = 1;
        native->memory[0] = 0; native->memory[1] = 3;
        native->memory[0x300] = 0xD5; native->memory[0x301] = count;
        native->memory[0x302] = 0x60; native->memory[0x307] = 4;
        native->memory[0x308] = 0x20; native->memory[0x4AA] = 1;
        native->memory[0x310+16*old] = 0xC1;
        auto reference = std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        SpriteMotionManager sprites; sprites.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        const auto result = pan.advance_object(*native, audio, sprites, rooms, 0, 0xA7);
        std::uint8_t expected_x = 0;
        run_rom(*reference, 0xA686, nullptr, &expected_x, 0xA7);
        expect(result && *result == expected_x);
        compare(*native, *reference, "header replaces stale impact marker");
        ++markers;
    }
    for (unsigned kind = 0; kind < 24; ++kind) {
        if (kind == 0x0B || kind == 0x0E || kind == 0x0F) continue;
        auto native = std::make_unique<MemoryBus>(seed); native->mirror_cpu_ram = true;
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 2; native->memory[0xFB] = 2; native->memory[0x14] = 0x10;
        native->memory[0x17] = 0x50; native->memory[0x38] = 0xC8;
        native->memory[0x3A] = 0x90; native->memory[0x3B] = 1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick = 0; native->memory[0x14] != 0x13; ++tick)
            expect(tick < 32 && scene.try_advance_bank_two_interrupt(*native, calls));
        for (unsigned address = 0x300; address < 0x400; ++address) native->memory[address] = 0;
        native->memory[0x300] = static_cast<std::uint8_t>(0xC0 | kind);
        native->memory[0x301] = 16; native->memory[0x308] = 1;
        native->memory[0x30A] = 0x60; native->memory[0x30B] = 0x40;
        native->memory[0x18] = native->memory[0x19] = native->memory[0x1A] = 0;
        for (unsigned slot = 0; slot < 15; ++slot) {
            const unsigned address = 0x310+16*slot;
            native->memory[address] = 0xD7; native->memory[address+4] = 1;
            native->memory[address+10] = 0x60; native->memory[address+11] = 0x40;
        }
        native->bank_one[0x322E] = 0; native->bank_one[0x322F] = 0xB8;
        for (unsigned variant = 0; variant < 32; ++variant) {
            native->bank_one[0x3800+2*variant] = 0;
            native->bank_one[0x3801+2*variant] = 0xB9;
        }
        native->bank_one[0x3900] = 1;
        native->use_controller_samples = true; native->writes.clear();
        auto reference = std::make_unique<MemoryBus>(*native);
        const auto before = native->memory;
        const auto result = scene.try_advance_interrupt(*native, calls, 0xA7);
        std::uint8_t expected_x = 0; unsigned unsafe_reads = 0; bool cycle = false;
        run_rom(*reference, 0xC081, nullptr, &expected_x, 0xA7, nullptr, 0, nullptr,
            false, false, false, 8000000, false, result ? nullptr : &cycle, &unsafe_reads);
        const auto label = "header actor complete interrupt " + std::to_string(kind);
        if (!result) {
            if (!cycle && unsafe_reads == 0) throw std::runtime_error(label + " unexplained rejection");
            expect(native->memory == before && native->writes.empty());
            expect(native->hardware_reads == 0 && native->controller_reads == 0);
            ++interrupt_rejections;
        } else {
            compare(*native, *reference, label);
            expect(result->cpu_x == expected_x && native->hardware_reads == reference->hardware_reads);
            ++interrupts;
        }
        expect(calls.count == 0);
    }
    std::printf("%u header actor prefixes matched ROM; %u atomic metadata rejections; "
        "%u complete dispatches; %u witnessed dispatch cycles; %u unsafe dispatch sources; "
        "%u stale-marker replacements; %u complete interrupts; %u rejected interrupts\n",
        matched, rejected, passes, pass_cycles, pass_unsafe, markers, interrupts, interrupt_rejections);
    check_oam_allocation_bytes(seed, true);
    check_bank_one_linked_boundaries(seed);
    check_bank_one_script_guards_and_lifecycle(seed);
    check_bank_one_impact_guards_and_palette(seed);
}

void check_dispatch_counts(const MemoryBus& seed) {
    unsigned matched = 0, cycles = 0, actors = 0, damage = 0, interrupts = 0;
    unsigned palettes = 0, missing_palettes = 0;
    for (unsigned count = 0; count < 256; ++count)
    for (const std::uint8_t rotor : {0, 0x0F, 0x10, 0xFF})
    for (unsigned shape = 0; shape < 3; ++shape)
    for (const std::uint8_t flags : {0, 1, 0x40, 0xFF}) {
        auto native = std::make_unique<MemoryBus>(seed);
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 1; native->memory[0xFB] = 1;
        native->memory[0x14] = 0x13; native->memory[0x17] = 0x69;
        native->memory[0x3A] = 1;
        native->memory[0x300] = 0xD7; native->memory[0x301] = static_cast<std::uint8_t>(count);
        native->memory[0x303] = rotor;
        // Header world position: hidden without cursor reset; visible and
        // immediately finishing; visible with a repeated cursor/count reset.
        native->memory[0x309] = shape == 0 ? 1 : 0;
        native->memory[0x30A] = shape == 1 ? 0x40 : 0;
        native->memory[0x30B] = 0x40;
        for (unsigned slot = 0; slot < 15; ++slot) {
            const unsigned address = 0x310 + 16*slot;
            native->memory[address] = 0xD7;
            native->memory[address+4] = flags;
            native->memory[address+10] = 0x60;
            native->memory[address+11] = 0x40;
        }
        native->bank_one[0x322E] = 0; native->bank_one[0x322F] = 0xB8;
        for (unsigned variant = 0; variant < 32; ++variant) {
            native->bank_one[0x3800+2*variant] = 0;
            native->bank_one[0x3801+2*variant] = 0xB9;
        }
        native->bank_one[0x3900] = flags;
        auto reference = std::make_unique<MemoryBus>(*native);
        const auto before = native->memory;
        PanZoomManager pan; pan.import_legacy_state(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        SpriteMotionManager sprites; sprites.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        const auto result = pan.advance_objects(*native, audio, sprites, rooms, 1, 0);
        std::uint8_t expected_x = 0;
        bool observed_cycle = false;
        run_rom(*reference, 0x8D00, nullptr, &expected_x, 0xA7, nullptr, 0,
            nullptr, false, false, false, 2000000, false, result ? nullptr : &observed_cycle);
        if (!result) {
            expect(observed_cycle);
            expect(native->memory == before && native->writes.empty());
            expect(native->hardware_reads == 0 && native->controller_reads == 0);
            ++cycles;
        } else {
            compare(*native, *reference, "physical pan/zoom dispatch " + std::to_string(count));
            expect(*result == expected_x);
            auto exported = std::make_unique<MemoryBus>(); pan.export_legacy_state(*exported);
            for (unsigned address = 0x300; address < 0x410; ++address)
                expect(exported->memory[address] == native->memory[address]);
            ++matched;
        }
    }
    for (unsigned count = 0; count < 256; ++count)
    for (const unsigned record : {0u, 1u, 15u})
    for (const std::uint8_t flags : {0, 0x20, 0x80})
    for (const std::uint8_t position : {0x5F, 0x60, 0x9F, 0xA0})
    for (const std::uint8_t stage : {0, 0x80}) {
        auto native = std::make_unique<MemoryBus>(seed);
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 2; native->memory[0xFB] = 2;
        native->memory[0x17] = static_cast<std::uint8_t>(count);
        native->memory[0x38] = static_cast<std::uint8_t>(count*37);
        const unsigned selected = 0x300+16*record;
        native->memory[selected] = 0xC1; native->memory[selected+2] = position;
        native->memory[selected+7] = flags; native->memory[selected+14] = stage;
        native->memory[0x301] = static_cast<std::uint8_t>(count);
        auto reference = std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        GameplayVitalsManager vitals; vitals.import_legacy_state(*native);
        const auto result = pan.apply_object_damage(*native, vitals, 0xA7);
        std::uint8_t expected_x = 0;
        run_rom(*reference, 0x83C7, nullptr, &expected_x, 0xA7);
        expect(result == expected_x);
        compare(*native, *reference, "physical damage traversal " + std::to_string(count));
        expect(pan.state().object_header_work[1] == native->memory[0x307]);
        ++damage;
    }
    // Membership in the live list is a caller concern, not a precondition
    // of the selected ROM handler. Cover normal animation and removal with
    // every raw count, including inactive physical slots and count wrap.
    for (unsigned count = 0; count < 256; ++count)
    for (const unsigned slot : {0u, 7u, 14u})
    for (const std::uint8_t incoming_x : {0, 0xA7})
    for (const bool remove : {false, true}) {
        auto native = std::make_unique<MemoryBus>(seed);
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 1; native->memory[0xFB] = 1; native->memory[0x14] = 0x13;
        native->memory[0x17] = 0x69; native->memory[0x301] = static_cast<std::uint8_t>(count);
        const unsigned selected = 0x310 + 16*slot;
        native->memory[0] = static_cast<std::uint8_t>(selected); native->memory[1] = 3;
        native->memory[selected] = 0x50; // Type $10 -> $A007.
        native->memory[selected+8] = remove ? 0 : 1;
        native->memory[selected+14] = remove ? static_cast<std::uint8_t>(native->bank_one[0x203B]-1) : 0;
        native->memory[selected+10] = 0x60; native->memory[selected+11] = 0x40;
        auto reference = std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        SpriteMotionManager sprites; sprites.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        const auto result = pan.advance_object(*native, audio, sprites, rooms, 0, incoming_x);
        std::uint8_t expected_x = 0;
        run_rom(*reference, 0xA007, nullptr, &expected_x, incoming_x);
        expect(result && *result == expected_x);
        compare(*native, *reference, "raw-count actor " + std::to_string(count));
        ++actors;
    }
    for (const std::uint8_t count : {16, 17, 31, 255})
    for (const bool hidden_header : {false, true}) {
        auto native = std::make_unique<MemoryBus>(seed); native->mirror_cpu_ram = true;
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 2; native->memory[0xFB] = 2; native->memory[0x14] = 0x10;
        native->memory[0x17] = 0x50; native->memory[0x38] = 0xC8;
        native->memory[0x3A] = 0x90; native->memory[0x3B] = 1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick = 0; native->memory[0x14] != 0x13; ++tick)
            expect(tick < 32 && scene.try_advance_bank_two_interrupt(*native, calls));
        for (unsigned address = 0x300; address < 0x400; ++address) native->memory[address] = 0;
        native->memory[0x300] = 0xD7; native->memory[0x301] = count;
        native->memory[0x309] = hidden_header ? 1 : 0;
        native->memory[0x30A] = 0x40; native->memory[0x30B] = 0x40;
        native->memory[0x18] = native->memory[0x19] = native->memory[0x1A] = 0;
        for (unsigned slot = 0; slot < 15; ++slot) {
            const unsigned address = 0x310 + 16*slot;
            native->memory[address] = 0xD7; native->memory[address+4] = 1;
            native->memory[address+10] = 0x60; native->memory[address+11] = 0x40;
        }
        native->bank_one[0x322E] = 0; native->bank_one[0x322F] = 0xB8;
        for (unsigned variant = 0; variant < 32; ++variant) {
            native->bank_one[0x3800+2*variant] = 0;
            native->bank_one[0x3801+2*variant] = 0xB9;
        }
        native->bank_one[0x3900] = 1; native->bank_one[0x3901] = 0x22;
        native->bank_one[0x3902] = 0; native->bank_one[0x3903] = 7;
        native->bank_one[0x3904] = 0; native->bank_one[0x3905] = 0;
        native->use_controller_samples = true;
        std::uint8_t cpu_x = 0xA7;
        for (unsigned tick = 0; tick < 3; ++tick) {
            native->writes.clear();
            cpu_x = compare_interrupt_dispatch(*native, scene, cpu_x, "raw-count live interrupt").cpu_x;
            ++interrupts;
        }
    }
    for (const std::uint8_t room : {0x50, 0x51, 0x67, 0x69})
    for (const bool missing : {false, true}) {
        auto native = std::make_unique<MemoryBus>(seed);
        for (unsigned address = 0; address < 2048; ++address) native->memory[address] = 0;
        native->mapped = 1; native->memory[0xFB] = 1; native->memory[0x14] = 0x13;
        native->memory[0x17] = room; native->memory[0x301] = 1;
        native->memory[0] = 0x10; native->memory[1] = 3;
        native->memory[0x310] = 0xC1;
        native->memory[0x31D] = static_cast<std::uint8_t>(native->bank_one[0xE7F]-1);
        auto reference = std::make_unique<MemoryBus>(*native);
        if (missing) native->unavailable_prg_address = static_cast<std::uint16_t>(
            0xBA6C+static_cast<std::uint8_t>(room << 1));
        const auto before = native->memory;
        PanZoomManager pan; pan.import_legacy_state(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native);
        SpriteMotionManager sprites; sprites.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        const auto result = pan.advance_object(*native, audio, sprites, rooms, 0, 0xA7);
        if (missing) {
            expect(!result && native->memory == before && native->writes.empty() && native->mapped == 1);
            ++missing_palettes;
        } else {
            std::uint8_t expected_x = 0;
            run_rom(*reference, 0x8DFF, nullptr, &expected_x, 0xA7);
            expect(result && *result == expected_x);
            compare(*native, *reference, "impact palette preview");
            ++palettes;
        }
    }
    std::printf("%u physical dispatches matched ROM; %u independently witnessed cycles rejected atomically; "
        "%u raw-count actors; %u damage passes; %u complete interrupts; "
        "%u palette restorations; %u atomic missing-palette rejections\n",
        matched, cycles, actors, damage, interrupts, palettes, missing_palettes);
}

void check_renderer_sources(const MemoryBus& seed) {
    unsigned matched=0, rejected=0, interrupts=0;
    const auto prepare = [&](std::uint8_t count, unsigned slot, std::uint8_t flags,
                              std::uint8_t oam, std::uint8_t phase=0x13,
                              std::uint8_t variant=0) {
        auto bus=std::make_unique<MemoryBus>(seed);
        bus->mapped=phase<0x10 ? 6 : phase<0x20 ? 1 : 4;
        bus->memory[0x14]=phase; bus->memory[0xFB]=bus->mapped;
        for (unsigned i=0x300;i<0x400;++i) bus->memory[i]=0;
        bus->memory[0x300]=2;
        const unsigned selected=0x300+16*((slot+1)&15);
        bus->memory[selected]=0xD7; bus->memory[selected+1]=0x40; bus->memory[selected+2]=0x60;
        bus->memory[selected+3]=oam; bus->memory[selected+4]=flags;
        bus->memory[selected+5]=variant; bus->memory[selected+15]=0xA5;
        bus->memory[0x301]=count;
        auto& prg=bus->mapped==6 ? bus->bank_six : bus->mapped==4 ? bus->bank_four : bus->bank_one;
        const unsigned table=phase<0x10 ? 0xA800 : phase<0x20 ? 0xB200 : 0xB580;
        prg[table + 0x2E - 0x8000]=0; prg[table + 0x2F - 0x8000]=0xB8;
        for (unsigned i=0;i<32;++i) { prg[0x3800+2*i]=0; prg[0x3801+2*i]=0xB9; }
        prg[0x3900]=1; prg[0x3901]=0x22;
        for (unsigned i=0;i<256;++i) prg[0x3902+i]=(i&3)==1 ? 7 : 0;
        return bus;
    };
    const auto compare_render = [&](MemoryBus& native) {
        const auto before=native.memory;
        RoomCodeZeroActionManager renderer; renderer.import_legacy_state(native);
        const auto selector=native.memory[0x300], phase=native.memory[0x14];
        auto reference=std::make_unique<MemoryBus>(native);
        reference->mirror_cpu_ram=true; reference->trace_unsafe_sources=true;
        const auto result=renderer.render_bank_six_objects(native,selector,phase);
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC309,nullptr,&expected_x,0xA7,nullptr,0,nullptr,false,false,false,8000000);
        expect(result.has_value()==(reference->unsafe_source_reads==0));
        if (!result) {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0 && native.controller_reads==0);
            ++rejected; return;
        }
        compare(native,*reference,"ordered object renderer"); expect(*result==expected_x);
        expect(renderer.state().active_object_count==native.memory[0x301]);
        expect(renderer.state().object_dispatch_pointer_low==native.memory[0]);
        expect(native.hardware_reads==0 && native.controller_reads==0);
        if ((matched&127)==0) {
            auto exported=std::make_unique<MemoryBus>(); renderer.export_legacy_state(*exported);
            for (unsigned i=0x300;i<0x400;++i) expect(exported->memory[i]==native.memory[i]);
        }
        ++matched;
    };
    for (const std::uint8_t count : {0,1,2,15,16,17,31,255})
    for (const unsigned slot : {0u,14u,15u})
    for (unsigned flags=0;flags<256;++flags)
    for (const std::uint8_t oam : {0,1,0x7C,0xFC,0xFF})
    for (const std::uint8_t y : {0,0x7F,0x80,0xFF}) {
        auto native=prepare(count,slot,static_cast<std::uint8_t>(flags),oam);
        native->memory[0x301+16*((slot+1)&15)]=y;
        native->memory[0x301]=count;
        compare_render(*native);
    }
    for (unsigned source=0;source<0x2000;++source)
    for (const std::uint8_t flags : {0,1,0x40,0xFF})
    for (const std::uint8_t oam : {0x60,0xFC}) {
        auto native=prepare(1,0,flags,oam);
        native->bank_one[0x322E]=static_cast<std::uint8_t>(source);
        native->bank_one[0x322F]=static_cast<std::uint8_t>(source>>8);
        native->memory[0x315]=static_cast<std::uint8_t>(source);
        compare_render(*native);
        native=prepare(1,0,flags,oam);
        native->bank_one[0x3800]=static_cast<std::uint8_t>(source);
        native->bank_one[0x3801]=static_cast<std::uint8_t>(source>>8);
        compare_render(*native);
    }
    for (unsigned variant=0;variant<256;++variant)
    for (const std::uint8_t count : {1,16})
    for (const unsigned slot : {0u,15u})
    for (const std::uint8_t phase : {3,0x13,0x20})
    for (const std::uint8_t flags : {0,1,0x40,0xFF})
    for (const std::uint8_t oam : {0,0xFC}) {
        auto native=prepare(count,slot,flags,oam,phase,static_cast<std::uint8_t>(variant));
        compare_render(*native);
    }
    for (const std::uint16_t source : {0x6000,0x7FFF,0xFFFE,0xFFFF})
    for (const std::uint8_t flags : {0,1,0x40,0xFF})
    for (unsigned variant=0;variant<256;++variant)
    for (const std::uint8_t oam : {0x60,0xFC}) {
        auto native=prepare(1,0,flags,oam,0x13,static_cast<std::uint8_t>(variant));
        native->bank_one[0x322E]=static_cast<std::uint8_t>(source);
        native->bank_one[0x322F]=static_cast<std::uint8_t>(source>>8);
        compare_render(*native);
    }
    for (const bool carry : {false,true})
    for (unsigned x=0;x<256;++x)
    for (unsigned dx=0;dx<256;++dx) {
        auto native=prepare(1,0,1,0x60);
        native->memory[0x311]=carry ? 0xFF : 0;
        native->memory[0x312]=static_cast<std::uint8_t>(x);
        native->bank_one[0x3902]=carry ? 0xFF : 0;
        native->bank_one[0x3905]=static_cast<std::uint8_t>(dx);
        compare_render(*native);
    }
    for (const std::uint16_t list : {0x0600,0x0E00,0x1600,0x1E00,0x6000})
    for (const std::uint16_t image : {0x0640,0x0680,0x0E40,0x0E80}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mirror_cpu_ram=true;
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=0x50; native->memory[0x38]=0xC8; native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick=0;native->memory[0x14]!=0x13;++tick)
            expect(tick<32 && scene.try_advance_bank_two_interrupt(*native,calls));
        native->memory[0x301]=1;
        for (unsigned i=0;i<16;++i) native->memory[0x310+i]=0;
        native->memory[0x310]=0xD7; native->memory[0x314]=1;
        native->memory[0x31A]=0x60; native->memory[0x31B]=0x40;
        native->memory[0x18]=native->memory[0x19]=native->memory[0x1A]=0;
        native->bank_one[0x322E]=static_cast<std::uint8_t>(list);
        native->bank_one[0x322F]=static_cast<std::uint8_t>(list>>8);
        const unsigned storage=list<0x2000 ? list&0x7FF : list;
        native->memory[storage]=static_cast<std::uint8_t>(image);
        native->memory[storage+1]=static_cast<std::uint8_t>(image>>8);
        const unsigned pixels=image&0x7FF;
        const std::array<std::uint8_t,6> data{{1,0x22,0,7,0,0}};
        for (unsigned i=0;i<data.size();++i) native->memory[pixels+i]=data[i];
        native->use_controller_samples=true; std::uint8_t cpu_x=0xA7;
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,"visible RAM graphics interrupt").cpu_x;
            expect((native->memory[0x310]&0x80)!=0);
            const unsigned oam=native->memory[0x313]&0xFC;
            expect(native->memory[0x201+oam]==7);
            ++interrupts;
        }
    }
    std::printf("%u object-render prefixes matched ROM; %u atomic source rejections; %u visible RAM-graphics interrupts\n",
        matched,rejected,interrupts);
}

void check_projection_sources(const MemoryBus& seed) {
    unsigned compared=0, rejected=0, interrupts=0;
    const auto table_word = [](MemoryBus& bus, std::uint8_t phase, std::uint16_t list) {
        const unsigned table=phase<0x10 ? 0xA800 : phase<0x20 ? 0xB200 : 0xB580;
        bus.bank_one[table+8-0x8000]=static_cast<std::uint8_t>(list);
        bus.bank_one[table+9-0x8000]=static_cast<std::uint8_t>(list>>8);
    };
    const auto prepare = [&](unsigned record, std::uint8_t phase, std::uint8_t graphic,
                              std::uint16_t list) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=1;
        bus->memory[0xFB]=1; bus->memory[0x14]=phase;
        bus->memory[0]=static_cast<std::uint8_t>(record*16); bus->memory[1]=static_cast<std::uint8_t>(3+record/16);
        const unsigned selected=0x300+16*record;
        bus->memory[selected]=0x84; bus->memory[selected+3]=0x60;
        bus->memory[selected+5]=graphic; bus->memory[selected+9]=0;
        bus->memory[selected+10]=0x60; bus->memory[selected+11]=0x40;
        bus->memory[0x18]=bus->memory[0x19]=bus->memory[0x1A]=0;
        table_word(*bus,phase,list);
        for (unsigned i=0;i<32;++i) {
            bus->bank_one[0x3800+2*i]=0; bus->bank_one[0x3801+2*i]=0xB9;
        }
        bus->bank_one[0x3900]=2;
        return bus;
    };
    const auto compare_projection = [&](MemoryBus& native, unsigned record) {
        const auto before=native.memory;
        auto reference=std::make_unique<MemoryBus>(native);
        reference->mirror_cpu_ram=true; reference->trace_unsafe_sources=true;
        PanZoomManager pan; pan.import_legacy_state(native);
        const auto x=pan.project_object(native); std::uint8_t expected_x=0;
        run_rom(*reference,0xAA03,nullptr,&expected_x,0xA7);
        expect(x.has_value()==(reference->unsafe_source_reads==0));
        if (!x) {
            expect(native.memory==before && native.writes.empty() &&
                native.hardware_reads==0 && native.controller_reads==0);
            ++rejected; return;
        }
        compare(native,*reference,"projection ordered data sources"); expect(*x==expected_x);
        expect(pan.state().source==(native.memory[0] | (native.memory[1]<<8)));
        expect(pan.state().destination==(native.memory[2] | (native.memory[3]<<8)));
        expect(native.hardware_reads==0 && native.controller_reads==0);
        if ((compared&255)==0 || record==0) {
            auto exported=std::make_unique<MemoryBus>(); pan.export_legacy_state(*exported);
            for (unsigned i=0;i<10;++i) expect(exported->memory[i]==native.memory[i]);
            for (unsigned i=0x300;i<0x5A0;++i) expect(exported->memory[i]==native.memory[i]);
            if (native.memory[0x14]==0x13) {
                SceneController scene; scene.import_legacy_state(native);
                auto saved=scene.snapshot(); saved.pan_zoom=pan.state();
                SceneController restored; restored.restore(saved); restored.export_legacy_state(*exported);
                for (unsigned i=0x300;i<0x5A0;++i) expect(exported->memory[i]==native.memory[i]);
            }
        }
        ++compared;
    };
    for (const unsigned record : {0u,1u,15u,16u})
    for (unsigned flags=0;flags<256;++flags)
    for (const std::uint8_t oam : {0,1,0xFC,0xFF})
    for (const std::uint8_t coarse : {0,1,0xFF})
    for (const std::uint8_t y : {0,8,0x8F,0x90,0xFF}) {
        auto native=prepare(record,0x13,0,0xB800);
        native->bank_one[0x3900]=static_cast<std::uint8_t>(flags);
        native->memory[0x303+16*record]=oam; native->memory[0x30B+16*record]=y;
        native->memory[0x18]=coarse;
        compare_projection(*native,record);
    }
    for (const unsigned record : {0u,1u,15u,16u})
    for (unsigned graphic=0;graphic<256;++graphic)
    for (const std::uint8_t phase : {0x0F,0x10,0x1F,0x20,0xFF})
    for (const std::uint8_t flags : {0,1,0xFF})
    for (const std::uint8_t oam : {0,0xFF}) {
        auto native=prepare(record,phase,static_cast<std::uint8_t>(graphic),0xB800);
        native->bank_one[0x3900]=flags; native->memory[0x303+16*record]=oam;
        compare_projection(*native,record);
    }
    for (unsigned list=0;list<0x2000;++list)
    for (const unsigned record : {0u,1u,15u,16u})
    for (const std::uint8_t graphic : {0,1,31,32,0xFF}) {
        auto native=prepare(record,0x13,graphic,static_cast<std::uint16_t>(list));
        compare_projection(*native,record);
    }
    for (unsigned image=0;image<0x2000;++image)
    for (const unsigned record : {0u,1u,15u,16u}) {
        auto native=prepare(record,0x13,0,0xB800);
        native->bank_one[0x3800]=static_cast<std::uint8_t>(image);
        native->bank_one[0x3801]=static_cast<std::uint8_t>(image>>8);
        compare_projection(*native,record);
    }
    for (const std::uint16_t list : {0x6000,0x7FFF,0xFF00,0xFFFE,0xFFFF})
    for (unsigned graphic=0;graphic<256;++graphic)
    for (const unsigned record : {0u,1u,15u,16u})
    for (const std::uint8_t oam : {0,1,0xFF}) {
        auto native=prepare(record,0x13,static_cast<std::uint8_t>(graphic),list);
        native->memory[0x303+16*record]=oam;
        compare_projection(*native,record);
    }
    // Complete frames use hidden objects: the separate sprite renderer's
    // source admission is outside this projection routine's scope.
    for (const std::uint16_t list : {0x0600,0x0E00,0x1600,0x1E00,0x6000,0xFFFF})
    for (const std::uint16_t image : {0x0640,0x0310,0xFFFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mirror_cpu_ram=true;
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=0x50; native->memory[0x38]=0xC8;
        native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick=0;native->memory[0x14]!=0x13;++tick)
            expect(tick<32 && scene.try_advance_bank_two_interrupt(*native,calls));
        native->memory[0x301]=1;
        for (unsigned i=0;i<16;++i) native->memory[0x310+i]=0;
        native->memory[0x310]=0xD7; native->memory[0x31A]=0x60;
        native->memory[0x1A]=0;
        native->bank_one[0x322E]=static_cast<std::uint8_t>(list);
        native->bank_one[0x322F]=static_cast<std::uint8_t>(list>>8);
        if (list<0x8000) {
            const unsigned storage=list<0x2000 ? list&0x7FF : list;
            native->memory[storage]=static_cast<std::uint8_t>(image);
            native->memory[storage+1]=static_cast<std::uint8_t>(image>>8);
        }
        native->memory[0x640]=1; native->use_controller_samples=true;
        std::uint8_t cpu_x=0xA7;
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,"projection RAM metadata interrupt").cpu_x;
            expect((native->memory[0x310]&0x80)==0); ++interrupts;
        }
    }
    std::printf("%u projection prefixes matched ROM; %u atomic unsafe-source rejections; %u complete interrupts\n",
        compared,rejected,interrupts);
}

void check_target_hud_lookup(const MemoryBus& seed) {
    unsigned direct=0, responses=0, interrupts=0;
    const auto direct_case = [&](std::uint8_t request, std::uint8_t index, std::uint8_t value) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x4A0+index]=value;
        // Index eight aliases this request; preserve the real shared byte.
        native->memory[0x4A8]=request; native->bank_one[0x3139+request]=index;
        auto reference=std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        const auto x=pan.advance_target_hud_request(*native);
        std::uint8_t expected_x=0xA7;
        run_rom(*reference,0xB0EF,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"target HUD raw lookup"); expect(x==expected_x);
        expect(native->hardware_reads==0 && native->controller_reads==0);
        auto exported=std::make_unique<MemoryBus>(); pan.export_legacy_state(*exported);
        for (unsigned i=0x4A0;i<0x5A0;++i) expect(exported->memory[i]==native->memory[i]);
        if (value==1 && (index==8 || index==0xFE || index==0xFF)) {
            SceneController scene; scene.import_legacy_state(*native);
            auto saved=scene.snapshot(); saved.pan_zoom=pan.state();
            SceneController restored; restored.restore(saved); restored.export_legacy_state(*exported);
            for (unsigned i=0x4A0;i<0x5A0;++i) expect(exported->memory[i]==native->memory[i]);
        }
        ++direct;
    };
    for (unsigned request=0;request<256;++request)
    for (unsigned index=0;index<256;++index)
    for (const std::uint8_t value : {0,1,0xFF})
        direct_case(static_cast<std::uint8_t>(request),static_cast<std::uint8_t>(index),value);
    for (unsigned index=0;index<256;++index)
    for (unsigned value=0;value<256;++value)
        direct_case(static_cast<std::uint8_t>(index^value),static_cast<std::uint8_t>(index),
            static_cast<std::uint8_t>(value));

    for (const std::uint8_t count : {1,16,255})
    for (const unsigned record : {0u,1u,15u})
    for (unsigned type=0;type<32;++type)
    for (unsigned index=0;index<256;++index)
    for (const std::uint8_t value : {0,1,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        for (unsigned i=0x300;i<0x410;++i) native->memory[i]=0;
        const unsigned selected=0x300+16*record;
        native->memory[selected]=static_cast<std::uint8_t>(0xC0|type);
        native->memory[selected+4]=0x80; native->memory[selected+6]=1;
        native->memory[0x301]=count; native->memory[0x4A0+index]=value;
        native->bank_one[0x3139+type]=static_cast<std::uint8_t>(index);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; const auto x=scene.resolve_pan_zoom_object_hits(*native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xAF6E,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"ordinary response with raw counter alias"); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController restored;
        restored.restore(scene.snapshot()); restored.export_legacy_state(*exported);
        for (unsigned i=0x300;i<0x5A0;++i) expect(exported->memory[i]==native->memory[i]);
        ++responses;
    }
    for (const std::uint8_t index : {0,7,8,9,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,
            0x10,0x1F,0x3F,0x40,0x5F,0x60,0x61,0x78,0x79,0x7A,0x9F,0xBF,0xFE,0xFF})
    for (const std::uint8_t value : {0,1,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed);
        for (unsigned i=0;i<0x800;++i) native->memory[i]=0;
        native->mapped=2; native->memory[0xFB]=2; native->memory[0x14]=0x10;
        native->memory[0x17]=0x50; native->memory[0x38]=0xC8;
        native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        SceneController scene; NoGameplayCalls calls;
        for (unsigned tick=0;native->memory[0x14]!=0x13;++tick)
            expect(tick<32 && scene.try_advance_bank_two_interrupt(*native,calls));
        native->memory[0x301]=15;
        for (unsigned slot=0;slot<15;++slot) {
            for (unsigned offset=0;offset<16;++offset) native->memory[0x310+16*slot+offset]=0;
            native->memory[0x310+16*slot]=0x50;
            native->memory[0x314+16*slot]=2; native->memory[0x318+16*slot]=0xFF;
        }
        native->memory[0x3F0]=0xC9; native->memory[0x3F1]=0x40; native->memory[0x3F2]=0x60;
        native->memory[0x3F6]=1; native->memory[0x3FF]=0x22;
        native->memory[0x490]=1; native->memory[0x492]=2;
        native->memory[0x238]=0x3E; native->memory[0x23B]=0x5E; native->memory[0x10D]=1;
        native->memory[0x4A0+index]=value; native->bank_one[0x3142]=index;
        native->use_controller_samples=true;
        std::uint8_t cpu_x=0xA7;
        for (unsigned tick=0;tick<3;++tick) {
            native->writes.clear();
            cpu_x=compare_interrupt_dispatch(*native,scene,cpu_x,
                "target HUD alias interrupt "+std::to_string(index)+"/"+std::to_string(tick)).cpu_x;
            if (tick==0) expect(native->memory[0x400]==0xD0);
            ++interrupts;
        }
    }
    std::printf("%u target-HUD lookups, %u ordinary responses and %u complete interrupts matched ROM\n",
        direct,responses,interrupts);
}

void check_pan_zoom_compaction(const MemoryBus& seed) {
    unsigned direct=0, splits=0, rejected=0;
    const auto compare_compaction = [&](MemoryBus& native, bool snapshot) {
        auto reference=std::make_unique<MemoryBus>(native);
        PanZoomManager pan; pan.import_legacy_state(native);
        expect(pan.remove_selected_object(native));
        std::uint8_t expected_x=0xA7;
        run_rom(*reference,0xC43D,nullptr,&expected_x,0xA7);
        compare(native,*reference,"complete pan/zoom compaction");
        expect(expected_x==0 && native.hardware_reads==0 && native.controller_reads==0);
        auto exported=std::make_unique<MemoryBus>(); pan.export_legacy_state(*exported);
        for (unsigned i=0;i<10;++i) expect(exported->memory[i]==native.memory[i]);
        for (unsigned i=0x300;i<0x4E0;++i) expect(exported->memory[i]==native.memory[i]);
        if (snapshot) {
            SceneController scene; scene.import_legacy_state(native);
            auto saved=scene.snapshot(); saved.pan_zoom=pan.state();
            SceneController restored; restored.restore(saved); restored.export_legacy_state(*exported);
            for (unsigned i=0x300;i<0x4E0;++i) expect(exported->memory[i]==native.memory[i]);
        }
        ++direct;
    };
    const auto prepare = [&](std::uint8_t count, unsigned record, unsigned pattern, unsigned data) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=1;
        bus->memory[0xFB]=1; bus->memory[0x14]=0x13;
        for (unsigned i=0x300;i<0x4E0;++i)
            bus->memory[i]=pattern==1 ? 0 : pattern==2 ? 0xFF : static_cast<std::uint8_t>(37*i+data);
        bus->memory[0]=static_cast<std::uint8_t>(16*record); bus->memory[1]=3;
        bus->memory[0x301]=count;
        return bus;
    };
    for (unsigned count=0;count<256;++count)
    for (unsigned record=0;record<16;++record)
    for (unsigned pattern=0;pattern<3;++pattern) {
        auto native=prepare(static_cast<std::uint8_t>(count),record,pattern,count);
        compare_compaction(*native,pattern==0 && (count%16==0 || count==255));
    }
    // Maximum source/destination spans cross every named control/HUD field.
    for (const std::uint8_t count : {29,30})
    for (const unsigned record : {14u,15u})
    for (unsigned value=0;value<256;++value) {
        auto native=prepare(count,record,0,value);
        compare_compaction(*native,true);
    }
    // Changed header-template counts formerly escaped the narrow view.
    for (const std::uint8_t count : {14,15,16,255})
    for (const unsigned record : {0u,1u,14u,15u})
    for (unsigned value=0;value<256;++value) {
        auto native=prepare(count,record,1,0);
        native->memory[0x17]=0x69; native->memory[0x4AA]=0x80;
        const unsigned selected=0x300+16*record;
        native->memory[selected]=0xD2; native->memory[selected+4]=0x80;
        native->memory[selected+6]=1; native->memory[selected+7]=4;
        native->memory[selected+9]=3; native->memory[selected+10]=0xFF;
        native->memory[0x301]=count; native->bank_one[0x2C53]=static_cast<std::uint8_t>(value);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; const auto x=scene.resolve_pan_zoom_object_hits(*native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xAB27,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"split compaction with changed header count");
        expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController restored;
        restored.restore(scene.snapshot()); restored.export_legacy_state(*exported);
        for (unsigned i=0x300;i<0x4E0;++i) expect(exported->memory[i]==native->memory[i]);
        ++splits;
    }
    for (unsigned pointer=0;pointer<256;++pointer) {
        if ((pointer&15)==0) continue;
        auto native=prepare(0,0,0,pointer); native->memory[0]=static_cast<std::uint8_t>(pointer);
        const auto before=native->memory; PanZoomManager pan; pan.import_legacy_state(*native);
        expect(!pan.remove_selected_object(*native));
        expect(native->writes.empty() && native->memory==before && native->hardware_reads==0);
        ++rejected;
    }
    for (const std::uint8_t high : {0,2,4,0xFF})
    for (unsigned record=0;record<16;++record) {
        auto native=prepare(255,record,0,0); native->memory[1]=high;
        const auto before=native->memory; PanZoomManager pan; pan.import_legacy_state(*native);
        expect(!pan.remove_selected_object(*native));
        expect(native->writes.empty() && native->memory==before && native->hardware_reads==0);
        ++rejected;
    }
    std::printf("%u full compactions and %u changed-template split responses matched ROM; %u atomic pointer rejections\n",
        direct,splits,rejected);
}

void check_hit_response_bytes(const MemoryBus& seed) {
    unsigned responses=0, shots=0;
    const auto prepare = [&](std::uint8_t count, unsigned record, std::uint8_t type,
                              std::uint8_t hp, bool special) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=1;
        bus->memory[0xFB]=1; bus->memory[0x14]=0x13; bus->memory[0x17]=special ? 0x69 : 0x50;
        for (unsigned i=0x300;i<0x410;++i) bus->memory[i]=0;
        for (unsigned i=0;i<8;++i) bus->memory[0x4A0+i]=3;
        const unsigned selected=0x300+16*record;
        bus->memory[selected]=static_cast<std::uint8_t>(0xC0|type);
        bus->memory[selected+4]=0x80; bus->memory[selected+6]=hp;
        bus->memory[selected+7]=4; bus->memory[selected+9]=3;
        bus->memory[selected+10]=0xFF; bus->memory[selected+11]=0x40;
        bus->memory[selected+13]=7;
        bus->memory[0x300+16*(record+1)]=0xD3;
        bus->memory[0x301]=count;
        bus->memory[0x4AA]=0x80; bus->memory[0x4AB]=3;
        return bus;
    };
    const auto compare_response = [&](MemoryBus& native, bool shot) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneController scene;
        const auto x=shot ? scene.advance_pan_zoom_shot_frame(native,0xA7)
                          : scene.resolve_pan_zoom_object_hits(native,0xA7);
        std::uint8_t expected_x=0;
        run_rom(*reference,shot ? 0xAF00 : native.memory[0x17]==0x69 ? 0xAB27 : 0xAF6E,
            nullptr,&expected_x,0xA7);
        expect(x.has_value());
        compare(native,*reference,shot ? "byte-count complete shot pass" : "byte-count hit response");
        expect(*x==expected_x && native.hardware_reads==0 && native.controller_reads==0);
        SceneController restored; restored.restore(scene.snapshot());
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        for (unsigned i=0;i<10;++i) expect(exported->memory[i]==native.memory[i]);
        for (unsigned i=0x300;i<0x4E0;++i) expect(exported->memory[i]==native.memory[i]);
        for (unsigned i=0x4A0;i<0x4AE;++i) expect(exported->memory[i]==native.memory[i]);
        if (shot) ++shots; else ++responses;
    };
    for (unsigned count=0;count<256;++count)
    for (unsigned record=0;record<16;++record)
    for (const std::uint8_t type : {0,3,9,12,16})
    for (const std::uint8_t hp : {0,1,2,16,255}) {
        auto native=prepare(static_cast<std::uint8_t>(count),record,type,hp,false);
        compare_response(*native,false);
    }
    for (const std::uint8_t count : {0,1,15,16,17,31,32,127,128,254,255})
    for (unsigned record=0;record<16;++record)
    for (unsigned type=0x11;type<=0x17;++type)
    for (const std::uint8_t variant : {0,0x80})
    for (const std::uint8_t hp : {0,1,2})
    for (const std::uint8_t action : {0,4}) {
        auto native=prepare(count,record,static_cast<std::uint8_t>(type),hp,true);
        native->memory[0x4AA]=variant; native->memory[0x307+16*record]=action;
        compare_response(*native,false);
    }
    // Raw spawn counts wrap and may select the header or an existing record.
    for (unsigned count=0;count<256;++count)
    for (const unsigned record : {0u,1u,15u})
    for (const std::uint8_t variant : {0x80,0x82,0x83})
    for (const std::uint8_t work : {0,1,3,7})
    for (const std::uint8_t frame : {0,0xFF}) {
        auto native=prepare(static_cast<std::uint8_t>(count),record,0x14,1,true);
        native->memory[0x4AA]=variant; native->memory[0x4AB]=work; native->memory[0x10]=frame;
        compare_response(*native,false);
    }
    for (unsigned count=0;count<256;++count)
    for (const bool special : {false,true})
    for (const std::uint8_t mask : {0,0x80,0xFF}) {
        auto native=prepare(static_cast<std::uint8_t>(count),0,special ? 0x14 : 9,1,special);
        native->memory[0x490]=1; native->memory[0x491]=0; native->memory[0x492]=10;
        native->memory[0x497]=0; native->memory[0x10D]=1; native->memory[0x3A]=10;
        native->memory[0x238]=0x40; native->memory[0x23B]=0x60;
        native->memory[0x119]=mask; native->memory[0x11C]=0x22;
        native->memory[0x302]=0x60; native->memory[0x30F]=0x22;
        compare_response(*native,true);
    }
    std::printf("%u byte-count responses and %u complete shot passes matched ROM\n", responses,shots);
}

void check_bank_one_hit_responses(const MemoryBus& seed) {
    const auto prepare = [&](unsigned slot, std::uint8_t type) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
        native->memory[0x301]=static_cast<std::uint8_t>(slot+1);
        for (unsigned i=0;i<15;++i) native->memory[0x314+16*i]=0;
        native->memory[0x310+16*slot]=type;
        native->memory[0x314+16*slot]=0x80; native->memory[0x316+16*slot]=1;
        return native;
    };
    const auto compare_response = [](MemoryBus& native, const std::string& label) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneController scene; const auto x=scene.resolve_pan_zoom_object_hits(native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,native.memory[0x17]==0x69 ? 0xAB27 : 0xAF6E,nullptr,&expected_x,0xA7);
        compare(native,*reference,label); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); SceneController resumed;
        resumed.restore(scene.snapshot()); resumed.export_legacy_state(*exported);
        for (unsigned address=0;address<10;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x38;address<=0x3B;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x310;address<0x400;++address) expect(exported->memory[address]==native.memory[address]);
        for (unsigned address=0x4A0;address<0x4B0;++address) expect(exported->memory[address]==native.memory[address]);
        expect(exported->memory[0x301]==native.memory[0x301] && exported->memory[0x108]==native.memory[0x108]);
    };
    for (unsigned type=0;type<=0x10;++type)
    for (unsigned hits=0;hits<256;++hits)
    for (const unsigned slot : {0,3,13}) {
        auto native=prepare(slot,static_cast<std::uint8_t>(type | 0xC0));
        native->memory[0x316+16*slot]=static_cast<std::uint8_t>(hits);
        for (unsigned i=0;i<8;++i) native->memory[0x4A0+i]=static_cast<std::uint8_t>(hits);
        compare_response(*native,"ordinary type/hits/slot "+std::to_string(type)+"/"+std::to_string(hits)+"/"+std::to_string(slot));
    }
    // Every ammo word, including high-byte wrap and nonstandard high-byte ceilings.
    for (unsigned ammo=0;ammo<65536;++ammo) {
        auto native=prepare(0,0xC2);
        native->memory[0x3A]=static_cast<std::uint8_t>(ammo); native->memory[0x3B]=static_cast<std::uint8_t>(ammo >> 8);
        native->memory[0x38]=static_cast<std::uint8_t>(ammo);
        compare_response(*native,"reward ammo word "+std::to_string(ammo));
    }
    for (unsigned type=0;type<=0x10;++type)
    for (unsigned health=0;health<256;++health) {
        auto native=prepare(0,static_cast<std::uint8_t>(type | 0xC0));
        native->memory[0x38]=static_cast<std::uint8_t>(health);
        native->memory[0x39]=0xFF;
        compare_response(*native,"reward health/type "+std::to_string(health)+"/"+std::to_string(type));
    }
    for (unsigned type=0x11;type<=0x17;++type)
    for (const std::uint8_t hits : {0,1,2,0xFF})
    for (const std::uint8_t variant : {0,2,3,6,0x80,0x82,0x83,0x86})
    for (const std::uint8_t mask : {0,1,2,3,7,0xFF})
    for (const unsigned slot : {0,3})
    for (const std::uint8_t rng : {0,0x1F,0xFF})
    for (const std::uint8_t action : {0,4}) {
        auto native=prepare(slot,static_cast<std::uint8_t>(type | 0xC0));
        native->memory[0x17]=0x69; native->memory[0x4AA]=variant; native->memory[0x4AB]=mask;
        native->memory[0x108]=rng; native->memory[0x316+16*slot]=hits;
        native->memory[0x317+16*slot]=action;
        native->memory[0x320+16*slot]=0xD3;
        compare_response(*native,"special type/mask "+std::to_string(type)+"/"+std::to_string(mask));
    }
    for (unsigned mask=0;mask<256;++mask)
    for (const std::uint8_t variant : {0,1,2,3})
    for (const std::uint8_t rng : {0,1,0x1E,0x1F,0xFF}) {
        auto native=prepare(0,0xD4); native->memory[0x17]=0x69;
        native->memory[0x4AB]=static_cast<std::uint8_t>(mask); native->memory[0x4AA]=variant;
        native->memory[0x108]=rng; native->memory[0x10]=static_cast<std::uint8_t>(mask);
        compare_response(*native,"variant spawn selector "+std::to_string(mask)+"/"+std::to_string(variant));
    }
    for (const unsigned count : {0,1,15}) {
        auto native=prepare(0,0xC1); native->memory[0x301]=static_cast<std::uint8_t>(count);
        for (unsigned i=0;i<15;++i) native->memory[0x314+16*i]=0;
        compare_response(*native,"no marked targets");
    }
    for (const unsigned count : {3,8,13})
    for (const unsigned slot : {0,1})
    for (unsigned x=0;x<256;++x) {
        auto native=prepare(slot,0xD2); native->memory[0x17]=0x69;
        native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x317+16*slot]=4;
        native->memory[0x319+16*slot]=static_cast<std::uint8_t>(x >> 6);
        native->memory[0x31A+16*slot]=static_cast<std::uint8_t>(x);
        native->memory[0x31B+16*slot]=static_cast<std::uint8_t>(x*13);
        compare_response(*native,"split borrow and compaction "+std::to_string(count)+"/"+std::to_string(x));
    }
    for (const std::uint8_t mask : {3,5,6,7})
    for (unsigned rng=0;rng<256;++rng) {
        auto native=prepare(0,0xD4); native->memory[0x17]=0x69;
        native->memory[0x4AA]=3; native->memory[0x4AB]=mask;
        native->memory[0x108]=static_cast<std::uint8_t>(rng);
        compare_response(*native,"random variant spawn "+std::to_string(mask)+"/"+std::to_string(rng));
    }
    for (const std::uint8_t second_type : {0xC1,0xC2,0xC3,0xC9}) {
        auto native=prepare(0,0xC1); native->memory[0x301]=3;
        native->memory[0x316]=2;
        native->memory[0x320]=second_type; native->memory[0x324]=0x80; native->memory[0x326]=1;
        native->memory[0x330]=0xC2; native->memory[0x334]=0x80; native->memory[0x336]=1;
        compare_response(*native,"multiple marked ordinary targets");
        expect(native->memory[0x316]==1 && native->memory[0x320]==0xD0);
    }
}

void check_bank_one_shot_router(const MemoryBus& seed) {
    for (unsigned room=0x50;room<=0x69;++room)
    for (const std::uint16_t ammo : {0,1,2,0x100,0xFFFF})
    for (const std::uint8_t pressed : {0,1,0xFF})
    for (const std::uint8_t active : {0,1,2,0xFF})
    for (const std::uint8_t failure : {0,1})
    for (const std::uint8_t count : {0,1,3}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13;
        native->memory[0x17]=static_cast<std::uint8_t>(room); native->memory[0x301]=count;
        native->memory[0x3A]=static_cast<std::uint8_t>(ammo); native->memory[0x3B]=static_cast<std::uint8_t>(ammo >> 8);
        native->memory[0x10D]=pressed; native->memory[0x490]=active;
        native->memory[0x491]=0; native->memory[0x492]=1; native->memory[0x497]=failure;
        native->memory[0x4AA]=0x80; native->memory[0x4AB]=1;
        native->memory[0x119]=0x80; native->memory[0x11C]=0x11;
        native->memory[0x238]=0x40; native->memory[0x23B]=0x60;
        for (unsigned slot=0;slot<15;++slot) {
            const auto type=room==0x69 ? 0xD1 : 0xC2;
            native->memory[0x310+16*slot]=static_cast<std::uint8_t>(type);
            native->memory[0x311+16*slot]=0x40; native->memory[0x312+16*slot]=0x60;
            native->memory[0x314+16*slot]=1; native->memory[0x316+16*slot]=1;
            native->memory[0x31F+16*slot]=0x42;
        }
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; const auto x=scene.advance_pan_zoom_shot_frame(*native,0xA7);
        expect(x.has_value()); std::uint8_t expected_x=0;
        run_rom(*reference,0xAF00,nullptr,&expected_x,0xA7);
        compare(*native,*reference,"full shot router room "+std::to_string(room)); expect(*x==expected_x);
        auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
        for (unsigned address=0;address<10;++address) expect(exported->memory[address]==native->memory[address]);
        for (unsigned address=0x200;address<0x300;++address) expect(exported->memory[address]==native->memory[address]);
        for (unsigned address=0x490;address<0x495;++address) expect(exported->memory[address]==native->memory[address]);
    }
    // $AF4E can request the last HUD target even when the list is empty.
    auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
    native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x50;
    native->memory[0x490]=0; native->memory[0x10D]=0; native->memory[0x301]=0;
    native->memory[0x310]=0xCC; native->memory[0x31E]=4; native->memory[0x4A8]=0;
    auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
    expect(scene.advance_pan_zoom_shot_frame(*native,0).has_value()); run_rom(*reference,0xAF00);
    compare(*native,*reference,"slot-zero HUD completion"); expect(native->memory[0x4A8]==0xA7);
}

void check_bank_one_router_guards_and_lifecycle(const MemoryBus& seed) {
    const auto prepare = [&]() {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=1;
        native->memory[0xFB]=1; native->memory[0x14]=0x13; native->memory[0x17]=0x69;
        native->memory[0x490]=1; native->memory[0x491]=0; native->memory[0x492]=10;
        native->memory[0x301]=1; native->memory[0x497]=0; native->memory[0x10D]=1;
        native->memory[0x119]=0x80; native->memory[0x11C]=0x11;
        native->memory[0x238]=0x40; native->memory[0x23B]=0x60;
        for (unsigned slot=0;slot<15;++slot) {
            native->memory[0x310+16*slot]=0xD2;
            native->memory[0x311+16*slot]=0x40; native->memory[0x312+16*slot]=0x60;
            native->memory[0x314+16*slot]=0; native->memory[0x316+16*slot]=1;
            native->memory[0x317+16*slot]=4; native->memory[0x31F+16*slot]=0x42;
        }
        native->memory[0x4AA]=0x80; native->memory[0x4AB]=3;
        return native;
    };
    for (const unsigned invalid : {0u,1u,2u,4u,5u,6u}) {
        auto native=prepare();
        if (invalid==0) {
            native->memory[0x301]=0xFF; native->memory[0x310]=0xD1;
            native->bank_one[0x2B9D]=0;
        }
        if (invalid==1) {
            native->memory[0x301]=15; native->memory[0x310]=0xD4;
            native->bank_one[0x2BA3]=0;
        }
        if (invalid==2) { native->bank_one[0x2B9F]=0; native->bank_one[0x2BA0]=0; }
        if (invalid==4) {
            native->memory[0x491]=0x83; native->memory[0x492]=1;
            native->bank_one[0x3152]=0; native->bank_one[0x3153]=0x20;
        }
        if (invalid==5) { native->memory[0x301]=16; native->bank_one[0x2BA0]=0; }
        if (invalid==6) native->memory[0x14]=3;
        const auto before=native->memory;
        SceneController scene; expect(!scene.advance_pan_zoom_shot_frame(*native,0xA7));
        expect(native->writes.empty() && native->memory==before && native->hardware_reads==0);
    }
    for (unsigned room=0x50;room<=0x69;++room) {
        auto native=prepare(); native->memory[0x17]=static_cast<std::uint8_t>(room);
        native->memory[0x490]=0; native->memory[0x3A]=2; native->memory[0x3B]=0;
        native->memory[0x310]=room==0x69 ? 0xD2 : 0xC2;
        auto reference=std::make_unique<MemoryBus>(*native); SceneController scene;
        unsigned tick=0;
        do {
            native->writes.clear(); reference->writes.clear();
            const auto incoming=static_cast<std::uint8_t>(tick*11);
            const auto x=scene.advance_pan_zoom_shot_frame(*native,incoming);
            expect(x.has_value()); std::uint8_t expected_x=0;
            run_rom(*reference,0xAF00,nullptr,&expected_x,incoming);
            compare(*native,*reference,"connected shot/hit room "+std::to_string(room)); expect(*x==expected_x);
            native->memory[0x10D]=reference->memory[0x10D]=0;
            expect(++tick<100);
        } while (native->memory[0x490]!=0);
        expect(tick>4 && native->memory[0x491]==4);
        expect(native->memory[0x301]==(room==0x69 ? 2 : 1));
    }
}

void check_scene_ppu_dispatch(const MemoryBus& seed) {
    constexpr std::array<std::uint16_t,11> targets{{
        0x8094,0x809F,0x812B,0x819C,0x81E1,0x81FC,0x8201,0x8206,0x820B,0x821C,0x825D}};
    unsigned prefixes=0, snapshots=0, rejected=0, nmis=0, room_nmis=0, programs=0;
    const auto patch=[](MemoryBus& bus, std::uint8_t state, std::uint16_t target) {
        // Extended table words overlap tile/string DATA, not executed code.
        auto bytes=std::make_shared<std::array<std::uint8_t,16384>>(*bus.bank_three);
        const auto address=0x2C8+static_cast<std::uint8_t>(state<<1);
        (*bytes)[address]=static_cast<std::uint8_t>(target);
        (*bytes)[address+1]=static_cast<std::uint8_t>(target>>8);
        bus.bank_three=bytes;
    };
    const auto fixture=[&](std::uint8_t state, std::uint8_t work) {
        auto source=encounter_fixture(seed,1,state);
        auto bus=std::make_unique<ReadbackMemoryBus>(*source);
        for (unsigned i=0;i<bus->vram.size();++i) bus->vram[i]=static_cast<std::uint8_t>(i*13+7);
        for (unsigned i=0;i<320;++i) bus->memory[0x440+i]=static_cast<std::uint8_t>(i*37+11);
        bus->memory[0x422]=work; bus->memory[0x41F]=work;
        bus->memory[0x425]=work; bus->memory[0x426]=static_cast<std::uint8_t>(work^0xFF);
        bus->memory[0x42D]=static_cast<std::uint8_t>(work^0xF8); bus->memory[0x42E]=work;
        bus->memory[0x427]=1; bus->memory[0x423]=0xA7;
        bus->memory[0x42C]=1; bus->memory[0x429]=work;
        return bus;
    };
    const auto prefix=[&](ReadbackMemoryBus& bus, bool snapshot) {
        auto reference=std::make_unique<ReadbackMemoryBus>(bus);
        EncounterManager manager; manager.import_legacy_state(bus);
        expect(manager.advance_scene_ppu_transition(bus));
        std::uint8_t expected_x=0;
        run_rom(*reference,0x8081,nullptr,&expected_x,0xA7,nullptr,0,nullptr,false,false,true);
        compare(bus,*reference,"scene PPU selected prefix "+std::to_string(prefixes));
        expect(expected_x==0xA7 && bus.vram==reference->vram && bus.ppu_buffer==reference->ppu_buffer &&
            bus.ppu_address==reference->ppu_address && bus.high_next==reference->high_next &&
            bus.hardware_reads==reference->hardware_reads);
        if (snapshot) {
            EncounterManager restored; restored.restore(manager.state());
            auto exported=std::make_unique<MemoryBus>(); exported->memory.fill(0xA5);
            restored.export_legacy_state(*exported);
            for (const auto address : {0x402,0x421,0x422,0x423,0x425,0x426,0x427,0x428,0x429,0x42A,0x42B,0x42C,0x42D,0x42E,0x41F})
                expect(exported->memory[address]==reference->memory[address]);
            for (unsigned i=0;i<72;++i) expect(exported->memory[0x440+i]==reference->memory[0x440+i]);
            ++snapshots;
        }
        ++prefixes;
    };
    for (unsigned raw=0;raw<256;++raw) {
        auto bus=fixture(static_cast<std::uint8_t>(raw),0xFF);
        const auto entry=0x2C8+static_cast<std::uint8_t>(raw<<1);
        const auto target=static_cast<std::uint16_t>((*bus->bank_three)[entry] | ((*bus->bank_three)[entry+1]<<8));
        bool known=false; for (const auto candidate:targets) known|=candidate==target;
        expect(ScenePpuDispatch::read(*bus,static_cast<std::uint8_t>(raw)).has_value()==known);
        if (known) prefix(*bus,true);
        else {
            EncounterManager manager; manager.import_legacy_state(*bus); const auto before=bus->memory;
            expect(!manager.advance_scene_ppu_transition(*bus));
            expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0); ++rejected;
        }
    }
    for (unsigned raw=0;raw<256;++raw)
    for (const auto target:targets)
    for (const std::uint8_t work : {0,1,3,4,0x30,0x40,0xF,0xFE,0xFF}) {
        auto bus=fixture(static_cast<std::uint8_t>(raw),work); patch(*bus,static_cast<std::uint8_t>(raw),target);
        prefix(*bus,work==0xFF);
    }
    for (unsigned work=0;work<256;++work)
    for (const auto target:targets) {
        auto bus=fixture(0x85,static_cast<std::uint8_t>(work)); patch(*bus,0x85,target);
        prefix(*bus,false);
    }
    for (unsigned word=0;word<65536;++word) {
        bool known=false; for (const auto target:targets) known|=target==word;
        if (known) continue;
        auto bus=fixture(0,0xFF); patch(*bus,0,static_cast<std::uint16_t>(word));
        EncounterManager manager; manager.import_legacy_state(*bus); const auto before=bus->memory;
        expect(!manager.advance_scene_ppu_transition(*bus));
        expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0); ++rejected;
    }
    for (unsigned state=0;state<11;++state)
    for (const unsigned alias : {0u,128u})
    for (const auto target:targets)
    for (const std::uint8_t work : {0,0x30,0xFF}) {
        auto bus=fixture(static_cast<std::uint8_t>(state+alias),work);
        patch(*bus,static_cast<std::uint8_t>(state+alias),target);
        SceneController scene; scene.import_legacy_state(*bus);
        // Preserve the derived buffered-PPU fixture on BOTH sides. The
        // generic interrupt helper intentionally uses a plain MemoryBus.
        auto reference=std::make_unique<ReadbackMemoryBus>(*bus);
        NoGameplayCalls calls;
        const auto result=scene.try_advance_interrupt(*bus,calls,0xA7); expect(result.has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC081,nullptr,&expected_x,0xA7,nullptr,0,nullptr,false,false,true);
        compare(*bus,*reference,"scene PPU reassigned complete NMI "+std::to_string(state+alias)+"/"+std::to_string(target));
        expect(calls.count==0 && result->cpu_x==expected_x && bus->hardware_reads==reference->hardware_reads &&
            bus->vram==reference->vram && bus->ppu_address==reference->ppu_address &&
            bus->ppu_buffer==reference->ppu_buffer && bus->high_next==reference->high_next);
        ++nmis;
    }
    for (const std::uint8_t phase : {1,3,4,5,7,0xFF})
    for (const std::uint8_t raw : {4,0x84,0x8A,0xFF})
    for (const auto target:targets) {
        auto bus=room_interrupt_fixture(seed,phase,0,raw); patch(*bus,raw,target);
        SceneController scene; scene.import_legacy_state(*bus);
        compare_interrupt_dispatch(*bus,scene,0xA7,"scene PPU room palette complete NMI "+
            std::to_string(phase)+"/"+std::to_string(raw)+"/"+std::to_string(target)); ++room_nmis;
    }
    for (const std::uint8_t phase : {1,3,4,5,7,0xFF})
    for (const std::uint16_t target : {0x6000,0xFFFF}) {
        auto bus=room_interrupt_fixture(seed,phase,0,4); patch(*bus,4,target);
        const auto before=bus->memory; SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*bus,calls,0x37));
        expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0 && calls.count==0); ++rejected;
    }
    for (const std::uint8_t phase : {1,3,7})
    for (const std::uint8_t raw : {4,0x84})
    for (const auto target:targets) {
        auto bus=scene_program_fixture(seed,phase); bus->memory[0x421]=raw; patch(*bus,raw,target);
        SceneController scene; scene.import_legacy_state(*bus);
        compare_scene_program(*bus,scene,0xA7,"scene PPU copied program"); ++programs;
    }
    std::cout << "Scene PPU dispatch: " << prefixes << " ROM prefixes, " << snapshots << " snapshots, "
              << rejected << " atomic rejects, " << nmis << " bank-three NMIs, " << room_nmis << " room NMIs, " << programs << " copied programs\n";
}

void check_maze_redraw_dispatch(const MemoryBus& seed) {
    constexpr std::array<std::uint16_t,6> targets{{0x82B3,0x82B4,0x82EE,0x82FE,0x8305,0x8308}};
    unsigned prefixes=0, snapshots=0, rejected=0, interrupts=0, rebuilt=0;
    const auto fixture=[&](std::uint8_t request, std::uint8_t facing) {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4;
        bus->memory[0x500]=0x12; bus->memory[0x7C]=request;
        bus->memory[0x51A]=facing; bus->memory[0xFF]=0xFF;
        return bus;
    };
    const auto patch=[](MemoryBus& bus, std::uint8_t request, std::uint16_t target) {
        expect((request&0x7F)<9); // Only the intentional table, never executing code.
        const unsigned address=0x2A1+static_cast<std::uint8_t>(request<<1);
        bus.bank_four[address]=static_cast<std::uint8_t>(target);
        bus.bank_four[address+1]=static_cast<std::uint8_t>(target>>8);
    };
    const auto prefix=[&](MemoryBus& bus, bool snapshot) {
        auto reference=std::make_unique<MemoryBus>(bus);
        MazeRoomManager manager; manager.import_legacy_state(bus);
        const auto result=manager.try_advance_redraw_branch(bus); expect(result.has_value());
        std::uint8_t expected_x=0;
        run_rom(*reference,0x828A,nullptr,&expected_x,0xA7);
        compare(bus,*reference,"maze redraw target prefix "+std::to_string(prefixes));
        expect(*result==expected_x && manager.state().redraw_requested==bus.memory[0x7C]);
        if (snapshot) {
            MazeRoomManager restored; restored.restore(manager.state());
            auto exported=std::make_unique<MemoryBus>(bus);
            exported->memory[0x500]=exported->memory[0x51A]=0xA5;
            exported->memory[0x6D]=exported->memory[0x6E]=0xA5;
            restored.export_legacy_state(*exported);
            for (const auto address : {0x500,0x51A,0x6D,0x6E})
                expect(exported->memory[address]==bus.memory[address]);
            ++snapshots;
        }
        ++prefixes;
    };
    for (unsigned request=0;request<256;++request) {
        auto bus=fixture(static_cast<std::uint8_t>(request),0);
        const unsigned entry=0x2A1+static_cast<std::uint8_t>(request<<1);
        const auto target=static_cast<std::uint16_t>(bus->bank_four[entry] | (bus->bank_four[entry+1]<<8));
        bool known=false; for (const auto candidate:targets) known|=candidate==target;
        const auto dispatch=MazeRedrawDispatch::read(*bus,static_cast<std::uint8_t>(request));
        expect(dispatch.has_value()==known && bus->writes.empty());
        if (known) {
            expect(dispatch->request==request && dispatch->entry_x==static_cast<std::uint8_t>(request<<1));
            if (target!=0x82B4) {
                for (unsigned facing=0;facing<256;++facing) {
                    auto sample=fixture(static_cast<std::uint8_t>(request),static_cast<std::uint8_t>(facing));
                    sample->memory[0xFF]=static_cast<std::uint8_t>(facing);
                    prefix(*sample,facing==255);
                }
            }
        } else {
            const auto before=bus->memory; MazeRoomManager manager; manager.import_legacy_state(*bus);
            const auto state=manager.state();
            expect(!manager.try_advance_redraw_branch(*bus));
            expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0);
            expect(manager.state().frame_state==state.frame_state && manager.state().indirect_handler==state.indirect_handler);
            ++rejected;
        }
    }
    for (unsigned request=0;request<9;++request)
    for (const unsigned alias : {0u,128u})
    for (const auto target:targets) {
        if (target==0x82B4) continue;
        for (unsigned facing=0;facing<256;++facing) {
            const auto raw=static_cast<std::uint8_t>(request+alias);
            auto bus=fixture(raw,static_cast<std::uint8_t>(facing)); patch(*bus,raw,target);
            bus->memory[0xFF]=static_cast<std::uint8_t>(facing);
            prefix(*bus,facing==255);
        }
    }
    // Exhaust every selected word without executing unknown instruction bytes.
    for (unsigned word=0;word<65536;++word) {
        bool known=false; for (const auto candidate:targets) known|=candidate==word;
        if (known) continue;
        auto bus=fixture(0,0xFE); patch(*bus,0,static_cast<std::uint16_t>(word));
        MazeRoomManager manager; manager.import_legacy_state(*bus); const auto before=bus->memory;
        expect(!manager.try_advance_redraw_branch(*bus));
        expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0); ++rejected;
    }
    for (const auto target:targets) {
        if (target==0x82B4) continue;
        for (unsigned request=0;request<9;++request)
        for (const unsigned alias : {0u,128u}) {
            const auto raw=static_cast<std::uint8_t>(request+alias);
            auto bus=fixture(raw,0xFF); patch(*bus,raw,target);
            SceneController scene; scene.import_legacy_state(*bus);
            compare_interrupt_dispatch(*bus,scene,0xA7,"maze relocated redraw complete NMI"); ++interrupts;
        }
    }
    for (const std::uint8_t request : {0,1,3,4,5,6,7,8,0x7B,0x80,0x81,0x83,0x84,0x85,0x86,0x87,0x88,0xFB}) {
        auto bus=fixture(request,0xFE); SceneController scene; scene.import_legacy_state(*bus);
        compare_interrupt_dispatch(*bus,scene,0x37,"maze raw redraw complete NMI"); ++interrupts;
    }
    for (unsigned request=0;request<9;++request)
    for (const unsigned alias : {0u,128u}) {
        const auto raw=static_cast<std::uint8_t>(request+alias);
        auto bus=fixture(raw,0); patch(*bus,raw,0x82B4);
        bus->memory[0xFF]=0xB2; bus->memory[0x501]=0x0E;
        bus->memory[0x514]=0; bus->memory[0x515]=0x60;
        bus->memory[0x516]=bus->memory[0x517]=8;
        bus->memory[0x518]=7; bus->memory[0x519]=0; bus->memory[0x51F]=3;
        bus->memory[0x520]=0x20; bus->memory[0x521]=0; bus->memory[0x522]=0xC1;
        bus->memory[0x523]=0x4A; bus->memory[0x524]=5; bus->memory[0x525]=0x60;
        auto invalid=std::make_unique<MemoryBus>(*bus);
        SceneController scene; scene.import_legacy_state(*bus);
        compare_interrupt_dispatch(*bus,scene,0x37,"maze relocated view rebuild NMI"); ++rebuilt;
        // A relocated rebuild must receive the same source preflight as
        // the original slot, before the prefix samples PPU or commits DMA.
        invalid->memory[0x514]=0; invalid->memory[0x515]=0x20;
        const auto before=invalid->memory; SceneController rejected_scene; NoGameplayCalls calls;
        expect(!rejected_scene.try_advance_interrupt(*invalid,calls,0x37));
        expect(invalid->memory==before && invalid->writes.empty() && invalid->hardware_reads==0 && calls.count==0);
        ++rejected;
    }
    for (const auto target : targets) {
        if (target==0x82B4) continue;
        auto bus=fixture(0,0xFF); patch(*bus,0,target);
        bus->bank_four[target-0x8000]^=0xFF;
        MazeRoomManager manager; manager.import_legacy_state(*bus); const auto before=bus->memory;
        expect(!manager.try_advance_redraw_branch(*bus));
        expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0); ++rejected;
    }
    // A damaged unselected handler no longer rejects an idle return.
    auto idle=fixture(0,0xFF); idle->bank_four[0x305]=0;
    prefix(*idle,true);
    for (const std::uint16_t target : {0x6000,0xFFFF}) {
        auto bus=fixture(0,0); patch(*bus,0,target); const auto before=bus->memory;
        SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*bus,calls,0x37));
        expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0 && calls.count==0);
        ++rejected;
    }
    std::cout << "Maze redraw: " << prefixes << " ROM prefixes, " << snapshots << " snapshots, "
              << rejected << " atomic rejects, " << interrupts << " complete NMIs, " << rebuilt << " rebuild NMIs\n";
}

void check_room_tile_codec(const MemoryBus& seed) {
    unsigned matches=0,rejected=0,snapshots=0,nmis=0,programs=0,frame_rejects=0;
    const auto fixture=[&]() {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=0; bus->mirror_cpu_ram=true;
        bus->memory[0xFB]=0; bus->memory[0x15]=1; bus->memory[0x18]=0; bus->memory[0x19]=0;
        bus->memory[0x111]=0; bus->memory[0x112]=0;
        bus->memory[0x20]=0; bus->memory[0x21]=0x60;
        bus->memory[0x22]=0x20; bus->memory[0x23]=0x60;
        for (unsigned i=0;i<256;++i) bus->memory[0x6000+i]=static_cast<std::uint8_t>(i*17+0xC3);
        return bus;
    };
    const auto check=[&](MemoryBus& native,bool prepare,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native); unsigned unsafe=0; std::uint8_t expected_x=0;
        run_rom(*reference,prepare ? 0xCF13 : 0xCFC2,nullptr,&expected_x,0x37,nullptr,0,nullptr,
            false,false,false,1000000,false,nullptr,nullptr,nullptr,false,
            nullptr,nullptr,nullptr,&unsafe);
        RoomPaletteManager palette; palette.import_legacy_state(native);
        const auto before=native.memory; const auto prior=palette.state();
        const bool accepted=prepare ? palette.try_prepare_tile_lookup(native,native.memory[0x18],
            native.memory[0x19],native.memory[0x111]) :
            palette.try_decode_tile_rows(native,native.memory[0x112],native.mapped);
        expect(accepted==(unsafe==0));
        if (accepted) {
            compare(native,*reference,prepare ? "room live column lookup" : "room live column expansion");
            expect(palette.state().cpu_x_known && palette.state().cpu_x_after==expected_x); ++matches;
        } else {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            expect(palette.state().cpu_x_known==prior.cpu_x_known && palette.state().cpu_x_after==prior.cpu_x_after);
            ++rejected;
        }
        if (snapshot) {
            auto actual=std::make_unique<MemoryBus>(native); palette.export_legacy_state(*actual);
            if (accepted) expect(actual->memory==native.memory);
            else {
                auto old=std::make_unique<MemoryBus>(native); RoomPaletteManager restored;
                restored.restore(prior); restored.export_legacy_state(*old); expect(actual->memory==old->memory);
            }
            ++snapshots;
        }
    };
    for (unsigned pointer=0;pointer<65536;++pointer) {
        for (const unsigned binding : {0x20,0x22}) {
            auto native=fixture(); native->memory[binding]=static_cast<std::uint8_t>(pointer);
            native->memory[binding+1]=static_cast<std::uint8_t>(pointer>>8);
            check(*native,false,(pointer&255)==0);
        }
        auto native=fixture(); std::fill(native->memory.begin()+0x6000,native->memory.begin()+0x6100,0);
        native->memory[0xD028]=static_cast<std::uint8_t>(pointer);
        native->memory[0xD029]=static_cast<std::uint8_t>(pointer>>8);
        check(*native,false,(pointer&255)==0);
    }
    for (unsigned coarse=0;coarse<256;++coarse)
    for (unsigned fine=0;fine<256;++fine)
    for (const unsigned marker : {0,1,2}) {
        auto native=fixture(); native->memory[0x18]=static_cast<std::uint8_t>(coarse);
        native->memory[0x19]=static_cast<std::uint8_t>(fine); native->memory[0x15]=static_cast<std::uint8_t>(marker);
        native->memory[0x111]=static_cast<std::uint8_t>(coarse^fine);
        check(*native,true,fine==255);
    }
    for (unsigned selector=0;selector<256;++selector)
    for (unsigned pattern=0;pattern<256;++pattern) {
        auto native=fixture(); native->memory[0x111]=static_cast<std::uint8_t>(selector);
        native->memory[0x160]=static_cast<std::uint8_t>(pattern);
        native->memory[0x161]=static_cast<std::uint8_t>(pattern^0xA7);
        native->memory[0x19]=static_cast<std::uint8_t>(pattern);
        check(*native,true,pattern==255);
        native=fixture(); native->memory[0x112]=static_cast<std::uint8_t>(selector);
        for (unsigned i=0;i<32;++i) native->memory[0x6000+i]=static_cast<std::uint8_t>(pattern+i*31);
        check(*native,false,pattern==255);
    }
    for (const unsigned mapped : {0,1,2,3,4,5,6})
    for (unsigned shadow=0;shadow<256;++shadow) {
        auto native=fixture(); native->mapped=static_cast<std::uint8_t>(mapped);
        native->memory[0xFB]=static_cast<std::uint8_t>(shadow); check(*native,false,true);
    }
    const auto bind_source=[&](MemoryBus& bus,unsigned strip,unsigned table=0x6200) {
        auto bank=std::make_shared<std::array<std::uint8_t,16384>>(*bus.bank_zero);
        std::fill(bank->begin()+0x4B5,bank->begin()+0x4C5,0); bus.bank_zero=bank;
        bus.memory[0xCF74]=static_cast<std::uint8_t>(strip);
        bus.memory[0xCF75]=static_cast<std::uint8_t>(strip>>8);
        bus.memory[0xD028]=static_cast<std::uint8_t>(table);
        bus.memory[0xD029]=static_cast<std::uint8_t>(table>>8);
        bus.memory[0x111]=bus.memory[0x112]=0;
        bus.memory[0x19]=8; bus.memory[0x10B]=0x80; bus.memory[0x15]=0;
    };
    for (const unsigned phase : {1,3,4,5})
    for (const unsigned strip : {0x6000,0x800,0xFFF8})
    for (const unsigned table : {0x6200,0x1A00,0xFFFC}) {
        auto native=room_interrupt_fixture(seed,static_cast<std::uint8_t>(phase),0,0);
        native->mirror_cpu_ram=true; bind_source(*native,strip,table);
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"room live columns complete NMI");
        expect(std::any_of(native->writes.begin(),native->writes.end(),[](const auto& write){return write.first==0xF6;}));
        ++nmis;
    }
    for (const unsigned phase : {1,4})
    for (const unsigned strip : {0x6000,0x800,0xFFF8}) {
        auto native=scene_program_fixture(seed,static_cast<std::uint8_t>(phase));
        native->mirror_cpu_ram=true; bind_source(*native,strip);
        SceneController scene; scene.import_legacy_state(*native);
        compare_scene_program(*native,scene,0x37,"room live columns copied program"); ++programs;
        expect(std::any_of(native->writes.begin(),native->writes.end(),[](const auto& write){return write.first==0xF6;}));
    }
    for (const unsigned phase : {1,3,4,5})
    for (const unsigned reason : {0,1,2}) {
        auto native=room_interrupt_fixture(seed,static_cast<std::uint8_t>(phase),0,0);
        bind_source(*native,reason==0 ? 0x2000 : 0x6000,reason==1 ? 0x2000 : 0x6200);
        if (reason==2) native->memory[0x18]=0x10; // Actual metadata read in unowned stack range.
        const auto before=native->memory; SceneController scene; scene.import_legacy_state(*native);
        NoGameplayCalls calls;
        struct Input final : InputSource { unsigned count=0; InputFrame sample() override {++count;return {};} } input;
        expect(!scene.try_advance_room_interrupt(*native,calls,0x37,&input));
        expect(native->memory==before && native->writes.empty() && native->controller_reads==0 &&
            native->hardware_reads==0 && calls.count==0 && input.count==0); ++frame_rejects;
    }
    for (const unsigned phase : {1,4}) {
        auto native=scene_program_fixture(seed,static_cast<std::uint8_t>(phase));
        bind_source(*native,0x2000); const auto before=native->memory;
        SceneController scene; scene.import_legacy_state(*native); NoGameplayCalls calls;
        expect(!scene.try_advance_scene_ram_program(*native,calls,0x37));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0); ++frame_rejects;
    }
    std::printf("Room tile codec: %u ROM matches, %u atomic source rejects, %u snapshots, %u complete NMIs, %u copied programs, %u enclosing rejects\n",
        matches,rejected,snapshots,nmis,programs,frame_rejects);
}

void check_pan_zoom_columns(const MemoryBus& seed) {
    unsigned matches=0,rejected=0,snapshots=0,nmis=0;
    const auto fixture=[&]() {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=2; bus->mirror_cpu_ram=true;
        bus->memory[0xFB]=2; bus->memory[0x15]=1;
        bus->memory[0x18]=0; bus->memory[0x19]=0x10;
        bus->memory[0x2C]=0; bus->memory[0x2D]=0x60;
        bus->memory[0x20]=0; bus->memory[0x21]=0x60;
        bus->memory[0x22]=0x20; bus->memory[0x23]=0x60;
        bus->memory[0x111]=0; bus->memory[0x112]=0;
        for (unsigned i=0;i<256;++i) bus->memory[0x6000+i]=static_cast<std::uint8_t>(i*17+0xC3);
        return bus;
    };
    const auto check=[&](MemoryBus& native,unsigned stage,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native); unsigned unsafe=0;
        std::uint8_t expected_x=0;
        const auto entry=static_cast<std::uint16_t>(stage==0 ? 0xC711 : stage==1 ? 0xC77C : 0xD042);
        run_rom(*reference,entry,nullptr,&expected_x,0x37,nullptr,0,nullptr,
            false,false,false,1000000,false,nullptr,nullptr,nullptr,false,
            nullptr,nullptr,nullptr,&unsafe);
        RoomPaletteManager palette; palette.import_legacy_state(native);
        const auto before=native.memory; const auto old=palette.state();
        bool accepted=false;
        if (stage==0) accepted=palette.prepare_pan_zoom_tile_lookup(native,
            static_cast<std::uint16_t>(native.memory[0x2C]|(native.memory[0x2D]<<8)),
            native.memory[0x18],native.memory[0x19],native.memory[0x111]);
        if (stage==1) accepted=palette.decode_pan_zoom_tile_rows(native,native.memory[0x112],native.mapped);
        if (stage==2) accepted=palette.try_merge_scroll_band_attributes(native,native.memory[0x19]);
        expect(accepted==(unsafe==0));
        if (accepted) {
            compare(native,*reference,"pan/zoom live column stage "+std::to_string(stage));
            expect(palette.state().cpu_x_known && palette.state().cpu_x_after==expected_x); ++matches;
        } else {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            expect(palette.state().cpu_x_known==old.cpu_x_known && palette.state().cpu_x_after==old.cpu_x_after);
            ++rejected;
        }
        if (snapshot) {
            auto actual=std::make_unique<MemoryBus>(native); palette.export_legacy_state(*actual);
            if (accepted) expect(actual->memory==native.memory);
            else {
                auto prior=std::make_unique<MemoryBus>(native); RoomPaletteManager restored;
                restored.restore(old); restored.export_legacy_state(*prior);
                expect(actual->memory==prior->memory);
            }
            ++snapshots;
        }
    };
    for (unsigned pointer=0;pointer<65536;++pointer) {
        {
            auto native=fixture(); native->memory[0x2C]=static_cast<std::uint8_t>(pointer);
            native->memory[0x2D]=static_cast<std::uint8_t>(pointer>>8);
            check(*native,0,(pointer&255)==0);
        }
        for (const unsigned stage : {1,2}) {
            auto native=fixture(); native->memory[0x20]=static_cast<std::uint8_t>(pointer);
            native->memory[0x21]=static_cast<std::uint8_t>(pointer>>8);
            check(*native,stage,(pointer&255)==0);
        }
        {
            auto native=fixture(); std::fill(native->memory.begin()+0x6000,native->memory.begin()+0x6100,0);
            native->memory[0xC7DC]=static_cast<std::uint8_t>(pointer);
            native->memory[0xC7DD]=static_cast<std::uint8_t>(pointer>>8);
            check(*native,1,(pointer&255)==0);
        }
    }
    for (const unsigned stage : {1,2})
    for (unsigned pointer=0;pointer<65536;++pointer) {
        auto native=fixture(); native->memory[0x22]=static_cast<std::uint8_t>(pointer);
        native->memory[0x23]=static_cast<std::uint8_t>(pointer>>8);
        check(*native,stage,(pointer&255)==0);
    }
    for (unsigned selector=0;selector<256;++selector)
    for (unsigned pattern=0;pattern<256;++pattern) {
        auto native=fixture(); native->memory[0x111]=static_cast<std::uint8_t>(selector);
        native->memory[0x18]=static_cast<std::uint8_t>(pattern);
        native->memory[0x19]=static_cast<std::uint8_t>(pattern^0xA7);
        native->memory[0x15]=static_cast<std::uint8_t>(pattern%3);
        native->memory[0x6000]=static_cast<std::uint8_t>(pattern);
        check(*native,0,pattern==255);
        native=fixture(); native->memory[0x112]=static_cast<std::uint8_t>(selector);
        for (unsigned i=0;i<32;++i) native->memory[0x6000+i]=static_cast<std::uint8_t>(pattern+i*31);
        check(*native,1,pattern==255);
    }
    // C77C forces bank two at both writes, regardless of incoming shadow.
    for (const unsigned mapped : {0,1,2,3,4,5,6})
    for (unsigned shadow=0;shadow<256;++shadow) {
        auto native=fixture(); native->mapped=static_cast<std::uint8_t>(mapped);
        native->memory[0xFB]=static_cast<std::uint8_t>(shadow); check(*native,1,true);
    }
    // Complete native setup gives the live frame its normal PPU/RAM stub.
    const auto live=[&](unsigned room) {
        auto bus=std::make_unique<MemoryBus>(seed);
        std::fill(bus->memory.begin(),bus->memory.begin()+0x800,0);
        bus->mapped=2; bus->memory[0xFB]=2; bus->memory[0x14]=0x10;
        bus->memory[0x17]=static_cast<std::uint8_t>(room); bus->memory[0x38]=0xC8;
        bus->memory[0x3A]=0x90; bus->memory[0x3B]=1;
        SceneController setup; NoGameplayCalls calls;
        for (unsigned frame=0;bus->memory[0x14]!=0x13;++frame)
            expect(frame<32 && setup.try_advance_bank_two_interrupt(*bus,calls));
        expect(calls.count==0); bus->writes.clear(); bus->hardware_reads=bus->controller_reads=0;
        bus->sprite_waits=bus->elapsed_cycles=0; return bus;
    };
    for (const unsigned room : {0x50,0x51,0x69})
    for (const unsigned stream : {0x6000,0x6800,0x800,0xFFF0})
    for (const unsigned strip : {0x6200,0x1A00,0xFFF8}) {
        auto native=live(room); native->mirror_cpu_ram=true;
        native->memory[0x2C]=static_cast<std::uint8_t>(stream);
        native->memory[0x2D]=static_cast<std::uint8_t>(stream>>8);
        native->memory[0x111]=0; native->memory[0x112]=0;
        native->memory[0x19]=8; native->memory[0x10B]=0x80; native->memory[0x15]=0;
        // C711's resulting pair is literal strip with packed offset zero.
        const auto column=static_cast<std::uint8_t>(((native->memory[0x18]+1)&3)<<5);
        const auto store=[&](unsigned address,std::uint8_t value) {
            if (address<0x2000) address&=0x7FF;
            native->memory[address]=value;
        };
        store(static_cast<std::uint16_t>(stream+column),0);
        store(static_cast<std::uint16_t>(stream+column+1),0);
        native->memory[0xC75B]=static_cast<std::uint8_t>(strip);
        native->memory[0xC75C]=static_cast<std::uint8_t>(strip>>8);
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"pan/zoom live CPU columns complete NMI"); ++nmis;
    }
    auto unsupported=live(0x50); unsupported->memory[0x19]=8; unsupported->memory[0x10B]=0x80;
    unsupported->memory[0x2C]=0; unsupported->memory[0x2D]=0x20;
    unsupported->memory[0x15]=0;
    const auto before=unsupported->memory; NoGameplayCalls calls;
    SceneController scene; scene.import_legacy_state(*unsupported);
    expect(!scene.try_advance_bank_two_interrupt(*unsupported,calls));
    expect(unsupported->memory==before && unsupported->writes.empty() && unsupported->hardware_reads==0 &&
        unsupported->controller_reads==0 && calls.count==0);
    std::printf("Pan/zoom columns: %u ROM matches, %u atomic source rejects, %u snapshots, %u complete NMIs\n",
        matches,rejected,snapshots,nmis);
}

void check_maze_compaction(const MemoryBus& seed) {
    unsigned compactions=0,reorientations=0,snapshots=0,nmis=0,scene_snapshots=0;
    const auto fixture=[&](unsigned salt) {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4;
        for (unsigned offset=0;offset<0x1E0;++offset)
            bus->memory[0x300+offset]=static_cast<std::uint8_t>(salt+offset*17+(offset>>4)*13);
        bus->memory[0]=0xA5; bus->memory[1]=0xAD;
        bus->memory[5]=0x37; bus->memory[6]=0xC0;
        return bus;
    };
    const auto check=[&](MemoryBus& native,bool compact,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native);
        run_rom(*reference,compact ? 0xC43D : 0x8B2D);
        MazeRoomManager maze; maze.import_legacy_state(native);
        expect(compact ? maze.compact_current_view_object(native) : maze.reorient_view_objects(native));
        compare(native,*reference,compact ? "maze wrapped compaction" : "maze wrapped turn reorientation");
        if (compact) ++compactions; else ++reorientations;
        if (snapshot) {
            auto actual=std::make_unique<MemoryBus>(native); maze.export_legacy_state(*actual);
            expect(actual->memory==native.memory); ++snapshots;
        }
    };
    for (unsigned count=0;count<256;++count)
    for (unsigned destination=0;destination<16;++destination)
    for (const unsigned high : {0,3,0xFF})
    for (const unsigned salt : {0,0x53,0xFF}) {
        auto native=fixture(salt+count); native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0]=static_cast<std::uint8_t>(16*destination);
        native->memory[1]=static_cast<std::uint8_t>(high);
        check(*native,true,salt==0xFF && high==0xFF);
    }
    // Full type/movement byte coverage on the wrapped header path.
    for (unsigned type=0;type<256;++type)
    for (unsigned movement=0;movement<256;++movement) {
        auto native=fixture(type+movement); native->memory[0x301]=16;
        native->memory[0x300]=static_cast<std::uint8_t>(type);
        native->memory[0x72]=static_cast<std::uint8_t>(movement);
        check(*native,false,movement==255);
    }
    for (unsigned count=0;count<256;++count)
    for (unsigned movement=0;movement<256;++movement) {
        auto native=fixture(count+movement); native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x72]=static_cast<std::uint8_t>(movement);
        for (unsigned slot=0;slot<16;++slot)
            native->memory[0x300+16*slot]=static_cast<std::uint8_t>(count*13+movement+slot*11);
        check(*native,false,movement==255);
    }
    // Unknown neutral header bytes must survive a snapshot without repairs.
    for (const unsigned address : {0x306,0x307,0x30C,0x30F})
    for (unsigned value=0;value<256;++value) {
        auto native=fixture(value); native->memory[0x301]=0;
        native->memory[address]=static_cast<std::uint8_t>(value);
        check(*native,false,true);
    }
    for (const unsigned offset : {1,7,15,17,0xFF}) {
        auto native=fixture(0xA7); native->memory[0]=static_cast<std::uint8_t>(offset);
        const auto before=native->memory;
        MazeRoomManager maze; maze.import_legacy_state(*native);
        const auto old=maze.state();
        expect(!maze.compact_current_view_object(*native));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0);
        auto actual=std::make_unique<MemoryBus>(*native); maze.export_legacy_state(*actual);
        auto expected=std::make_unique<MemoryBus>(*native); MazeRoomManager prior;
        prior.restore(old); prior.export_legacy_state(*expected);
        expect(actual->memory==expected->memory);
    }
    for (const unsigned count : {0,1,2,15,16,17,31,32,127,128,240,255})
    for (const unsigned movement : {0,1,2,3})
    for (const unsigned header_type : {0,0xC6}) {
        auto native=interrupt_fixture(seed,4); native->mapped=4;
        native->memory[0x500]=0x0B; native->memory[0x501]=0x0E;
        native->memory[0x514]=3; native->memory[0x515]=0x95;
        native->memory[0x516]=8; native->memory[0x517]=8;
        native->memory[0x518]=7; native->memory[0x519]=7;
        native->memory[0x72]=static_cast<std::uint8_t>(movement);
        native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x300]=static_cast<std::uint8_t>(header_type);
        for (unsigned record=1;record<16;++record) native->memory[0x300+16*record]=0xC6;
        // Retain the header/last record on turns, then remove record 14.
        // At a wrapped count this copies real $0400 data into the object
        // page and clears the shared block; scene snapshots must reconcile it.
        native->memory[0x3E0]=0xFF;
        for (unsigned offset=0;offset<0xE0;++offset)
            native->memory[0x400+offset]=static_cast<std::uint8_t>(offset*13+0xA7);
        MazeRoomManager setup; setup.import_legacy_state(*native); setup.install_ppu_upload_stub(*native);
        native->writes.clear();
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"maze wrapped turn complete NMI"); ++nmis;
        auto actual=std::make_unique<MemoryBus>(*native); scene.export_legacy_state(*actual);
        expect(actual->memory==native->memory); ++scene_snapshots;
    }
    std::printf("Maze compaction: %u direct removals, %u reorientations, %u snapshots, %u complete NMIs, %u scene snapshots\n",
        compactions,reorientations,snapshots,nmis,scene_snapshots);
}

void check_maze_attack(const MemoryBus& seed) {
    unsigned compared=0,rejected=0,snapshots=0,nmis=0;
    constexpr std::array<std::uint16_t,6> handlers{0x8E90,0x8E92,0x8E9C,0x8EA8,0x8EB4,0x8EBE};
    const auto fixture=[&]() {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4;
        bus->memory[0x6F]=1; bus->memory[0x10D]=1; bus->memory[0x207]=0x78;
        return bus;
    };
    const auto check=[&](MemoryBus& native,std::uint8_t incoming=0x37,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native); bool unknown=false;
        run_rom(*reference,0x8D25,nullptr,nullptr,incoming,nullptr,0,nullptr,
            false,false,false,1000000,false,nullptr,nullptr,nullptr,false,
            nullptr,nullptr,nullptr,nullptr,0,nullptr,&unknown);
        MazeRoomManager maze; maze.import_legacy_state(native);
        SpriteMotionManager sprites; sprites.import_legacy_state(native);
        GameplayVitalsManager vitals; vitals.import_legacy_state(native);
        AudioSequenceManager audio; audio.import_legacy_state(native);
        const auto maze_before=maze.state(); const auto sprites_before=sprites.state();
        const auto audio_before=audio.state(); const auto before=native.memory;
        const bool accepted=maze.try_advance_input(native,native.memory[0x10D],sprites,vitals,audio,incoming);
        expect(accepted==!unknown);
        if (accepted) { compare(native,*reference,"maze ordered raw-count attack"); ++compared; }
        else {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            ++rejected;
        }
        if (snapshot) {
            auto actual=std::make_unique<MemoryBus>(native);
            maze.export_legacy_state(*actual); sprites.export_legacy_state(*actual); audio.export_legacy_state(*actual);
            if (accepted) expect(actual->memory==native.memory);
            else {
                auto prior=std::make_unique<MemoryBus>(native);
                MazeRoomManager old_maze; old_maze.restore(maze_before); old_maze.export_legacy_state(*prior);
                SpriteMotionManager old_sprites; old_sprites.restore(sprites_before); old_sprites.export_legacy_state(*prior);
                AudioSequenceManager old_audio; old_audio.restore(audio_before); old_audio.export_legacy_state(*prior);
                expect(actual->memory==prior->memory);
            }
            ++snapshots;
        }
    };
    // Every raw count, every masked type (including adjacent code words),
    // both action bits and their high latch. Noncandidate records remain inert.
    for (unsigned count=0;count<256;++count)
    for (unsigned type=0;type<64;++type)
    for (const unsigned action : {0,0x40,0x80,0xC0}) {
        auto native=fixture(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        const auto base=0x300+16*(count&15);
        native->memory[base]=static_cast<std::uint8_t>(type|((count&3)<<6));
        if ((count&15)!=0) native->memory[base+1]=static_cast<std::uint8_t>(count);
        native->memory[base+2]=static_cast<std::uint8_t>((count&1) ? 0x50 : 0x78);
        native->memory[base+5]=static_cast<std::uint8_t>(count&1);
        native->memory[base+9]=static_cast<std::uint8_t>(action);
        check(*native,static_cast<std::uint8_t>(count),type==63 && action==0xC0);
    }
    // Reassign only the 45 table words before executable $8E90. Actual
    // target identity, not the selecting slot, decides all six behaviors.
    for (unsigned type=0;type<45;++type)
    for (const auto handler : handlers)
    for (const unsigned count : {1,2,15,16,17,32,128,255})
    for (unsigned condition=0;condition<8;++condition) {
        auto native=fixture(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        const auto base=0x300+16*(count&15);
        native->memory[base]=static_cast<std::uint8_t>(type);
        if ((count&15)!=0) native->memory[base+1]=(condition&1) ? 0x44 : 0x43;
        native->memory[base+2]=(condition&2) ? 0x78 : 0x77;
        native->memory[base+5]=static_cast<std::uint8_t>(condition&4);
        native->memory[base+9]=0x40;
        native->bank_four[0xE36+2*type]=static_cast<std::uint8_t>(handler);
        native->bank_four[0xE37+2*type]=static_cast<std::uint8_t>(handler>>8);
        check(*native,0xA7,condition==7);
    }
    for (unsigned target=0;target<65536;++target) {
        auto native=fixture(); native->memory[0x301]=1; native->memory[0x319]=0x40;
        native->bank_four[0xE36]=static_cast<std::uint8_t>(target);
        native->bank_four[0xE37]=static_cast<std::uint8_t>(target>>8);
        check(*native,0xFF,(target&255)==0);
    }
    // A later record's hit makes an earlier unknown handler unreachable;
    // a miss must expose that handler and reject before the queue write.
    for (const auto handler : handlers)
    for (const unsigned match : {0,1}) {
        auto native=fixture(); native->memory[0x301]=2;
        native->memory[0x310]=0; native->memory[0x319]=0x40;
        native->memory[0x320]=1; native->memory[0x321]=0x44;
        native->memory[0x322]=match ? 0x78 : 0x77; native->memory[0x329]=0x40;
        native->bank_four[0xE36]=0; native->bank_four[0xE37]=0x20;
        native->bank_four[0xE38]=static_cast<std::uint8_t>(handler);
        native->bank_four[0xE39]=static_cast<std::uint8_t>(handler>>8);
        check(*native,0x37,true);
    }
    for (unsigned queue=0;queue<256;++queue)
    for (const unsigned incoming : {0,1,0x37,0xFF})
    for (const unsigned ammo : {0,1,0x100,0x190,0xFFFF}) {
        auto native=fixture(); native->memory[0x301]=16; native->memory[0x300]=2;
        native->memory[0x309]=0x40; native->memory[0x6E0]=static_cast<std::uint8_t>(queue);
        native->memory[0x3A]=static_cast<std::uint8_t>(ammo);
        native->memory[0x3B]=static_cast<std::uint8_t>(ammo>>8);
        check(*native,static_cast<std::uint8_t>(incoming),queue==255);
    }
    for (unsigned pressed=0;pressed<256;++pressed)
    for (unsigned aim=0;aim<256;++aim) {
        auto native=fixture(); native->memory[0x10D]=static_cast<std::uint8_t>(pressed);
        native->memory[0x207]=static_cast<std::uint8_t>(aim);
        native->memory[0x301]=static_cast<std::uint8_t>(aim);
        check(*native,0x37,aim==255);
    }
    for (const unsigned count : {0,1,2,15,16,17,31,32,127,128,240,255})
    for (const unsigned pressed : {1,2,0x40,0x80,0xFF}) {
        auto native=fixture(); native->memory[0x500]=8;
        native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->use_controller_samples=true;
        for (unsigned bit=0;bit<8;++bit) native->controller_samples[0][bit]=(pressed>>bit)&1;
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"maze busy raw-count complete NMI"); ++nmis;
    }
    // Unknown earlier type remains unreachable when the reverse scan hits.
    auto native=fixture(); native->memory[0x500]=8; native->memory[0x301]=2;
    native->memory[0x310]=0; native->memory[0x319]=0x40;
    native->bank_four[0xE36]=0; native->bank_four[0xE37]=0x20;
    native->memory[0x320]=2; native->memory[0x329]=0x40;
    native->use_controller_samples=true; native->controller_samples[0][0]=1;
    SceneController scene; scene.import_legacy_state(*native);
    compare_interrupt_dispatch(*native,scene,0xA7,"maze early hit skips unknown target NMI"); ++nmis;
    auto unsupported=fixture(); unsupported->memory[0x500]=8; unsupported->memory[0x301]=16;
    unsupported->memory[0x300]=63; unsupported->memory[0x309]=0x40;
    const auto before=unsupported->memory; NoGameplayCalls calls;
    SceneController rejected_scene; rejected_scene.import_legacy_state(*unsupported);
    expect(!rejected_scene.try_advance_bank_four_maze_interrupt(*unsupported,calls));
    expect(unsupported->memory==before && unsupported->writes.empty() && unsupported->controller_reads==0 &&
        unsupported->hardware_reads==0 && calls.count==0);
    std::printf("Maze busy attack: %u ROM matches, %u atomic target rejects, %u snapshots, %u complete NMIs\n",
        compared,rejected,snapshots,nmis);
}

void check_maze_input_navigation(const MemoryBus& seed) {
    unsigned finite=0, cycles=0, snapshots=0, folds=0, navigation=0, nmis=0;
    const auto fixture=[&]() {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4;
        bus->memory[0x51F]=3;
        return bus;
    };
    const auto check_input=[&](MemoryBus& native,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native); bool cycle=false;
        run_rom(*reference,0x8D25,nullptr,nullptr,0x37,nullptr,0,nullptr,
            false,false,false,1000000,false,&cycle);
        MazeRoomManager maze; maze.import_legacy_state(native);
        SpriteMotionManager sprites; sprites.import_legacy_state(native);
        GameplayVitalsManager vitals; vitals.import_legacy_state(native);
        const auto before=native.memory; const auto state_before=maze.state();
        const bool handled=maze.try_advance_idle_input(native,native.memory[0x10D],sprites,vitals);
        expect(handled==!cycle);
        if (handled) { compare(native,*reference,"maze exact idle input"); ++finite; }
        else {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            ++cycles;
        }
        if (snapshot) {
            auto exported=std::make_unique<MemoryBus>(native); maze.export_legacy_state(*exported);
            auto expected=std::make_unique<MemoryBus>(native);
            MazeRoomManager restored; restored.restore(handled ? maze.state() : state_before);
            restored.export_legacy_state(*expected);
            expect(exported->memory==expected->memory);
            if (handled) expect(exported->memory==native.memory);
            ++snapshots;
        }
    };
    // Every raw count and first action byte, with unrelated later/header
    // flags. No native admission result is used to predict the ROM path.
    for (unsigned count=0;count<256;++count)
    for (unsigned first=0;first<256;++first) {
        auto native=fixture(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        for (unsigned slot=0;slot<16;++slot)
            native->memory[0x309+16*slot]=static_cast<std::uint8_t>(first+slot*37+count);
        native->memory[0x319]=static_cast<std::uint8_t>(first);
        native->memory[0x10D]=1;
        native->memory[0x51F]=static_cast<std::uint8_t>(count^first);
        if ((count&1)==0) native->memory[0x3A]=native->memory[0x3B]=0;
        check_input(*native,first==255);
    }
    for (const unsigned count : {0,1,2,15,16,17,255})
    for (const unsigned first : {0,0x20,0x40,0x60,0xA0,0xFF})
    for (unsigned selected=0;selected<256;++selected)
    for (const unsigned charges : {0,1,3,4,255}) {
        auto native=fixture(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x309+16*(count&15)]=static_cast<std::uint8_t>(selected);
        native->memory[0x319]=static_cast<std::uint8_t>(first);
        native->memory[0x51F]=static_cast<std::uint8_t>(charges); native->memory[0x10D]=0xFF;
        check_input(*native,selected==255 && charges==4);
    }
    for (unsigned ammo=0;ammo<65536;++ammo) {
        auto native=fixture(); native->memory[0x3A]=static_cast<std::uint8_t>(ammo);
        native->memory[0x3B]=static_cast<std::uint8_t>(ammo>>8);
        native->memory[0x38]=static_cast<std::uint8_t>(ammo);
        native->memory[0x10D]=4; check_input(*native,ammo==0 || ammo==0x190 || ammo==65535);
    }
    for (unsigned count=0;count<256;++count)
    for (unsigned pattern=0;pattern<256;++pattern) {
        auto native=fixture(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        for (unsigned slot=0;slot<16;++slot)
            native->memory[0x30A+16*slot]=static_cast<std::uint8_t>(pattern+slot*17);
        auto reference=std::make_unique<MemoryBus>(*native); std::uint8_t expected_x=0;
        const auto incoming=static_cast<std::uint8_t>(pattern^0xA7);
        run_rom(*reference,0x9603,nullptr,&expected_x,incoming,nullptr,0x961C);
        MazeRoomManager maze; maze.import_legacy_state(*native);
        expect(maze.prepare_navigation_blockers(*native,incoming)==expected_x);
        compare(*native,*reference,"maze raw-count blocker prefix"); ++folds;
        if (pattern==255) {
            auto exported=std::make_unique<MemoryBus>(*native); maze.export_legacy_state(*exported);
            expect(exported->memory==native->memory); ++snapshots;
        }
    }
    // All input bytes after the blocker prefix. No room-event dispatch is
    // required here: forward selector zero uses ordinary grid movement.
    for (unsigned count=0;count<256;++count)
    for (unsigned pressed=0;pressed<256;++pressed) {
        auto native=fixture(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x10D]=static_cast<std::uint8_t>(pressed);
        native->memory[0x518]=3; native->memory[0x519]=4;
        native->memory[0x516]=8; native->memory[0x517]=8;
        native->memory[0x51A]=static_cast<std::uint8_t>(pressed>>4);
        native->memory[0x30A]=0x80;
        for (unsigned slot=1;slot<16;++slot)
            native->memory[0x30A+16*slot]=static_cast<std::uint8_t>((pressed+slot*7)&0xE0);
        auto reference=std::make_unique<MemoryBus>(*native);
        run_rom(*reference,0x9603);
        MazeRoomManager maze; maze.import_legacy_state(*native);
        expect(maze.advance_standard_navigation(*native,static_cast<std::uint8_t>(pressed)));
        compare(*native,*reference,"maze raw-count complete navigation"); ++navigation;
    }
    for (const unsigned count : {0,1,2,15,16,17,31,32,127,128,240,255})
    for (const unsigned frame : {6,8}) {
        auto native=fixture(); native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x500]=static_cast<std::uint8_t>(frame);
        native->memory[0x30A]=0x80;
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"maze raw-count complete NMI"); ++nmis;
    }
    for (const unsigned count : {0,1,2,15,16,17,32,255})
    for (const unsigned action : {0x20,0x40,0x60}) {
        auto native=fixture(); native->memory[0x500]=8;
        native->memory[0x301]=static_cast<std::uint8_t>(count);
        native->memory[0x319]=static_cast<std::uint8_t>(action);
        if (action==0x20)
            native->memory[0x309+16*(count&15)]=0x20;
        native->use_controller_samples=true; native->controller_samples[0][0]=1;
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0xA7,"maze newly pressed A complete NMI"); ++nmis;
    }
    // Standard-frame admission must reject a possible sampled A cycle
    // before polling or committing the NMI prefix.
    auto rejected=fixture(); rejected->memory[0x500]=8; rejected->memory[0x301]=2;
    rejected->memory[0x319]=0x20; rejected->memory[0x329]=0;
    const auto before=rejected->memory;
    SceneController scene; scene.import_legacy_state(*rejected); NoGameplayCalls calls;
    expect(!scene.try_advance_bank_four_maze_interrupt(*rejected,calls));
    expect(rejected->memory==before && rejected->writes.empty() && rejected->controller_reads==0 &&
        rejected->hardware_reads==0 && calls.count==0);
    std::printf("Maze input/navigation: %u finite, %u cycles rejected, %u snapshots, %u blocker folds, %u navigation passes, %u NMIs\n",
        finite,cycles,snapshots,folds,navigation,nmis);
}

void check_maze_room_events(const MemoryBus& seed) {
    unsigned compared=0,rejected=0,cycles=0,unknown=0,snapshots=0,navigation=0,scene_entries=0,nmis=0;
    constexpr std::array<std::uint16_t,14> targets{0x85D3,0x85D8,0x85DF,0x85E6,0x85ED,
        0x85F4,0x860D,0x861D,0x8629,0x8657,0x866A,0x8680,0x86AB,0x86B4};
    const auto bind=[](MemoryBus& bus,unsigned selector,unsigned table,unsigned pointer) {
        const auto index=static_cast<std::uint8_t>(selector<<1);
        bus.bank_four[table-0x8000+index]=static_cast<std::uint8_t>(pointer);
        bus.bank_four[table-0x8000+index+1]=static_cast<std::uint8_t>(pointer>>8);
    };
    const auto fixture=[&](unsigned selector=0) {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4; bus->mirror_cpu_ram=true;
        bus->memory[0x501]=static_cast<std::uint8_t>(selector);
        bus->memory[0x518]=3; bus->memory[0x519]=4; bus->memory[0x51A]=2;
        bus->memory[0x516]=8; bus->memory[0x517]=8;
        bind(*bus,selector,0x976E,0x6000); bind(*bus,selector,0x9792,0x6100);
        bind(*bus,selector,0x97B6,0x6200);
        bus->memory[0x6000]=0x34; bus->memory[0x6001]=0xFF;
        bus->memory[0x6100]=2; bus->memory[0x6200]=0x80;
        bus->memory[0x7D]=0xD4; bus->memory[0x7E]=0x80; bus->memory[0x7F]=1;
        bus->memory[0x84]=0xA5; bus->memory[0x6D]=0xEF; bus->memory[0x6E]=0xBE;
        return bus;
    };
    const auto check=[&](MemoryBus& native,std::uint8_t incoming=0x37,bool snapshot=false,bool nav=false) {
        auto reference=std::make_unique<MemoryBus>(native); bool cycle=false,unclassified=false;
        unsigned unsafe=0; std::uint8_t expected_x=0;
        run_rom(*reference,nav ? 0x9603 : 0x96EA,nullptr,&expected_x,incoming,nullptr,0,nullptr,
            false,false,false,1000000,false,&cycle,nullptr,nullptr,false,nullptr,nullptr,nullptr,&unsafe,0,&unclassified);
        MazeRoomManager maze; maze.import_legacy_state(native);
        const auto state_before=maze.state(); const auto before=native.memory;
        std::optional<std::uint8_t> result;
        bool accepted=false;
        if (nav) {
            accepted=maze.advance_standard_navigation(native,native.memory[0x10D]);
            ++navigation;
        } else { result=maze.try_advance_room_event(native,incoming); accepted=result.has_value(); }
        expect(accepted==(!cycle && !unclassified && unsafe==0));
        if (accepted) {
            compare(native,*reference,nav ? "maze navigation/event prefix" : "maze live room event");
            if (!nav) expect(*result==expected_x);
            ++compared;
        } else {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            ++rejected; if (cycle) ++cycles; if (unclassified) ++unknown;
        }
        if (snapshot) {
            auto actual=std::make_unique<MemoryBus>(native); maze.export_legacy_state(*actual);
            if (accepted) expect(actual->memory==native.memory);
            else {
                auto prior=std::make_unique<MemoryBus>(native); MazeRoomManager restored;
                restored.restore(state_before); restored.export_legacy_state(*prior);
                expect(actual->memory==prior->memory);
            }
            ++snapshots;
        }
    };
    for (const unsigned table : {0x976E,0x9792,0x97B6})
    for (unsigned pointer=0;pointer<65536;++pointer) {
        auto native=fixture(); bind(*native,0,table,pointer); check(*native,0x37,(pointer&1023)==0);
    }
    for (unsigned required=0;required<256;++required)
    for (unsigned facing=0;facing<256;++facing) {
        auto native=fixture(); native->memory[0x6100]=static_cast<std::uint8_t>(required);
        native->memory[0x51A]=static_cast<std::uint8_t>(facing); check(*native);
    }
    for (unsigned selector=0;selector<256;++selector) {
        auto native=fixture(selector); check(*native,0xA7,true);
    }
    for (unsigned action=0;action<256;++action)
    for (const std::uint8_t incoming : {0,0x37,0x80,0xFF}) {
        auto native=fixture(); native->memory[0x6200]=static_cast<std::uint8_t>(action);
        check(*native,incoming,true);
    }
    // Reassign only the fourteen actual data words. Patching later computed
    // entries would overwrite executed handler instructions at $85D3+.
    for (unsigned action=0;action<14;++action)
    for (const auto target : targets)
    for (unsigned gates=0;gates<8;++gates)
    for (const std::uint8_t count : {0,14,15,0xFF})
    for (const std::uint8_t x : {0,3,0xFD,0xFF}) {
        auto native=fixture(); native->memory[0x6200]=static_cast<std::uint8_t>(action);
        native->memory[0x518]=x; native->memory[0x6000]=static_cast<std::uint8_t>((x<<4)|4);
        native->memory[0x508]=gates&1; native->memory[0x50B]=gates&2; native->memory[0x50C]=gates&4;
        native->memory[0x301]=count;
        native->bank_four[0x5B7+2*action]=static_cast<std::uint8_t>(target);
        native->bank_four[0x5B8+2*action]=static_cast<std::uint8_t>(target>>8);
        check(*native,0xA7,count==255 && x==255);
    }
    for (unsigned target=0;target<65536;++target) {
        auto native=fixture(); native->memory[0x6200]=0;
        native->bank_four[0x5B7]=static_cast<std::uint8_t>(target);
        native->bank_four[0x5B8]=static_cast<std::uint8_t>(target>>8);
        check(*native);
    }
    for (unsigned press=0;press<256;++press)
    for (const std::uint8_t count : {0,1,15})
    for (const std::uint8_t field : {0,1,2,3,0xFF})
    for (const std::uint8_t facing : {0,1,2,3,4,0xFF})
    for (const std::uint8_t flags : {0,0x20,0x40,0x80,0xFF}) {
        auto native=fixture(); native->memory[0x10D]=static_cast<std::uint8_t>(press);
        native->memory[0x301]=count; native->memory[0x31A]=flags; native->memory[0x9B]=field;
        native->memory[0x51A]=facing; native->memory[0x6100]=facing;
        check(*native,0x37,false,true);
    }
    for (const std::uint8_t flags : {0,1,0x20,0x40,0x80,0xFF}) {
        auto native=fixture(); native->memory[0x10D]=0x10; native->memory[0x9B]=3;
        native->memory[0x301]=1; native->memory[0x31A]=flags;
        native->memory[0x518]=flags>>4; native->memory[0x519]=flags&15;
        native->memory[0x71]=0xFF; bind(*native,0,0x976E,0x71);
        check(*native,0x37,true,true);
    }
    for (const unsigned action : {0,5,13})
    for (const auto target : targets)
    for (const unsigned gate : {0,1}) {
        auto native=fixture(); native->memory[0x10D]=0x10; native->memory[0x9B]=3;
        native->memory[0x508]=gate; native->memory[0x50B]=gate; native->memory[0x50C]=gate;
        native->memory[0x6200]=static_cast<std::uint8_t>(action);
        native->bank_four[0x5B7+2*action]=static_cast<std::uint8_t>(target);
        native->bank_four[0x5B8+2*action]=static_cast<std::uint8_t>(target>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; scene.import_legacy_state(*native);
        expect(scene.advance_bank_four_maze_navigation(*native,0x10));
        run_rom(*reference,0x9603);
        compare(*native,*reference,"maze scene event ownership");
        const auto state=scene.snapshot();
        expect(state.room.pending_room==native->memory[0x29] &&
            state.room.transition_active==native->memory[0x28] &&
            state.encounter.active_object_count==native->memory[0x301]);
        SceneController restored; restored.restore(state);
        expect(restored.snapshot().room.pending_room==native->memory[0x29] &&
            restored.snapshot().encounter.active_object_count==native->memory[0x301]); ++scene_entries;
        // Reload the pre-navigation fixture and generate a fresh Up edge.
        auto full=fixture();
        full->memory[0x6200]=static_cast<std::uint8_t>(action);
        full->bank_four[0x5B7+2*action]=static_cast<std::uint8_t>(target);
        full->bank_four[0x5B8+2*action]=static_cast<std::uint8_t>(target>>8);
        full->memory[0x301]=0; full->memory[0x500]=8; full->memory[0x9B]=3;
        full->memory[0x518]=3; full->memory[0x519]=4; full->memory[0x51A]=2;
        full->memory[0x300]=3; full->memory[0x10B]=0; full->memory[0x10C]=0;
        full->memory[0x508]=gate; full->memory[0x50B]=gate; full->memory[0x50C]=gate;
        full->use_controller_samples=true; full->controller_samples[0][4]=1;
        full->controller_cursors={}; full->writes.clear();
        SceneController frame_scene; frame_scene.import_legacy_state(*full);
        compare_interrupt_dispatch(*full,frame_scene,0x37,"maze reassigned event complete NMI"); ++nmis;
    }
    for (unsigned reason=0;reason<2;++reason) {
        auto native=fixture(); native->memory[0x500]=8; native->memory[0x9B]=3;
        native->memory[0x300]=3; native->use_controller_samples=true;
        native->controller_samples[0][4]=1;
        if (reason==0) bind(*native,0,0x976E,0x2000);
        else {
            native->memory[0x6200]=0; native->bank_four[0x5B7]=0x34; native->bank_four[0x5B8]=0x12;
        }
        const auto before=native->memory; SceneController scene; scene.import_legacy_state(*native);
        NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*native,calls,0x37));
        expect(calls.count==0 && native->memory==before && native->writes.empty() && native->hardware_reads==0);
    }
    std::printf("Maze room events: %u ROM passes, %u atomic rejects (%u cycles, %u unknown targets), %u snapshots, %u navigation passes, %u scene snapshots, %u complete NMIs, two atomic NMI rejects\n",
        compared,rejected,cycles,unknown,snapshots,navigation,scene_entries,nmis);
}

void check_maze_map_sampling(const MemoryBus& seed) {
    unsigned compared=0,rejected=0,snapshots=0,frames=0;
    const auto fixture=[&]() {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4; bus->mirror_cpu_ram=true;
        bus->memory[0x514]=0; bus->memory[0x515]=0x60; bus->memory[0x516]=8;
        bus->memory[0x518]=3; bus->memory[0x519]=4;
        for (unsigned i=0;i<256;++i) bus->memory[0x6000+i]=static_cast<std::uint8_t>(i*37+11);
        return bus;
    };
    const auto check=[&](MemoryBus& native,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native);
        unsigned unsafe=0; std::uint8_t expected_x=0;
        run_rom(*reference,0x9868,nullptr,&expected_x,0x37,nullptr,0,nullptr,
            false,false,false,1000000,false,nullptr,nullptr,nullptr,false,nullptr,nullptr,nullptr,&unsafe);
        MazeRoomManager maze; maze.import_legacy_state(native);
        const auto prior_state=maze.state(); const auto before=native.memory;
        const auto result=maze.try_sample_map_view(native);
        expect(bool(result)==(unsafe==0));
        if (result) {
            compare(native,*reference,"maze map sampling");
            expect(*result==expected_x && *result==0xFF); ++compared;
        } else {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0); ++rejected;
        }
        if (snapshot) {
            auto actual=std::make_unique<MemoryBus>(native); maze.export_legacy_state(*actual);
            if (result) expect(actual->memory==native.memory);
            else {
                auto prior=std::make_unique<MemoryBus>(native); MazeRoomManager restored;
                restored.restore(prior_state); restored.export_legacy_state(*prior);
                expect(actual->memory==prior->memory);
            }
            ++snapshots;
        }
    };
    for (unsigned pointer=0;pointer<65536;++pointer)
    for (const std::uint8_t facing : {0,1,2,0xFF}) {
        auto native=fixture(); native->memory[0x514]=static_cast<std::uint8_t>(pointer);
        native->memory[0x515]=static_cast<std::uint8_t>(pointer>>8); native->memory[0x51A]=facing;
        check(*native,(pointer&255)==0);
    }
    for (unsigned width=0;width<256;++width)
    for (unsigned facing=0;facing<256;++facing) {
        auto native=fixture(); native->memory[0x516]=static_cast<std::uint8_t>(width);
        native->memory[0x51A]=static_cast<std::uint8_t>(facing);
        check(*native,(width&31)==0 && facing==0);
    }
    for (unsigned coordinates=0;coordinates<65536;++coordinates) {
        auto native=fixture(); native->memory[0x516]=7;
        native->memory[0x518]=static_cast<std::uint8_t>(coordinates>>8);
        native->memory[0x519]=static_cast<std::uint8_t>(coordinates);
        native->memory[0x51A]=static_cast<std::uint8_t>(coordinates&3);
        check(*native,(coordinates&1023)==0);
    }
    for (unsigned selector=0;selector<256;++selector)
    for (unsigned cell=0;cell<256;++cell)
    for (const std::uint8_t facing : {0,1,2,0xFF}) {
        auto native=fixture(); native->memory[0x51A]=facing;
        std::fill(native->bank_four.begin()+0x18F0,native->bank_four.begin()+0x18F6,
            static_cast<std::uint8_t>(selector));
        std::fill(native->memory.begin()+0x6000,native->memory.begin()+0x6100,
            static_cast<std::uint8_t>(cell));
        check(*native,selector==255);
    }
    const auto frame_fixture=[&](unsigned pointer,unsigned grid_y) {
        auto native=fixture(); native->memory[0x514]=static_cast<std::uint8_t>(pointer);
        native->memory[0x515]=static_cast<std::uint8_t>(pointer>>8);
        native->memory[0x500]=0x12; native->memory[0x7C]=2; native->memory[0xFF]=0xB2;
        native->memory[0x501]=0x0E; native->memory[0x516]=8; native->memory[0x517]=8;
        native->memory[0x518]=7; native->memory[0x519]=static_cast<std::uint8_t>(grid_y);
        native->memory[0x51A]=0; native->memory[0x51F]=3;
        native->memory[0x520]=0x20; native->memory[0x521]=0; native->memory[0x522]=0xC1;
        native->memory[0x523]=0x4A; native->memory[0x524]=5; native->memory[0x525]=0x60;
        return native;
    };
    for (const unsigned pointer : {0x6000,0xE00,0xFF80})
    for (const unsigned grid_y : {0,7}) {
        auto native=frame_fixture(pointer,grid_y); SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"maze CPU map complete NMI"); ++frames;
    }
    for (const unsigned pointer : {0x100,0x2000}) {
        auto native=frame_fixture(pointer,0); const auto before=native->memory;
        SceneController scene; scene.import_legacy_state(*native); NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*native,calls,0x37));
        expect(calls.count==0 && native->memory==before && native->writes.empty() && native->hardware_reads==0);
    }
    std::printf("Maze map sampling: %u ROM passes, %u atomic source rejects, %u snapshots, %u complete NMIs, two atomic NMI rejects\n",
        compared,rejected,snapshots,frames);
}

void check_maze_spawn_sources(const MemoryBus& seed) {
    unsigned compared=0, rejected=0, cycles=0, snapshots=0;
    const auto bind=[](MemoryBus& bus,unsigned selector,unsigned table,unsigned pointer) {
        const auto index=static_cast<std::uint8_t>(selector<<1);
        bus.bank_four[table-0x8000+index]=static_cast<std::uint8_t>(pointer);
        bus.bank_four[table-0x8000+index+1]=static_cast<std::uint8_t>(pointer>>8);
    };
    const auto fixture=[&](unsigned selector=0) {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4; bus->mirror_cpu_ram=true;
        bus->memory[0x501]=static_cast<std::uint8_t>(selector);
        bus->memory[0x518]=3; bus->memory[0x519]=4; bus->memory[0x51A]=2;
        bind(*bus,selector,0x86DF,0x6000); bind(*bus,selector,0x8703,0x6100);
        bind(*bus,selector,0x8727,0x6200);
        bus->memory[0x6000]=0x34; bus->memory[0x6001]=0xFF;
        bus->memory[0x6100]=0xFF; bus->memory[0x6200]=0xC3;
        return bus;
    };
    const auto check=[&](MemoryBus& native,std::uint8_t incoming_x=0xA7,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native);
        bool cycle=false; unsigned unsafe=0; std::uint8_t expected_x=0;
        run_rom(*reference,0x8AD3,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,
            false,false,false,1000000,false,&cycle,nullptr,nullptr,false,nullptr,nullptr,nullptr,&unsafe);
        MazeRoomManager maze; maze.import_legacy_state(native);
        const auto state_before=maze.state(); const auto before=native.memory;
        const auto result=maze.try_spawn_object_for_view(native,incoming_x);
        expect(bool(result)==(!cycle && unsafe==0));
        if (result) {
            compare(native,*reference,"maze live spawn lookup");
            expect(*result==expected_x && maze.state().view_audio_cpu_x==expected_x); ++compared;
        } else {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            ++rejected; if (cycle) ++cycles;
        }
        if (snapshot) {
            auto actual=std::make_unique<MemoryBus>(native); maze.export_legacy_state(*actual);
            if (result) expect(actual->memory==native.memory);
            else {
                auto prior=std::make_unique<MemoryBus>(native); MazeRoomManager restored;
                restored.restore(state_before); restored.export_legacy_state(*prior);
                expect(actual->memory==prior->memory);
            }
            ++snapshots;
        }
    };
    for (const unsigned table : {0x86DF,0x8703,0x8727})
    for (unsigned pointer=0;pointer<65536;++pointer) {
        auto native=fixture(); bind(*native,0,table,pointer);
        check(*native,0xA7,(pointer&1023)==0);
    }
    for (unsigned coordinates=0;coordinates<65536;++coordinates) {
        auto native=fixture(); native->memory[0x518]=static_cast<std::uint8_t>(coordinates>>8);
        native->memory[0x519]=static_cast<std::uint8_t>(coordinates);
        native->memory[0x6000]=static_cast<std::uint8_t>(((coordinates>>8)<<4)|coordinates);
        check(*native,0xA7,(coordinates&1023)==0);
    }
    for (unsigned required=0;required<256;++required)
    for (unsigned facing=0;facing<256;++facing) {
        auto native=fixture(); native->memory[0x6100]=static_cast<std::uint8_t>(required);
        native->memory[0x51A]=static_cast<std::uint8_t>(facing);
        check(*native,0x37,required==255);
    }
    for (unsigned selector=0;selector<256;++selector) {
        auto native=fixture(selector); check(*native,0x37,true);
    }
    for (unsigned index=0;index<256;++index) {
        auto native=fixture();
        std::fill(native->memory.begin()+0x6000,native->memory.begin()+0x6100,0);
        native->memory[0x6000+index]=0x34; native->memory[0x6100+index]=0xFF;
        native->memory[0x6200+index]=static_cast<std::uint8_t>(index);
        check(*native,0x37,true);
    }
    for (unsigned count=1;count<256;++count)
    for (const std::uint8_t incoming : {0,0x37,0x80,0xFF}) {
        auto native=fixture(count); native->memory[0x301]=static_cast<std::uint8_t>(count);
        bind(*native,count,0x86DF,0x2000); bind(*native,count,0x8703,0x100);
        bind(*native,count,0x8727,0x2000);
        check(*native,incoming);
    }
    unsigned frames=0;
    for (unsigned profile=0;profile<4;++profile)
    for (const unsigned payload : {0x6200,0,0x301}) {
        auto native=fixture(0x0E);
        native->memory[0x500]=0x12; native->memory[0x7C]=2; native->memory[0xFF]=0xB2;
        native->memory[0x514]=3; native->memory[0x515]=0x95;
        native->memory[0x516]=8; native->memory[0x517]=8;
        native->memory[0x518]=7; native->memory[0x519]=7; native->memory[0x51A]=0;
        native->memory[0x51F]=3;
        native->memory[0x520]=0x20; native->memory[0x521]=0; native->memory[0x522]=0xC1;
        native->memory[0x523]=0x4A; native->memory[0x524]=5; native->memory[0x525]=0x60;
        native->memory[0x6000]=profile==0 ? 0xFF : 0x77;
        native->memory[0x6100]=profile==1 ? 1 : profile==2 ? 0 : 0xFF;
        bind(*native,0x0E,0x8727,payload);
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"maze RAM spawn complete NMI"); ++frames;
    }
    std::printf("Maze spawn: %u finite ROM matches, %u atomic rejects (%u witnessed cycles), %u snapshots, %u complete NMIs\n",
        compared,rejected,cycles,snapshots,frames);
}

void check_maze_map_graphics(const MemoryBus& seed) {
    unsigned compared=0, snapshots=0, rejected=0, builders=0;
    const auto fixture=[&]() {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4; bus->mirror_cpu_ram=true;
        bus->memory[0x520]=0x20; bus->memory[0x521]=0; bus->memory[0x522]=0xC1;
        bus->memory[0x525]=0x60; bus->memory[0x2002]=0xA7;
        return bus;
    };
    const auto check=[&](MemoryBus& native,bool snapshot=false) {
        auto reference=std::make_unique<MemoryBus>(native); std::uint8_t expected_x=0;
        run_rom(*reference,0x9A73,nullptr,&expected_x,0x37);
        MazeRoomManager maze; maze.import_legacy_state(native);
        const auto result=maze.try_upload_map_field_graphics(native);
        if (!result) throw std::runtime_error("map graphics rejected case "+std::to_string(compared)+
            " pointer "+std::to_string(unsigned(native.bank_four[0x1B2F])|(unsigned(native.bank_four[0x1B30])<<8))+
            " field "+std::to_string(native.memory[0x9B]));
        compare(native,*reference,"maze live map field graphics");
        expect(*result==expected_x && native.hardware_reads==reference->hardware_reads);
        if (snapshot) {
            auto exported=std::make_unique<MemoryBus>(native); MazeRoomManager restored;
            restored.restore(maze.state()); restored.export_legacy_state(*exported);
            expect(exported->memory==native.memory); ++snapshots;
        }
        ++compared;
    };
    // Every zero-page,X index at every draw slot. Field sources can alias
    // changing parser pointers, the live draw cursor, or PPUCTRL shadow.
    for (unsigned slot=0;slot<20;++slot)
    for (unsigned index=0;index<256;++index)
    for (const std::uint8_t field : {0,1,3,0x80,0xFF})
    for (const std::uint8_t facing : {0,2,0xFF}) {
        auto native=fixture(); native->memory[0x51A]=facing;
        native->bank_four[0x1AF9+slot]=static_cast<std::uint8_t>(index);
        native->memory[static_cast<std::uint8_t>(0x9B+index)]=field;
        check(*native,field==3 && facing==0 && (index&31)==0);
    }
    // Safe RAM, mirror, WRAM and fixed-ROM sources, including the executable
    // stub's own inline word after its ordered low/high publication.
    for (const unsigned source : {0,0x20,0x80,0x200,0x400,0x520,0x522,0x523,
            0x524,0x5FF,0x7FF,0xD23,0x1FFF,0x6000,0x6800,0xBFFF,0xC800,0xFFFF}) {
        auto native=fixture(); native->memory[0x9B]=1;
        if (source==0) native->memory[0x43]=0xFF;
        else if (source==0x520) {
            native->memory[0x526]=0x40; native->memory[0x527]=0x7F; native->memory[0x528]=0xFF;
        }
        else if (source==0x523 || source==0xD23) {
            native->memory[0x526]=1; native->memory[0x527]=0xFF;
        } else if (source==0x524) {
            native->memory[0x526]=0x41; native->memory[0x527]=0x7F; native->memory[0x528]=0xFF;
        } else if (source!=0x522) {
            if (source==0xBFFF) native->bank_four[0x3FFF]=0xFF;
            else native->memory[source<0x2000 ? source&0x7FF : source]=0xFF;
        }
        native->bank_four[0x1B2F]=static_cast<std::uint8_t>(source);
        native->bank_four[0x1B30]=static_cast<std::uint8_t>(source>>8);
        check(*native,true);
    }
    // Only the final inline stream is selected: $0520 is not called.
    for (const std::uint8_t facing : {0,2,0xFF}) {
        auto native=fixture(); native->memory[0x9B]=3; native->memory[0x51A]=facing;
        native->memory[0x520]=0;
        std::fill(native->bank_four.begin()+0x1AF9,native->bank_four.begin()+0x1B0D,20);
        check(*native,true);
    }
    // Genuine stub/source failures reject before the cursor store or PPU.
    for (unsigned reason=0;reason<6;++reason) {
        auto native=fixture(); native->memory[0x9B]=1;
        if (reason==0) native->memory[0x520]=0;
        if (reason==1) native->memory[0x522]=0;
        if (reason==2) native->memory[0x525]=0;
        if (reason==3) { native->bank_four[0x1B2F]=0; native->bank_four[0x1B30]=0x20; }
        if (reason>=4) {
            native->bank_four[0x1B2F]=0;
            native->bank_four[0x1B30]=reason==4 ? 1 : 9;
            native->memory[0x100]=0xFF;
        }
        const auto before=native->memory;
        MazeRoomManager maze; maze.import_legacy_state(*native);
        expect(!maze.try_upload_map_field_graphics(*native));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0); ++rejected;
    }
    for (const std::uint8_t index : {0,19,20,0x64,0x65,0x66,0x6A,0xFF}) {
        auto native=fixture();
        std::fill(native->bank_four.begin()+0x1AF9,native->bank_four.begin()+0x1B0D,index);
        auto reference=std::make_unique<MemoryBus>(*native); NoGameplayCalls calls;
        SceneController scene; scene.import_legacy_state(*native);
        expect(scene.build_bank_four_maze_view(*native,calls) && calls.count==0);
        run_rom(*reference,0x9963,nullptr,nullptr,0x37,nullptr,0,nullptr,
            false,false,false,1000000,true);
        compare(*native,*reference,"maze live fields complete builder");
        expect(native->hardware_reads==reference->hardware_reads); ++builders;
    }
    for (const std::uint8_t high : {1,9,0x20}) {
        auto native=fixture(); native->bank_four[0x1A2F]=0; native->bank_four[0x1A30]=high;
        native->memory[0x100]=0xFF;
        const auto before=native->memory; NoGameplayCalls calls;
        SceneController scene; scene.import_legacy_state(*native);
        expect(!scene.build_bank_four_maze_view(*native,calls));
        expect(calls.count==0 && native->memory==before && native->writes.empty() && native->hardware_reads==0);
        ++rejected;
    }
    std::printf("Maze map graphics: %u ROM passes, %u snapshots, %u atomic rejects, %u complete builders\n",
        compared,snapshots,rejected,builders);
}

void check_maze_background_stream(const MemoryBus& seed) {
    unsigned finite=0, cycles=0, builders=0;
    const auto fixture=[&]() {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4;
        std::fill(bus->bank_four.begin()+0x19AE,bus->bank_four.begin()+0x1AAE,0);
        return bus;
    };
    const auto check=[&](MemoryBus& native,std::uint8_t incoming_x) {
        auto reference=std::make_unique<MemoryBus>(native);
        bool cycle=false; std::uint8_t expected_x=0;
        run_rom(*reference,0x9975,nullptr,&expected_x,incoming_x,nullptr,0,nullptr,
            false,false,false,1000000,false,&cycle);
        MazeRoomManager maze; maze.import_legacy_state(native);
        const auto before=native.memory;
        expect(maze.supports_view_background_template(native)==!cycle);
        const auto result=maze.try_upload_view_background_template(native,incoming_x);
        expect(bool(result)==!cycle);
        if (cycle) {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            // The real parser had already touched PPU before cycling. Native
            // rejection is a preflight contract, not an invented ROM return.
            expect(reference->writes.size()>2 && reference->hardware_reads==1);
            ++cycles;
        } else {
            compare(native,*reference,"maze background stream");
            expect(*result==expected_x && native.hardware_reads==reference->hardware_reads);
            ++finite;
        }
    };
    // Every command/count and tile byte. Literal zero data does not terminate
    // the stream unless Y reaches it at an actual command boundary.
    for (unsigned command=0;command<256;++command)
    for (unsigned tile=0;tile<256;++tile) {
        auto native=fixture(); native->bank_four[0x19AE]=static_cast<std::uint8_t>(command);
        if (command<0x80) {
            for (unsigned i=1;i<=command;++i) native->bank_four[0x19AE + i]=static_cast<std::uint8_t>(tile);
        } else native->bank_four[0x19AF]=static_cast<std::uint8_t>(tile);
        check(*native,static_cast<std::uint8_t>(tile));
    }
    // Uniform nonzero data has no command terminator. The interpreter must
    // witness a repeated CPU context, never a guessed instruction budget.
    for (unsigned byte=0;byte<256;++byte) {
        auto native=fixture();
        std::fill(native->bank_four.begin()+0x19AE,native->bank_four.begin()+0x1AAE,
            static_cast<std::uint8_t>(byte));
        check(*native,0xA7);
    }
    // Terminate only after a literal command crosses Y=$FF -> $00. The
    // repeated blocks emit 16,131 tiles, far beyond one nametable.
    for (const std::uint8_t tile : {0,1,0x7F,0x80,0xFF}) {
        auto native=fixture(); native->bank_four[0x19AE]=1;
        for (unsigned cursor=2;cursor<254;cursor+=2) {
            native->bank_four[0x19AE + cursor]=0x80;
            native->bank_four[0x19AF+cursor]=tile;
        }
        native->bank_four[0x19AE + 254]=2; native->bank_four[0x19AE + 255]=tile;
        check(*native,0xFE);
        expect(native->writes.size()==16133);
    }
    // Complete $9963 builder: alter only template data preceding $9A2C's
    // code, then execute all four graphics helpers and both audio ticks.
    for (const unsigned repeats : {0,1,7,8,9,16})
    for (const std::uint8_t tile : {0,1,0x7F,0xFF}) {
        auto native=interrupt_fixture(seed,4); native->mapped=4;
        for (unsigned cursor=0;cursor<repeats*2;cursor+=2) {
            native->bank_four[0x19AE + cursor]=0x80;
            native->bank_four[0x19AF+cursor]=tile;
        }
        native->bank_four[0x19AE + repeats*2]=0;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; scene.import_legacy_state(*native); NoGameplayCalls calls;
        expect(scene.build_bank_four_maze_view(*native,calls) && calls.count==0);
        run_rom(*reference,0x9963,nullptr,nullptr,0x37,nullptr,0,nullptr,
            false,false,false,1000000,true);
        compare(*native,*reference,"maze background complete view builder");
        expect(native->hardware_reads==reference->hardware_reads); ++builders;
    }
    std::printf("Maze background: %u finite ROM streams, %u witnessed cycles rejected atomically, %u complete builders\n",
        finite,cycles,builders);
}

void check_maze_graphic_sources(const MemoryBus& seed) {
    unsigned accepted=0, rejected=0, snapshots=0;
    const auto fixture=[&]() {
        auto bus=std::make_unique<MemoryBus>(seed);
        bus->mapped=4; bus->mirror_cpu_ram=true;
        bus->memory[0]=0x10; bus->memory[1]=3;
        bus->memory[0x310]=0; bus->memory[0x313]=0x20;
        // RAM wrapper supplies A without changing the instruction oracle.
        const std::uint8_t program[]={0xA9,0,0x20,0x71,0x8F,0x60};
        std::copy(std::begin(program),std::end(program),bus->memory.begin()+0x7000);
        bus->bank_four[0x3580]=0; bus->bank_four[0x3581]=0x60;
        bus->memory[0x6000]=0; bus->memory[0x6001]=0x68; bus->memory[0x6800]=9;
        return bus;
    };
    const auto check=[&](MemoryBus& native,std::uint8_t graphic,bool snapshot=false) {
        native.memory[0x7001]=graphic;
        auto reference=std::make_unique<MemoryBus>(native);
        reference->trace_unsafe_sources=true;
        std::uint8_t expected_x=0;
        run_rom(*reference,0x7000,nullptr,&expected_x);
        MazeRoomManager maze; maze.import_legacy_state(native);
        const auto before=maze.state(); const auto memory=native.memory;
        const auto result=maze.try_select_current_graphic(native,graphic);
        expect(bool(result)==(reference->unsafe_source_reads==0));
        if (result) {
            compare(native,*reference,"maze live graphic sources");
            expect(*result==expected_x); ++accepted;
        } else {
            expect(native.memory==memory && native.writes.empty()); ++rejected;
        }
        if (snapshot) {
            auto exported=std::make_unique<MemoryBus>(native);
            MazeRoomManager restored; restored.restore(result ? maze.state() : before);
            restored.export_legacy_state(*exported);
            auto actual=std::make_unique<MemoryBus>(native); maze.export_legacy_state(*actual);
            expect(actual->memory==exported->memory);
            if (result) expect(actual->memory==native.memory);
            ++snapshots;
        }
    };
    // Full CPU list domain: scratch aliases, mirrors, unsafe source ranges,
    // fixed ROM and effective-address wrap, including doubled-index wrap.
    for (unsigned address=0;address<65536;++address)
    for (const std::uint8_t graphic : {0,0x7F,0x80,0xFF}) {
        auto native=fixture();
        native->bank_four[0x3580]=static_cast<std::uint8_t>(address);
        native->bank_four[0x3581]=static_cast<std::uint8_t>(address>>8);
        check(*native,graphic,(address&1023)==0);
    }
    for (unsigned address=0;address<65536;++address) {
        auto native=fixture();
        native->memory[0x6000]=static_cast<std::uint8_t>(address);
        native->memory[0x6001]=static_cast<std::uint8_t>(address>>8);
        check(*native,0,(address&255)==0);
    }
    // Both ASLs wrap before the retained-allocation carry test.
    for (unsigned count=0;count<256;++count)
    for (unsigned allocation=0;allocation<256;++allocation) {
        auto native=fixture(); native->memory[0x6800]=static_cast<std::uint8_t>(count);
        native->memory[0x313]=static_cast<std::uint8_t>(allocation);
        check(*native,0,count==64 || allocation==255);
    }
    // Header/all fifteen records, all raw graphic bytes and type high bits.
    for (unsigned target=0x300;target<=0x3F0;target+=16)
    for (unsigned graphic=0;graphic<256;++graphic)
    for (const unsigned type : {0,0x43,0x80,0xFF}) {
        auto native=fixture(); native->memory[0]=static_cast<std::uint8_t>(target);
        native->memory[target]=static_cast<std::uint8_t>(type); native->memory[target+3]=0xE7;
        const unsigned table=0x3580+2*(type&0x3F);
        native->bank_four[table]=0; native->bank_four[table+1]=0x60;
        const auto index=static_cast<std::uint8_t>(graphic<<1);
        native->memory[0x6000+index]=static_cast<std::uint8_t>(graphic);
        native->memory[0x6001+index]=0x68;
        native->memory[0x6800+graphic]=static_cast<std::uint8_t>(graphic+17);
        check(*native,static_cast<std::uint8_t>(graphic),graphic==255);
    }
    for (const unsigned pointer : {0,0x2FF,0x301,0x30F,0x311,0x3FF,0x400,0xB10}) {
        auto native=fixture(); native->memory[0]=static_cast<std::uint8_t>(pointer);
        native->memory[1]=static_cast<std::uint8_t>(pointer>>8);
        MazeRoomManager maze; maze.import_legacy_state(*native); const auto before=native->memory;
        expect(!maze.try_select_current_graphic(*native,0));
        expect(native->memory==before && native->writes.empty());
    }
    // Enclosing interrupts consume RAM-backed descriptors without $8010 fallback.
    unsigned frames=0;
    for (const unsigned list : {0x6000,0x6200,0x6400})
    for (const unsigned image : {0x6800,0x6900})
    for (const unsigned count : {0,1,9,0x14}) {
        auto native=interrupt_fixture(seed,4); native->mapped=4;
        native->memory[0x301]=1; native->memory[0x310]=0x80;
        native->bank_four[0x3580]=static_cast<std::uint8_t>(list);
        native->bank_four[0x3581]=static_cast<std::uint8_t>(list>>8);
        native->memory[list]=static_cast<std::uint8_t>(image);
        native->memory[list+1]=static_cast<std::uint8_t>(image>>8);
        native->memory[image]=static_cast<std::uint8_t>(count);
        SceneController scene; scene.import_legacy_state(*native);
        compare_interrupt_dispatch(*native,scene,0x37,"maze RAM graphic complete NMI"); ++frames;
    }
    std::printf("Maze graphic selector: %u ROM matches, %u atomic source rejects, %u snapshots, %u complete NMIs, eight unsupported targets\n",
        accepted,rejected,snapshots,frames);
}

void check_encounter_entry_rom(const MemoryBus& seed) {
    unsigned comparisons=0, snapshots=0;
    const auto fixture=[&]() {
        auto bus=std::make_unique<MemoryBus>(seed);
        std::fill(bus->memory.begin(),bus->memory.begin()+0x800,0);
        for (unsigned i=0;i<256;++i) bus->memory[0x200+i]=static_cast<std::uint8_t>(i*7+3);
        bus->memory[0x14]=3; bus->memory[0x301]=1;
        bus->memory[0x317]=0x83;
        bus->memory[0x311]=bus->memory[0x238]=0xFC;
        bus->memory[0x312]=bus->memory[0x23B]=0xF9;
        bus->memory[0x313]=0x68; bus->memory[0x314]=2;
        return bus;
    };
    const auto check=[&](MemoryBus& native, std::uint8_t incoming, bool snapshot) {
        auto reference=std::make_unique<MemoryBus>(native);
        EncounterManager manager; manager.import_legacy_state(native);
        const auto result=manager.advance_phase_three_entry(native,native.memory[0x14],incoming);
        std::uint8_t expected_x=0;
        run_rom(*reference,0xD255,nullptr,&expected_x,incoming);
        compare(native,*reference,"encounter entry $D255");
        const auto started=std::find(reference->writes.begin(),reference->writes.end(),
            std::make_pair(std::uint16_t{0x113},std::uint8_t{1}))!=reference->writes.end();
        expect(result.cpu_x==expected_x && result.started==started);
        ++comparisons;
        if (snapshot) {
            EncounterManager restored; restored.restore(manager.state());
            auto exported=std::make_unique<MemoryBus>(seed);
            restored.export_legacy_state(*exported);
            for (const unsigned address : {0x301,0x400,0x402,0x403,0x410,0x5C,0x5D,0x15,0x113,0xFB})
                expect(exported->memory[address]==native.memory[address]);
            for (unsigned address=0x2C0;address<0x2E0;++address)
                expect(exported->memory[address]==native.memory[address]);
            ++snapshots;
        }
    };
    // Every raw OAM base/count pair: byte-shift overflow, both scratch
    // extent stores, and the unconditional/wrapped byte-clearing loops.
    for (unsigned base=0;base<256;++base)
    for (unsigned count=0;count<256;++count) {
        auto bus=fixture(); bus->memory[0x313]=base; bus->memory[0x314]=count;
        check(*bus,0xA7,count==0 || count==0xFF);
    }
    for (unsigned dy=0;dy<256;++dy)
    for (unsigned dx=0;dx<256;++dx) {
        auto bus=fixture();
        bus->memory[0x238]=static_cast<std::uint8_t>(0xFC+dy);
        bus->memory[0x23B]=static_cast<std::uint8_t>(0xF9+dx);
        check(*bus,0xFF,false);
    }
    // Raw count traversal wraps X; slot fifteen's absolute fields reach
    // page four and alias stores performed before the OAM lookup.
    for (unsigned count=0;count<256;++count)
    for (const unsigned selected : {0u,1u,2u,7u,14u,15u,16u})
    for (unsigned gate=0;gate<4;++gate)
    for (const std::uint8_t incoming : {0,0xA7,0xFF}) {
        auto bus=fixture(); bus->memory[0x301]=count;
        bus->memory[0x317]=0;
        if (selected<16) {
            const auto address=0x310+16*selected;
            bus->memory[address+7]=0x85;
            bus->memory[address+1]=0xFC; bus->memory[address+2]=0xF9;
            bus->memory[address+3]=0x68; bus->memory[address+4]=2;
        }
        if (gate==1) bus->memory[0x15]=1;
        if (gate==2) bus->memory[0x113]=1;
        if (gate==3) bus->memory[0x14]=4;
        check(*bus,incoming,false);
    }
    {
        auto bus=fixture(); bus->memory[0x301]=2; bus->memory[0x311]=0x70;
        bus->memory[0x327]=0x84; bus->memory[0x321]=0xFC; bus->memory[0x322]=0xF9;
        check(*bus,0xA7,true);
        expect(bus->memory[0x113]==0); // First marked actor rejects before the second.
    }
    std::cout<<comparisons<<" encounter entry ROM comparisons; "<<snapshots<<" snapshots\n";
}

void check_opening_tableau_rom(const MemoryBus& seed) {
    struct Calls final : OpeningCall {
        unsigned count=0;
        void call(BootBus&,std::uint16_t) override { ++count; }
    };
    unsigned prefixes=0, interrupts=0;
    for (const std::uint8_t frame : {0x4E,0xCE,0x5F,0xDF})
    for (unsigned status=0;status<256;++status)
    for (const std::uint8_t queue : {0,0xFF})
    for (const std::uint8_t variant : {0,0xFF}) {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x600]=0; native->memory[0x500]=frame;
        native->memory[0x2002]=status; native->memory[0x6E0]=queue;
        native->memory[0x50F]=variant;
        auto reference=std::make_unique<MemoryBus>(*native);
        OpeningEngineManager opening; opening.import_legacy_state(*native);
        AudioSequenceManager audio; Calls calls;
        opening.advance_state(*native,calls,audio);
        std::uint8_t expected_x=0;
        run_rom(*reference,0x804F,nullptr,&expected_x,0xA7,nullptr,0,nullptr,true);
        compare(*native,*reference,"opening tableau status/queue");
        expect(calls.count==0 && expected_x==status && native->memory[0x118]==status);
        OpeningEngineManager restored; restored.restore(opening.state());
        auto exported=std::make_unique<MemoryBus>(seed); restored.export_legacy_state(*exported);
        for (const unsigned address : {0x500,0x12A,0x50F,0x38,0x526,0x528,0x529,0xF8,0xF9,0xFA})
            expect(exported->memory[address]==native->memory[address]);
        for (unsigned address=0x140;address<0x160;++address)
            expect(exported->memory[address]==native->memory[address]);
        ++prefixes;
    }
    for (const std::uint8_t frame : {0x4E,0xCE,0x5F,0xDF})
    for (const std::uint8_t status : {0,0x40,0x60,0xA7,0xFF})
    for (const std::uint8_t mode : {0,0x60}) {
        auto native=scene_program_fixture(seed,3);
        native->memory[0x500]=frame; native->memory[0x2002]=status;
        native->memory[0x600]=mode; native->use_controller_samples=true;
        SceneController scene;
        compare_interrupt_dispatch(*native,scene,0xA7,"opening tableau complete interrupt");
        ++interrupts;
    }
    std::cout<<prefixes<<" opening tableau ROM prefixes/snapshots; "<<interrupts<<" complete interrupts\n";
}

void check_pan_zoom_room_tables(const MemoryBus& seed) {
    unsigned prefixes=0, setups=0, frames=0, rejected=0, snapshots=0;
    const auto fixture=[&](std::uint8_t room) {
        auto bus=std::make_unique<MemoryBus>(seed);
        std::fill(bus->memory.begin(),bus->memory.begin()+0x800,0);
        bus->mapped=2; bus->memory[0xFB]=2; bus->memory[0x14]=0x10;
        bus->memory[0x17]=room; bus->memory[0x38]=0xC8;
        bus->memory[0x3A]=0x90; bus->memory[0x3B]=1;
        bus->observed_x=0xA7;
        return bus;
    };
    const auto snapshot=[&](SceneController& scene, const MemoryBus& bus) {
        SceneController restored; restored.restore(scene.snapshot());
        auto exported=std::make_unique<MemoryBus>(seed); restored.export_legacy_state(*exported);
        for (const unsigned address : {0x14,0x17,0x28,0x29,0x2A,0x2B,0xFB,0x495,0x496,0x497})
            expect(exported->memory[address]==bus.memory[address]);
        ++snapshots;
    };
    for (unsigned room=0;room<256;++room)
    for (unsigned routine=0;routine<4;++routine) {
        auto native=fixture(static_cast<std::uint8_t>(room));
        // Independent arithmetic for fixture placement; the reference
        // executes SBC/ASL/ADC from the ROM rather than the typed decoder.
        const unsigned relative=(room+256-0x50)&255;
        const unsigned pointer=0xB16+((relative*2)&255);
        native->bank_two[pointer]=0; native->bank_two[pointer+1]=0xB0;
        native->bank_two[0x3000]=1; native->bank_two[0x3001]=0x44;
        native->bank_two[0x3002]=2; native->bank_two[0x3003]=0x21;
        auto reference=std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        const std::uint16_t entries[]{0x827E,0x89E2,0x8609,0x818E};
        if (routine==0) pan.select_room_descriptor(*native);
        if (routine==1) {
            SpriteMotionManager motion; motion.import_legacy_state(*native);
            expect(pan.initialize_objects(*native,motion).has_value());
        }
        if (routine==2) pan.initialize_targets(*native);
        if (routine==3) {
            SceneController scene; expect(scene.return_from_bank_two_room(*native));
            snapshot(scene,*native);
        }
        run_rom(*reference,entries[routine]);
        compare(*native,*reference,"raw pan/zoom room table prefix"); ++prefixes;
    }
    // All raw room bytes can use safe descriptors and compact lists.
    // Admission follows those actual sources, not the room's numeric range.
    for (unsigned room=0;room<256;++room) {
        auto native=fixture(static_cast<std::uint8_t>(room));
        const unsigned relative=(room+256-0x50)&255;
        const unsigned descriptor=0x1150+((relative*4)&255);
        for (unsigned i=0;i<4;++i) native->bank_two[descriptor+i]=seed.bank_two[0x1150+i];
        const unsigned pointer=0xB16+((relative*2)&255);
        native->bank_two[pointer]=0; native->bank_two[pointer+1]=0xB0;
        native->bank_two[0x3000]=0;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        if (!scene.try_advance_bank_two_interrupt(*native,calls))
            throw std::runtime_error("raw room setup rejected "+std::to_string(room));
        run_rom(*reference,0x8010,nullptr,nullptr,0xA7);
        compare(*native,*reference,"raw room complete setup");
        expect(calls.count==0); snapshot(scene,*native); ++setups;
    }
    auto live=fixture(0x50); SceneController setup; NoGameplayCalls setup_calls;
    for (unsigned tick=0;live->memory[0x14]!=0x13;++tick) {
        expect(tick<32 && setup.try_advance_bank_two_interrupt(*live,setup_calls));
    }
    for (unsigned room=0;room<256;++room)
    for (unsigned profile=0;profile<6;++profile)
    for (const std::uint8_t incoming : {0,0xA7,0xFF}) {
        auto native=std::make_unique<MemoryBus>(*live);
        native->memory[0x17]=room; native->observed_x=incoming;
        native->memory[0x14]=profile<2 ? 0x11 : profile==2 ? 0x12 : 0x13;
        if (profile==0) { native->memory[0x18]=2; native->memory[0x19]=0xF8; }
        if (profile==1) { native->memory[0x18]=1; native->memory[0x19]=0xF8; }
        if (profile==4) { native->memory[0x495]=1; native->memory[0x496]=0x4F; }
        if (profile==5) native->memory[0x497]=0x80;
        native->writes.clear(); native->hardware_reads=native->controller_reads=0;
        native->sprite_waits=native->elapsed_cycles=0;
        native->use_controller_samples=true;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        const auto accepted=scene.try_advance_bank_two_interrupt(*native,calls);
        if (!accepted) {
            expect(native->memory==reference->memory && native->writes.empty() &&
                native->hardware_reads==0 && native->controller_reads==0 && calls.count==0);
            ++rejected; continue;
        }
        std::uint8_t expected_x=0;
        run_rom(*reference,0x8010,nullptr,&expected_x,incoming);
        compare(*native,*reference,"raw room entry/live/return interrupt "+std::to_string(room)+"/"+std::to_string(profile));
        expect(calls.count==0 && scene.pan_zoom().state().cpu_x_known &&
            scene.pan_zoom().state().cpu_x_after_interrupt==expected_x);
        snapshot(scene,*native); ++frames;
    }
    std::cout<<prefixes<<" raw room prefixes; "<<setups<<" setups; "<<frames
        <<" entry/live interrupts; "<<rejected<<" atomic source rejects; "<<snapshots<<" snapshots\n";
}

void check_ground_player_context(const MemoryBus& seed) {
    unsigned comparisons=0, missing=0, snapshots=0, interrupts=0;
    const auto fixture=[&]() {
        auto bus=std::make_unique<MemoryBus>(seed);
        std::fill(bus->memory.begin(),bus->memory.begin()+0x800,0);
        bus->mapped=0; bus->memory[0xFB]=0; bus->memory[0x14]=3;
        bus->memory[0x238]=0x70; bus->memory[0x23B]=0x80;
        bus->memory[0x3A]=1; bus->memory[0x3C]=1;
        bus->memory[0x3F]=0xFF; bus->memory[0x10D]=1;
        return bus;
    };
    const auto frame=[](const MemoryBus& bus, std::optional<std::uint8_t> x) {
        return GroundPlayerFrame{bus.memory[0x35],bus.memory[0x10B],bus.memory[0x10D],
            bus.memory[0x3F],bus.memory[0xFA],bus.memory[0x10],x};
    };
    const auto check=[&](MemoryBus& native, std::optional<std::uint8_t> incoming, bool snapshot) {
        auto reference=std::make_unique<MemoryBus>(native);
        SpriteMotionManager motion; motion.import_legacy_state(native);
        AudioSequenceManager audio; audio.import_legacy_state(native);
        const auto before_motion=motion.snapshot(); const auto before_audio=audio.state();
        const auto result=motion.advance_ground_player(native,frame(native,incoming),audio);
        run_rom(*reference,0xE939,nullptr,nullptr,incoming.value_or(0));
        if (result==GroundPlayerFrameResult::Complete) {
            compare(native,*reference,"ground player original $E939"); ++comparisons;
            if (snapshot) {
                SpriteMotionManager restored; restored.restore(motion.snapshot());
                auto exported=std::make_unique<MemoryBus>(seed); restored.export_legacy_state(*exported);
                for (unsigned address=0x238;address<0x284;++address)
                    expect(exported->memory[address]==native.memory[address]);
                for (const unsigned address : {0x13,0x30,0x31,0x32,0x33,0x34,0x36,0x37,0x3A,0x3B,0x3C,0x108})
                    expect(exported->memory[address]==native.memory[address]);
                ++snapshots;
            }
        } else {
            expect(!incoming && native.writes.empty() && native.hardware_reads==0 && audio.state()==before_audio);
            auto before=std::make_unique<MemoryBus>(seed), after=std::make_unique<MemoryBus>(seed);
            SpriteMotionManager saved; saved.restore(before_motion); saved.export_legacy_state(*before);
            motion.export_legacy_state(*after); compare(*before,*after,"missing X owner unchanged");
            ++missing;
        }
        return result;
    };
    for (unsigned pose=0;pose<256;++pose)
    for (unsigned incoming=0;incoming<256;++incoming) {
        auto bus=fixture(); bus->memory[0x36]=pose;
        check(*bus,static_cast<std::uint8_t>(incoming),incoming==0 || incoming==255);
    }
    for (unsigned pose=0;pose<256;++pose)
    for (unsigned gates=0;gates<64;++gates) {
        auto bus=fixture(); bus->memory[0x36]=pose;
        bus->memory[0x35]=gates&1; bus->memory[0x30]=(gates>>1)&1;
        bus->memory[0x33]=(gates>>2)&1; bus->memory[0x3C]=(gates>>3)&1;
        bus->memory[0x3A]=(gates>>4)&1; bus->memory[0x10D]=(gates>>5)&1;
        auto zero=std::make_unique<MemoryBus>(*bus), other=std::make_unique<MemoryBus>(*bus);
        run_rom(*zero,0xE939,nullptr,nullptr,0);
        run_rom(*other,0xE939,nullptr,nullptr,0xA7);
        const bool depends_on_x=zero->memory!=other->memory || zero->writes!=other->writes;
        const auto before=bus->memory;
        const auto result=check(*bus,std::nullopt,false);
        expect((result==GroundPlayerFrameResult::MissingCpuX)==depends_on_x);
        if (depends_on_x) expect(bus->memory==before);
    }
    for (unsigned timer=0;timer<256;++timer)
    for (const std::uint8_t pressed : {0,1,2,3})
    for (const std::uint8_t held : {0,2})
    for (const std::uint8_t chr : {0,7,0xFF})
    for (const std::uint8_t tile : {0,0xFF}) {
        auto bus=fixture(); bus->memory[0x30]=1; bus->memory[0x31]=timer;
        bus->memory[0x36]=7; bus->memory[0x10D]=pressed; bus->memory[0x10B]=held;
        bus->memory[0xFA]=chr; bus->memory[0x3F]=tile;
        check(*bus,std::nullopt,false);
    }
    for (const std::uint8_t ppu : {0,4})
    for (const std::uint8_t incoming : {0,4,6,7,8,0x20,0xA7,0xFF})
    for (const std::uint8_t pose : {7,0x17}) {
        auto bus=room_interrupt_fixture(seed,3,0,ppu);
        bus->memory[0x36]=pose; bus->memory[0x3C]=1; bus->memory[0x10D]=1;
        SceneController scene;
        compare_interrupt_dispatch(*bus,scene,incoming,"ground player complete interrupt"); ++interrupts;
    }
    std::cout<<comparisons<<" ground player ROM comparisons; "<<missing<<" missing-X rejects; "
        <<snapshots<<" snapshots; "<<interrupts<<" complete interrupts\n";
}

void check_opening_program_executor(const MemoryBus& seed) {
    struct NativeProgram final : SceneProgramExecutor {
        SceneController scene;
        NoGameplayCalls calls;
        std::uint8_t incoming_x;
        unsigned executions=0;
        explicit NativeProgram(std::uint8_t x) : incoming_x(x) {}
        std::optional<SceneProgramResult> execute(BootBus& bus) override {
            ++executions;
            return scene.try_advance_scene_ram_program(bus,calls,incoming_x);
        }
    };
    unsigned programs=0, snapshots=0, interrupts=0, rejected=0;
    const auto check_program=[&](MemoryBus& native, std::uint8_t incoming, bool snapshot) {
        auto reference=std::make_unique<MemoryBus>(native);
        OpeningEngineManager opening; opening.import_legacy_state(native);
        NativeProgram program(incoming);
        const auto result=opening.advance_scene_ram_program(native,program);
        if (!result) throw std::runtime_error("program rejected count/phase/overlay/retry/room "+
            std::to_string(programs)+"/"+std::to_string(native.memory[0x14])+"/"+
            std::to_string(native.memory[0x13A])+"/"+std::to_string(native.memory[0x13E])+"/"+
            std::to_string(native.memory[0x13F]));
        std::uint8_t expected_x=0; bool terminated=false;
        run_rom(*reference,0x568,nullptr,&expected_x,incoming,nullptr,0,&terminated);
        compare(native,*reference,"typed opening program executor");
        expect(result->cpu_x==expected_x &&
            (result->route==SceneProgramReturn::Interrupt)==terminated &&
            program.executions==1 && program.calls.count==0);
        ++programs;
        if (snapshot) {
            OpeningEngineManager restored; restored.restore(opening.snapshot());
            auto exported=std::make_unique<MemoryBus>(seed); restored.export_legacy_state(*exported);
            for (const unsigned address : {0x14,0xFB,0x500,0x600})
                if (exported->memory[address]!=native.memory[address])
                    throw std::runtime_error("program snapshot comparison/address/actual/expected "+
                        std::to_string(programs)+"/"+std::to_string(address)+"/"+
                        std::to_string(exported->memory[address])+"/"+std::to_string(native.memory[address]));
            expect(restored.state().scene_timer==(native.memory[0x541] | (native.memory[0x542]<<8)));
            if (native.memory[0xFB]==5) {
                for (const unsigned address : {0x541,0x542})
                    expect(exported->memory[address]==native.memory[address]);
                for (unsigned address=0x2E0;address<0x300;++address)
                    expect(exported->memory[address]==native.memory[address]);
            } else {
                // Other routes own these shared bytes after an early RTI.
                // Retain the snapshot value without exporting stale bank-five work.
                for (const auto& write : exported->writes)
                    expect(write.first!=0x541 && write.first!=0x542 &&
                        !(write.first>=0x2E0 && write.first<0x300));
            }
            ++snapshots;
        }
    };
    // The return postlude decrements high only when low becomes zero,
    // rather than on ordinary 16-bit borrow. Execute every input word.
    for (unsigned timer=0;timer<65536;++timer) {
        auto bus=scene_program_fixture(seed,0);
        bus->memory[0x541]=timer; bus->memory[0x542]=timer>>8;
        check_program(*bus,0xA7,(timer&255)==0 || (timer&255)==1);
    }
    const auto route_fixture=[&](unsigned route, std::uint8_t incoming) {
        auto bus=scene_program_fixture(seed,0);
        bus->memory[0x541]=incoming; bus->memory[0x542]=1;
        if (route==1 || route==2) bus->memory[0x13A]=route;
        if (route>=3 && route<=5) {
            bus->memory[0x13E]=1;
            bus->memory[0x13F]=route==3 ? 1 : route==4 ? 0x50 : 0x78;
        }
        if (route==6) {
            bus->memory[0x14]=0x0C; bus->memory[0x28]=1; bus->memory[0x29]=1;
        }
        return bus;
    };
    for (unsigned route=0;route<7;++route)
    for (unsigned incoming=0;incoming<256;++incoming) {
        auto bus=route_fixture(route,static_cast<std::uint8_t>(incoming));
        check_program(*bus,static_cast<std::uint8_t>(incoming),incoming==0 || incoming==255);
    }
    for (unsigned route=0;route<7;++route)
    for (const std::uint8_t incoming : {0,0xA7}) {
        auto native=route_fixture(route,incoming);
        native->memory[0x500]=7; native->memory[0x526]=2;
        native->use_controller_samples=true;
        auto reference=std::make_unique<MemoryBus>(*native);
        OpeningEngineManager opening; opening.import_legacy_state(*native);
        NativeProgram program(incoming); AudioSequenceManager audio;
        struct Calls final : OpeningCall {
            unsigned count=0;
            void call(BootBus&,std::uint16_t) override { ++count; }
        } calls;
        const auto result=opening.advance_interrupt(*native,calls,audio,nullptr,&program);
        std::uint8_t expected_x=0;
        run_rom(*reference,0x8010,nullptr,&expected_x,incoming,nullptr,0,nullptr,true);
        compare(*native,*reference,"opening interrupt explicit program result");
        expect(result && *result==expected_x && program.executions==1 &&
            program.calls.count==0 && calls.count==0); ++interrupts;
    }
    // Missing context or changed copied code must not retry a fixed-tick
    // adapter or emit an address callback after complete admission fails.
    for (unsigned reason=0;reason<78;++reason) {
        auto native=scene_program_fixture(seed,0);
        native->observed_x=0xA7;
        if (reason==0) native->observed_x.reset();
        else if (reason<=75) native->memory[0x567+reason]^=1;
        else if (reason==76) native->unavailable_prg_address=0x8EEF;
        else {
            native->memory[0x13E]=1; native->memory[0x13F]=0;
            // Original $E693 never decrements X. The nonempty variant-zero
            // list lacks room zero at all 64 byte-wrapped Y positions, so
            // this retry is an exact original loop, not a return route.
            const auto list=static_cast<std::uint16_t>(native->memory[0xE712] |
                (native->memory[0xE713]<<8));
            expect(native->read(list)!=0);
            for (unsigned visit=0;visit<64;++visit)
                expect(native->read(static_cast<std::uint16_t>(list+
                    static_cast<std::uint8_t>(1+4*visit)))!=0);
        }
        const auto before=native->memory;
        SceneController scene;
        struct Calls final : OpeningCall {
            unsigned count=0;
            void call(BootBus&,std::uint16_t) override { ++count; }
        } calls;
        expect(!scene.advance_opening_interrupt(*native,calls));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0); ++rejected;
    }
    {
        auto bus=scene_program_fixture(seed,0);
        OpeningEngineManager opening; opening.import_legacy_state(*bus);
        AudioSequenceManager audio;
        struct Calls final : OpeningCall {
            unsigned count=0;
            void call(BootBus&,std::uint16_t) override { ++count; }
        } calls;
        const auto before=bus->memory;
        expect(!opening.advance_interrupt(*bus,calls,audio)); // No program capability.
        expect(bus->memory==before && bus->writes.empty() && bus->hardware_reads==0 && calls.count==0);
        ++rejected;
        struct RejectProgram final : SceneProgramExecutor {
            unsigned count=0;
            std::optional<SceneProgramResult> execute(BootBus&) override { ++count; return std::nullopt; }
        } unavailable;
        expect(!opening.advance_scene_ram_program(*bus,unavailable));
        expect(bus->memory==before && bus->writes.empty() && unavailable.count==1); ++rejected;
    }
    std::cout<<programs<<" typed scene programs; "<<snapshots<<" snapshots; "<<interrupts
        <<" opening interrupts; "<<rejected<<" atomic unavailable/changed program rejects\n";
}

void check_opening_frame_results(const MemoryBus& seed) {
    constexpr std::array<std::uint16_t,10> consumers{{
        0x81AC,0x81CB,0x822A,0x828A,0x82B7,0x8311,0x8344,0x83DB,0x843C,0x86DD}};
    constexpr std::array<std::uint16_t,17> palette_targets{{
        0x8B09,0x8B12,0x8B29,0x8B3F,0x8B67,0x8B92,0x8BCF,0x8BF0,0x8C48,
        0x8C61,0x8C8E,0x895B,0x858B,0x8589,0x8B33,0x8CBB,0x9004}};
    unsigned rejected=0, prefixes=0, traced=0, snapshots=0, interrupt_rejects=0;
    const auto fixture=[&](std::uint8_t raw, std::uint16_t target, std::uint16_t palette) {
        auto bus=scene_program_fixture(seed,3);
        bus->memory[0x600]=0; bus->memory[0x500]=raw; bus->memory[0x52D]=1;
        for (unsigned i=0;i<11;++i) bus->memory[0x513+i]=bus->bank_five[0xF46+i];
        for (unsigned i=0;i<8;++i) bus->memory[0x51E + i]=bus->bank_five[0xFD6+i];
        for (unsigned i=0;i<26;++i) bus->memory[0x5B8+i]=bus->bank_five[0x734+i];
        const unsigned entry=0x61+static_cast<std::uint8_t>(raw<<1);
        bus->bank_five[entry]=static_cast<std::uint8_t>(target);
        bus->bank_five[entry+1]=static_cast<std::uint8_t>(target>>8);
        bus->bank_five[0xAF5]=static_cast<std::uint8_t>(palette);
        bus->bank_five[0xAF6]=static_cast<std::uint8_t>(palette>>8);
        return bus;
    };
    const auto reject=[&](MemoryBus& native, OpeningFrameResult expected, bool snapshot) {
        const auto before=native.memory;
        OpeningEngineManager opening; opening.import_legacy_state(native);
        const auto saved=opening.snapshot(); AudioSequenceManager audio;
        const auto saved_audio=audio.snapshot();
        struct TrapCalls final : OpeningCall {
            void call(BootBus&,std::uint16_t) override { throw std::runtime_error("frame used address fallback"); }
        } legacy;
        expect(opening.advance_state(native,legacy,audio)==expected);
        expect(native.memory==before && native.writes.empty() && native.hardware_reads==0 &&
            native.controller_reads==0 && audio.state()==saved_audio);
        if (snapshot) {
            OpeningEngineManager restored; restored.restore(saved);
            auto first=std::make_unique<MemoryBus>(seed), second=std::make_unique<MemoryBus>(seed);
            restored.export_legacy_state(*first); opening.export_legacy_state(*second);
            compare(*first,*second,"rejected opening frame owner unchanged"); ++snapshots;
        }
        ++rejected;
    };
    // Every unclassified palette word at a consuming title-repeat entry.
    // Positive target/wait sweeps remain in opening_palette_dispatch_rom.
    for (unsigned word=0;word<65536;++word) {
        if (std::find(palette_targets.begin(),palette_targets.end(),word)!=palette_targets.end()) continue;
        auto bus=fixture(0x29,0x843C,static_cast<std::uint16_t>(word));
        reject(*bus,OpeningFrameResult::UnsupportedPalette,(word&255)==0 || (word&255)==255);
    }
    // Raw frame bytes select the actual consuming target, including moved
    // targets in adjacent table words. Stop the original before $8AE1.
    for (unsigned raw=0;raw<256;++raw)
    for (const auto target : consumers)
    for (const std::uint16_t palette : {0,0x2007,0x8123,0xFFFF})
    for (const std::uint8_t wait : {0,0xFF}) {
        auto native=fixture(static_cast<std::uint8_t>(raw),target,palette);
        native->memory[0x52C]=wait;
        auto reference=std::make_unique<MemoryBus>(*native);
        std::uint16_t reached=0;
        run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0x8AE1,nullptr,true,false,false,
            200000,false,nullptr,nullptr,nullptr,false,nullptr,nullptr,&reached);
        expect(reached==0x8AE1); ++traced;
        reject(*native,OpeningFrameResult::UnsupportedPalette,raw==0 && wait==0);
    }
    std::set<std::uint16_t> targets;
    for (unsigned slot=0;slot<108;++slot)
        targets.insert(static_cast<std::uint16_t>(seed.bank_five[0x61+2*slot] | (seed.bank_five[0x62+2*slot]<<8)));
    for (const std::uint16_t extra : {0x8966,0x90A0,0xC203,0x813B}) targets.insert(extra);
    // Independently discover palette use from ROM control flow for all 93
    // known frame targets. Nonconsumers must ignore an unrelated bad word.
    for (const auto target : targets)
    for (const std::uint8_t raw : {0,0x80}) {
        auto native=fixture(raw,target,0xFFFF);
        auto reference=std::make_unique<MemoryBus>(*native);
        std::uint16_t reached=0;
        run_rom(*reference,0x804F,nullptr,nullptr,0,nullptr,0x8AE1,nullptr,true,false,false,
            200000,false,nullptr,nullptr,nullptr,false,nullptr,nullptr,&reached);
        const bool uses_palette=reached==0x8AE1;
        const auto dispatch=OpeningFrameDispatch::from_address(target);
        expect(dispatch && dispatch->uses_palette_transition()==uses_palette);
        if (uses_palette) {
            reject(*native,OpeningFrameResult::UnsupportedPalette,true);
        } else {
            OpeningEngineManager opening; opening.import_legacy_state(*native);
            AudioSequenceManager audio;
            expect(opening.advance_state(*native,audio)==OpeningFrameResult::Complete);
            compare(*native,*reference,"nonpalette frame with unrelated unsupported word"); ++prefixes;
        }
        ++traced;
    }
    for (const auto target : consumers)
    for (const std::uint8_t raw : {0,0x80})
    for (const std::uint8_t mode : {0,0x60}) {
        auto native=fixture(raw,target,0xFFFF); native->memory[0x600]=mode;
        const auto before=native->memory;
        SceneController scene;
        struct Calls final : OpeningCall {
            unsigned count=0;
            void call(BootBus&,std::uint16_t) override { ++count; }
        } calls;
        expect(!scene.try_advance_bank_five_interrupt(*native,calls,0xA7));
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0); ++interrupt_rejects;
    }
    std::cout<<prefixes<<" nonpalette prefixes; "<<traced<<" ROM palette-call traces; "
        <<rejected<<" atomic frame/palette rejects; "<<snapshots<<" unchanged snapshots; "
        <<interrupt_rejects<<" complete interrupt rejects\n";
}

void check_audio_tick_results(const MemoryBus& seed) {
    unsigned ticks=0, mapped=0, snapshots=0, rejected=0, interrupts=0, interrupt_rejects=0;
    for (std::uint8_t voice=0;voice<8;++voice)
    for (unsigned duration=0;duration<256;++duration)
    for (const std::uint8_t active : {1,0x81}) {
        auto native=audio_voice_fixture(seed,voice);
        const auto record=0x700+24*voice;
        native->memory[record]=active;
        native->memory[record+1]=static_cast<std::uint8_t>(duration);
        native->memory[0x6000]=0xC0; native->memory[0x6001]=0x34;
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native); NoAudioCalls calls;
        const auto result=(duration&1) ? audio.advance_tick(*native,calls) : audio.advance_tick(*native);
        expect(result==AudioTickResult::Complete && calls.count==0);
        run_rom(*reference,0xA000,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,200000,true);
        compare(*native,*reference,"typed audio tick voice/duration/active"); ++ticks;
        if ((duration&15)==0) {
            AudioSequenceManager restored; restored.restore(audio.snapshot());
            auto left=std::make_unique<MemoryBus>(), right=std::make_unique<MemoryBus>();
            audio.export_legacy_state(*left); restored.export_legacy_state(*right);
            expect(left->memory==right->memory); ++snapshots;
        }
    }
    for (unsigned bank=0;bank<256;++bank)
    for (std::uint8_t voice=0;voice<8;++voice) {
        auto native=audio_voice_fixture(seed,voice);
        native->mapped=bank&15; native->memory[0xFB]=static_cast<std::uint8_t>(bank);
        native->memory[0x6000]=0xC0; native->memory[0x6001]=0x34;
        auto reference=std::make_unique<MemoryBus>(*native);
        AudioSequenceManager audio; audio.import_legacy_state(*native); NoAudioCalls calls;
        const auto result=(bank&1) ? audio.advance_mapped_tick(*native,static_cast<std::uint8_t>(bank),calls)
            : audio.advance_mapped_tick(*native,static_cast<std::uint8_t>(bank));
        expect(result==AudioTickResult::Complete && calls.count==0);
        run_rom(*reference,0xC0E6,nullptr,nullptr,0xA7,nullptr,0,nullptr,false,false,false,200000,true);
        compare(*native,*reference,"typed mapped audio raw return bank"); ++mapped;
    }
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const std::uint16_t source : {0x2000,0x2007,0x4016,0x5000,0x6000}) {
        auto native=audio_voice_fixture(seed,voice);
        const auto record=0x700+24*voice;
        native->memory[record+3]=static_cast<std::uint8_t>(source);
        native->memory[record+4]=static_cast<std::uint8_t>(source>>8);
        // The final case is an exact F0 control cycle, rather than I/O.
        native->memory[0x6000]=0xF0; native->memory[0x6001]=0; native->memory[0x6002]=0x60;
        const auto before=native->memory;
        AudioSequenceManager audio; audio.import_legacy_state(*native); const auto owner=audio.snapshot();
        NoAudioCalls calls;
        expect(audio.advance_tick(*native,calls)==AudioTickResult::Unsupported);
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0 && audio.snapshot()==owner);
        ++rejected; ++snapshots;
    }
    // Valid complete NMIs execute the original audio instructions here;
    // these comparisons do not use the harness's native audio primitive.
    for (unsigned bank=0;bank<7;++bank)
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto native=interrupt_fixture(seed,bank);
        native->memory[0x700]=1; native->memory[0x701]=1; native->memory[0x702]=1;
        native->memory[0x703]=0; native->memory[0x704]=0x60;
        native->memory[0x705]=0x6C; native->memory[0x706]=0xA7; native->memory[0x70E]=2;
        native->memory[0x6000]=0xC0; native->memory[0x6001]=0x34;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        const auto result=incoming_x==0 ? scene.try_advance_interrupt(*native,incoming_x)
            : scene.try_advance_interrupt(*native,calls,incoming_x);
        expect(result.has_value() && calls.count==0);
        std::uint8_t expected_x=0; std::vector<std::uint16_t> delays;
        try {
            run_rom(*reference,0xC081,bank==4 ? &delays : nullptr,&expected_x,incoming_x,nullptr,0,nullptr,
                bank==5,bank==1,bank==3,200000,true);
        } catch (const std::exception& e) {
            throw std::runtime_error("typed audio NMI bank "+std::to_string(bank)+": "+e.what());
        }
        for (const auto delay : delays) reference->elapse_cpu_cycles(delay);
        compare(*native,*reference,"typed audio complete interrupt route");
        expect(result->cpu_x==expected_x && native->hardware_reads==reference->hardware_reads);
        ++interrupts;
    }
    struct Buttons final : InputSource {
        unsigned samples=0; InputFrame sample() override { ++samples; return {0x88,0x22,0x88}; }
    };
    // Relocate the first voice to a safe RAM record whose stream is I/O.
    // Command descriptors may replace canonical $0700, so relocation ensures
    // even a setup frame reaches the genuinely unsafe live binding.
    for (unsigned bank=0;bank<7;++bank)
    for (const std::uint8_t incoming_x : {0,0xA7}) {
        auto native=interrupt_fixture(seed,bank);
        native->bank_five[0x2444]=0; native->bank_five[0x2445]=0x60;
        native->memory[0x6000]=1; native->memory[0x6001]=1; native->memory[0x6002]=1;
        native->memory[0x6003]=0; native->memory[0x6004]=0x20;
        native->memory[0x6005]=0x6C; native->memory[0x6006]=0xA7; native->memory[0x600E]=2;
        // WRAM destinations are unsupported independently of the stream;
        // the binding is deliberate failure data, never a new gameplay mode.
        const auto before=native->memory;
        SceneController scene; auto previous=interrupt_fixture(seed,0); scene.import_legacy_state(*previous);
        auto owner_before=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_before);
        NoGameplayCalls calls; Buttons buttons;
        const auto result=incoming_x==0 ? scene.try_advance_interrupt(*native,incoming_x,&buttons)
            : scene.try_advance_interrupt(*native,calls,incoming_x,&buttons);
        expect(!result);
        auto owner_after=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_after);
        expect(native->memory==before && native->writes.empty() && native->hardware_reads==0 &&
            native->controller_reads==0 && calls.count==0 && buttons.samples==0 &&
            owner_before->memory==owner_after->memory);
        ++interrupt_rejects; ++snapshots;
    }
    std::cout<<ticks<<" typed ticks; "<<mapped<<" mapped ticks; "<<rejected<<" atomic tick rejects; "
        <<interrupts<<" independent-audio NMIs; "<<interrupt_rejects<<" atomic NMI rejects; "
        <<snapshots<<" snapshots\n";
}

void check_maze_interrupt_audio(const MemoryBus& seed) {
    unsigned frames=0,rejects=0,snapshots=0;
    const auto fixture=[&](std::uint8_t frame,std::uint8_t voice,std::uint8_t duration) {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4;
        bus->memory[0x500]=frame;
        const auto record=0x700+24*voice;
        bus->memory[record]=1; bus->memory[record+1]=duration; bus->memory[record+2]=1;
        bus->memory[record+3]=0; bus->memory[record+4]=0x60;
        bus->memory[record+5]=0x6C; bus->memory[record+6]=0xA7; bus->memory[record+14]=2;
        bus->memory[0x6000]=0xC0; bus->memory[0x6001]=0x34;
        return bus;
    };
    for (const std::uint8_t frame : {6,8})
    for (std::uint8_t voice=0;voice<8;++voice)
    for (const std::uint8_t duration : {0,1,2,0xFF})
    for (const std::uint8_t mask : {6,0x1E})
    for (const std::uint8_t status : {0,0x40}) {
        auto native=fixture(frame,voice,duration);
        native->memory[0xFE]=mask; native->memory[0x2002]=status;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls; std::uint8_t actual_x=0xA7;
        // Match the shared entry's mapper refresh, then exercise the direct
        // maze entry. Its own new preview must not add production effects.
        dispatch_interrupt(*native);
        expect(scene.try_advance_bank_four_maze_interrupt(*native,calls,nullptr,&actual_x));
        std::uint8_t expected_x=0; std::vector<std::uint16_t> delays;
        run_rom(*reference,0xC081,&delays,&expected_x,0xA7,nullptr,0,nullptr,
            false,false,false,200000,true);
        for (const auto delay : delays) reference->elapse_cpu_cycles(delay);
        compare(*native,*reference,"maze complete audio/raster direct entry");
        expect(actual_x==expected_x && calls.count==0 &&
            native->hardware_reads==reference->hardware_reads);
        SceneController restored; restored.restore(scene.snapshot());
        auto left=std::make_unique<MemoryBus>(),right=std::make_unique<MemoryBus>();
        scene.export_legacy_state(*left); restored.export_legacy_state(*right);
        expect(left->memory==right->memory); ++frames; ++snapshots;
    }
    struct Buttons final : InputSource {
        bool immutable=false;
        unsigned samples=0; InputFrame sample() override { ++samples; return {0,0,0}; }
        std::optional<InputFrame> preview(std::uint8_t) const override {
            return immutable ? std::optional<InputFrame>(InputFrame{}) : std::nullopt;
        }
    };
    for (const bool immutable : {false,true})
    for (const std::uint8_t frame : {6,8})
    for (std::uint8_t voice=0;voice<8;++voice)
    for (unsigned reason=0;reason<7;++reason) {
        auto native=fixture(frame,voice,1);
        const auto record=0x700+24*voice;
        if (reason<4) {
            constexpr std::array<std::uint16_t,4> unsafe{{0x2000,0x2007,0x4016,0x5000}};
            native->memory[record+3]=static_cast<std::uint8_t>(unsafe[reason]);
            native->memory[record+4]=static_cast<std::uint8_t>(unsafe[reason]>>8);
        }
        if (reason==4) {
            native->memory[0x6000]=0xF0; native->memory[0x6001]=0; native->memory[0x6002]=0x60;
        }
        if (reason==5) native->expose_prg_banks=false;
        if (reason==6) native->bank_four[0x48]=0; // Changed final JSR.
        const auto before=native->memory;
        SceneController scene;
        auto previous=interrupt_fixture(seed,0); scene.import_legacy_state(*previous);
        auto owner_before=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_before);
        NoGameplayCalls calls; Buttons buttons; buttons.immutable=immutable; std::uint8_t outgoing_x=0xE7;
        expect(!scene.try_advance_bank_four_maze_interrupt(*native,calls,&buttons,&outgoing_x));
        auto owner_after=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_after);
        expect(native->memory==before && native->writes.empty() && native->mapped==4 &&
            native->hardware_reads==0 && native->controller_reads==0 && calls.count==0 &&
            buttons.samples==0 && outgoing_x==0xE7 && owner_before->memory==owner_after->memory);
        ++rejects; ++snapshots;
    }
    std::cout<<frames<<" complete maze audio/raster ROM matches; "<<rejects
        <<" atomic direct-entry rejects; "<<snapshots<<" snapshots\n";
}

void check_native_session(const MemoryBus& seed) {
    struct ResetProbeBus final : MemoryBus {
        explicit ResetProbeBus(const MemoryBus& source) : MemoryBus(source) {}
        unsigned status_period=1, status_cursor=0, vblank_waits=0;
        std::vector<bool> interrupt_changes;
        std::vector<std::uint8_t> stack_changes;
        std::uint8_t read(std::uint16_t address) override {
            const auto value=MemoryBus::read(address);
            if (address==0x2002)
                return static_cast<std::uint8_t>(0x37 | (++status_cursor % status_period==0 ? 0x80 : 0));
            return value;
        }
        void wait_for_vblank() override {
            ++vblank_waits;
            while ((read(0x2002)&0x80)==0) {}
        }
        void set_interrupts_enabled(bool enabled) override { interrupt_changes.push_back(enabled); }
        void set_stack_pointer(std::uint8_t value) override { stack_changes.push_back(value); }
    };
    unsigned resets=0, adopted=0, snapshots=0, connected=0, rejects=0;
    std::unique_ptr<MemoryBus> reset_reference;
    for (unsigned pattern=0;pattern<4;++pattern)
    for (unsigned period : {1,2,3,7}) {
        auto native=std::make_unique<ResetProbeBus>(seed);
        native->status_period=period;
        for (unsigned i=0;i<0x800;++i)
            native->memory[i]=pattern==0 ? 0 : pattern==1 ? 0xFF : pattern==2 ? 0xA5 :
                static_cast<std::uint8_t>(i*37+11);
        auto reference=std::make_unique<ResetProbeBus>(*native);
        // Execute original reset instructions, without the bank-five reset
        // primitive hook. Stop after the first idle-loop flag store at C07C.
        std::uint8_t expected_x=0;
        run_rom(*reference,0xC000,nullptr,&expected_x,static_cast<std::uint8_t>(pattern*71),
            nullptr,0xC07E);
        NativeSession session;
        const auto reset=session.power_on(*native);
        compare(*native,*reference,"independent reset pattern/period "+
            std::to_string(pattern)+"/"+std::to_string(period));
        expect(reset.cpu_x==expected_x && expected_x==8 && session.execution().initialized &&
            session.execution().cpu_x==expected_x && session.execution().completed_interrupts==0);
        expect(native->status_cursor==reference->status_cursor &&
            native->hardware_reads==reference->hardware_reads && native->vblank_waits==2 &&
            native->interrupt_changes==reference->interrupt_changes &&
            native->interrupt_changes==std::vector<bool>({false,false,true}) &&
            native->stack_changes==reference->stack_changes &&
            native->stack_changes==std::vector<std::uint8_t>({0xFF}));
        reset_reference=std::make_unique<MemoryBus>(*reference); ++resets;
    }
    const auto compare_step=[&](MemoryBus& native,NativeSession& session,
                               const std::string& label,bool independent_audio) {
        const auto before=session.execution();
        const auto bank=native.memory[0xFB];
        auto reference=std::make_unique<MemoryBus>(native);
        const auto result=session.advance_interrupt(native);
        if (result.status!=NativeStepStatus::Advanced || !result.interrupt)
            throw std::runtime_error(label+" rejected");
        std::uint8_t expected_x=0; std::vector<std::uint16_t> delays;
        run_rom(*reference,0xC081,bank==4 ? &delays : nullptr,&expected_x,before.cpu_x,
            nullptr,0,nullptr,bank==5,bank==1,bank==3,200000,independent_audio);
        for (const auto delay : delays) reference->elapse_cpu_cycles(delay);
        compare(native,*reference,label);
        expect(native.hardware_reads==reference->hardware_reads &&
            result.interrupt->cpu_x==expected_x && session.execution().cpu_x==expected_x &&
            static_cast<unsigned>(result.interrupt->route)==bank &&
            session.execution().completed_interrupts==before.completed_interrupts+1);
        return *result.interrupt;
    };
    for (unsigned bank=0;bank<7;++bank)
    for (unsigned incoming=0;incoming<256;++incoming) {
        auto native=interrupt_fixture(seed,bank);
        if (bank==3) native->memory[0x400]=1;
        NativeSession session;
        session.adopt_machine_state(*native,static_cast<std::uint8_t>(incoming),100);
        compare_step(*native,session,"session adopted bank/X "+std::to_string(bank)+"/"+
            std::to_string(incoming),true); ++adopted;
        if ((incoming&31)==0) {
            const auto snapshot=session.snapshot();
            NativeSession restored; restored.restore(snapshot);
            auto resumed=std::make_unique<MemoryBus>(*native);
            native->writes.clear(); resumed->writes.clear();
            compare_step(*native,session,"session original continuation",true);
            compare_step(*resumed,restored,"session restored continuation",true);
            compare(*native,*resumed,"session snapshot continuation");
            expect(session.execution()==restored.execution()); ++snapshots;
        }
    }
    // Start from independently reset machine state, retaining the actual X
    // returned by power_on. No per-mode register guesses or callback objects.
    {
        auto native=std::make_unique<MemoryBus>(seed);
        NativeSession session; session.power_on(*native);
        expect(native->memory==reset_reference->memory && native->mapped==reset_reference->mapped);
        native->use_controller_samples=true;
        unsigned visited=0, tick=0;
        for (;tick<10000;++tick) {
            native->writes.clear(); native->controller_samples={};
            if ((tick&7)==0) {
                const auto button=native->memory[0xFB]==5 ? 3 :
                    native->memory[0xFB]==3 && (native->memory[0x418]&15)==3 ? 1 : 0;
                native->controller_samples[0][button]=1;
            }
            const auto result=compare_step(*native,session,"native boot tick "+std::to_string(tick),false);
            visited |= 1u << static_cast<unsigned>(result.route); ++connected;
            if (native->memory[0xFB]==0 && native->memory[0x14]==3 && native->memory[0x17]==1) break;
        }
        expect(tick<10000 && (visited&0x29)==0x29);
        bool paused=false,resumed=false;
        for (unsigned tick=0;tick<32;++tick) {
            native->writes.clear(); native->controller_samples={};
            if (tick==0 || (native->memory[0xFB]==1 && native->memory[0x500]==2 && native->memory[0x10D]==0))
                native->controller_samples[0][3]=1;
            const auto result=compare_step(*native,session,"native connected pause "+std::to_string(tick),false);
            paused |= result.route==InterruptRoute::Pause;
            resumed |= paused && native->memory[0xFB]==0; ++connected;
            if (resumed && native->memory[0x13A]==0) break;
        }
        expect(paused && resumed && native->memory[0x13A]==0 &&
            session.execution().completed_interrupts==connected);
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {8,0xAA,8}; }
    };
    struct CountingBus final : MemoryBus {
        unsigned reads=0;
        std::uint8_t read(std::uint16_t address) override { ++reads; return MemoryBus::read(address); }
    };
    {
        auto native=std::make_unique<CountingBus>();
        NativeSession session; Buttons buttons;
        const auto result=session.advance_interrupt(*native,&buttons);
        expect(result.status==NativeStepStatus::NotStarted && !result.interrupt &&
            native->reads==0 && native->writes.empty() && buttons.samples==0 &&
            session.execution()==NativeExecutionState{}); ++rejects;
    }
    for (unsigned reason=0;reason<9;++reason) {
        auto native=interrupt_fixture(seed,reason<7 ? reason : 0);
        NativeSession session; session.adopt_machine_state(*native,0xA7,555);
        const auto before=session.execution();
        if (reason<7) native->expose_prg_banks=false;
        if (reason==7) native->memory[0xFB]=7;
        if (reason==8) native->memory[0xC081]=0;
        const auto memory=native->memory; const auto mapped=native->mapped;
        auto owner_before=std::make_unique<MemoryBus>(); session.scene().export_legacy_state(*owner_before);
        Buttons buttons; const auto result=session.advance_interrupt(*native,&buttons);
        auto owner_after=std::make_unique<MemoryBus>(); session.scene().export_legacy_state(*owner_after);
        expect(result.status==NativeStepStatus::Unsupported && !result.interrupt &&
            session.execution()==before && native->memory==memory && native->mapped==mapped &&
            native->writes.empty() && native->hardware_reads==0 && native->controller_reads==0 &&
            buttons.samples==0 && owner_before->memory==owner_after->memory); ++rejects;
    }
    {
        auto native=interrupt_fixture(seed,0); NativeSession session;
        session.adopt_machine_state(*native,0xA7,UINT64_MAX);
        compare_step(*native,session,"host interrupt counter wraps independently",true);
        expect(session.execution().completed_interrupts==0);
    }
    std::cout<<resets<<" independent resets; "<<adopted<<" adopted ROM interrupts; "
        <<snapshots<<" snapshot continuations; "<<connected<<" connected boot/pause interrupts; "
        <<rejects<<" atomic/not-started rejects\n";
}

void check_native_memory_bus(const MemoryBus& seed, const char* rom_path) {
    struct Devices final : NativeBusDevices {
        explicit Devices(const MemoryBus& seed) : ports(seed) { ports.memory[0x2002]=0x80; }
        MemoryBus ports;
        NativeControllerPorts pads;
        unsigned waits=0, sprite_waits=0, cycles=0;
        std::uint8_t read_io(NativeMemoryBus&,std::uint16_t address,std::uint8_t) override {
            const auto value=ports.read(address);
            // Controlled upper data pins, matching the independent fixture.
            // Electrical instruction-fetch open bus belongs to the host.
            if (address==0x4016) return pads.read_player_one(0);
            if (address==0x4017) return pads.read_player_two(0);
            return value;
        }
        void write_io(NativeMemoryBus&,NativeIoWrite write) override {
            const auto address=write.address; const auto value=write.value;
            if (address==0x4016) {
                if ((value&1)!=0) {
                    std::uint8_t held[2]{};
                    for (unsigned port=0;port<2;++port)
                    for (unsigned bit=0;bit<8;++bit)
                        if ((ports.controller_samples[port][bit]&1)!=0) held[port] |= 1u<<bit;
                    pads.set_held_buttons(held[0],held[1]);
                }
                pads.write_strobe(value);
            }
            ports.write(address,value);
        }
        std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus&,
            std::uint16_t) const override { return std::nullopt; }
        void wait_for_vblank(NativeMemoryBus& bus) override {
            ++waits; while ((bus.read(0x2002)&0x80)==0) {}
        }
        void wait_for_sprite_zero_hit(NativeMemoryBus&) override { ++sprite_waits; }
        void elapse_cpu_cycles(NativeMemoryBus&,std::uint16_t count) override { cycles+=count; }
    };
    const auto pattern=[](unsigned offset,unsigned bank_size) {
        return static_cast<std::uint8_t>((offset/bank_size)*37+(offset&255)*13+(offset>>8));
    };
    std::vector<std::uint8_t> program(131072),characters(131072);
    for (unsigned i=0;i<program.size();++i) {
        program[i]=pattern(i,16384); characters[i]=pattern(i,4096);
    }
    auto image=std::make_shared<const NativeCartridgeImage>(program,characters);
    auto devices=std::make_unique<Devices>(seed);
    auto bus=std::make_unique<NativeMemoryBus>(image,*devices);
    unsigned mappings=0, chr_reads=0, mirrors=0, partial_restores=0;
    for (unsigned mode=0;mode<4;++mode)
    for (unsigned value=0;value<32;++value) {
        write_mmc1_control(*bus,static_cast<std::uint8_t>(mode*4));
        write_mmc1_prg_bank(*bus,static_cast<std::uint8_t>(value));
        const unsigned selected=value%8;
        const unsigned slots[4][2]={{selected&6,(selected&6)+1},
            {selected&6,(selected&6)+1},{0,selected},{selected,7}};
        for (const unsigned address : {0x8000,0x9FFF,0xBFFF,0xC000,0xFFFF}) {
            const auto physical=slots[mode][address>=0xC000]*16384+(address%16384);
            expect(bus->read(static_cast<std::uint16_t>(address))==program[physical]); ++mappings;
        }
    }
    for (unsigned split=0;split<2;++split)
    for (unsigned low=0;low<32;++low)
    for (unsigned high=0;high<32;++high) {
        write_mmc1_control(*bus,static_cast<std::uint8_t>(12+16*split));
        write_mmc1_chr_bank_zero(*bus,static_cast<std::uint8_t>(low));
        write_mmc1_chr_bank_one(*bus,static_cast<std::uint8_t>(high));
        for (unsigned address : {0,0xFFF,0x1000,0x1FFF}) {
            const unsigned physical=split ? (address<4096 ? low : high)*4096+address%4096 :
                (low/2)*8192+address;
            expect(bus->read_character(static_cast<std::uint16_t>(address))==characters[physical]); ++chr_reads;
        }
    }
    for (unsigned mirror=0;mirror<4;++mirror) {
        write_mmc1_control(*bus,static_cast<std::uint8_t>(12+mirror));
        const unsigned expected[4][4]={{0,0,0,0},{1,1,1,1},{0,1,0,1},{0,0,1,1}};
        for (unsigned address=0x2000;address<0x3F00;++address) {
            expect(bus->nametable_offset(static_cast<std::uint16_t>(address))==
                expected[mirror][(address%4096)/1024]*1024+address%1024); ++mirrors;
        }
    }
    expect(!bus->read_character(0x2000) && !bus->nametable_offset(0x1FFF) &&
        !bus->nametable_offset(0x3F00) && !bus->read_prg_bank(8,0x8000) &&
        !bus->read_prg_bank(0,0x7FFF) && !bus->read_prg_bank(0,0xC000));
    for (unsigned i=0;i<2048;++i) {
        bus->write(static_cast<std::uint16_t>(i+0x1800),static_cast<std::uint8_t>(i*19));
        for (unsigned mirror=0;mirror<4;++mirror)
            expect(bus->read(static_cast<std::uint16_t>(i+mirror*2048))==static_cast<std::uint8_t>(i*19));
    }
    write_mmc1_prg_bank(*bus,0);
    for (unsigned i=0;i<8192;++i)
        bus->write(static_cast<std::uint16_t>(0x6000+i),static_cast<std::uint8_t>(i*23));
    write_mmc1_prg_bank(*bus,0x10);
    bus->write(0x4018,0xA5); expect(bus->read(0x6000)==0xA5 && bus->read(0x5000)==0xA5);
    bus->write(0x6001,0xEE); expect(bus->read(0x7FFF)==0xEE);
    write_mmc1_prg_bank(*bus,0);
    for (unsigned i=0;i<8192;++i)
        expect(bus->read(static_cast<std::uint16_t>(0x6000+i))==static_cast<std::uint8_t>(i*23));
    // Fifth write selects the destination register. Save at every partial
    // word length, then complete through a different mapper address.
    for (unsigned count=1;count<5;++count)
    for (unsigned value=0;value<32;++value)
    for (unsigned destination=0;destination<4;++destination) {
        bus->write(0x8000,0x80);
        for (unsigned bit=0;bit<count;++bit)
            bus->write(0xFFFF,static_cast<std::uint8_t>((value>>bit)&1));
        const auto snapshot=bus->snapshot();
        auto resumed=std::make_unique<NativeMemoryBus>(image,*devices);
        expect(resumed->restore(snapshot));
        for (unsigned bit=count;bit<5;++bit) {
            const auto address=static_cast<std::uint16_t>(0x8000+destination*0x2000);
            bus->write(address,static_cast<std::uint8_t>((value>>bit)&1));
            resumed->write(address,static_cast<std::uint8_t>((value>>bit)&1));
        }
        const auto& a=bus->state().mapper; const auto& b=resumed->state().mapper;
        const std::uint8_t committed[4]={a.control,a.chr_zero,a.chr_one,a.program};
        expect(committed[destination]==value && a.control==b.control && a.chr_zero==b.chr_zero &&
            a.chr_one==b.chr_one && a.program==b.program && a.serial_shift==0x10 &&
            b.serial_shift==0x10 && bus->state().cpu_ram==resumed->state().cpu_ram &&
            bus->state().cartridge_ram==resumed->state().cartridge_ram); ++partial_restores;
    }
    write_mmc1_control(*bus,3);
    write_mmc1_chr_bank_zero(*bus,0x15); write_mmc1_chr_bank_one(*bus,7);
    write_mmc1_prg_bank(*bus,6);
    bus->write(0xA000,1); bus->write(0xC000,0);
    bus->write(0xFFFD,0xC0);
    expect(bus->state().mapper.control==0x0F && bus->state().mapper.serial_shift==0x10 &&
        bus->state().mapper.chr_zero==0x15 && bus->state().mapper.chr_one==7 &&
        bus->state().mapper.program==6);
    const auto intact=bus->snapshot();
    for (unsigned invalid=0;invalid<6;++invalid) {
        auto state=intact;
        if (invalid==0) state.mapper.control=32;
        if (invalid==1) state.mapper.chr_zero=32;
        if (invalid==2) state.mapper.chr_one=32;
        if (invalid==3) state.mapper.program=32;
        if (invalid==4) state.mapper.serial_shift=0;
        if (invalid==5) state.mapper.serial_shift=32;
        expect(!bus->restore(state) && bus->state().mapper.serial_shift==intact.mapper.serial_shift &&
            bus->state().mapper.control==intact.mapper.control && bus->state().open_bus==intact.open_bus);
    }
    for (unsigned bank=0;bank<8;++bank)
    for (unsigned offset=0;offset<16384;++offset)
        expect(bus->read_prg_bank(static_cast<std::uint8_t>(bank),static_cast<std::uint16_t>(0x8000+offset))==
            program[bank*16384+offset]);
    expect(devices->ports.hardware_reads==0 && devices->ports.writes.empty());
    bus->write(0x3FFD,0x73); expect(devices->ports.writes.back()==std::make_pair(std::uint16_t{0x2005},std::uint8_t{0x73}));
    expect(bus->read(0x3FFA)==0x80);
    bus->write(0x4014,2); bus->write(0x4016,1);
    expect(devices->ports.writes[1].first==0x4014 && devices->ports.writes[2].first==0x4016);
    const auto latch=bus->state().open_bus;
    expect(bus->read_prg_bank(7,0x8000).has_value() && bus->read_character(0).has_value() &&
        !bus->peek_ppu_memory(0x2000) && bus->state().open_bus==latch);
    bus->wait_for_vblank(); bus->wait_for_sprite_zero_hit(); bus->elapse_cpu_cycles(73);
    expect(devices->waits==1 && devices->sprite_waits==1 && devices->cycles==73);
    for (unsigned invalid=0;invalid<3;++invalid) {
        bool rejected=false;
        try {
            if (invalid==0) { NativeCartridgeImage bad({},characters); }
            if (invalid==1) { NativeCartridgeImage bad(program,{}); }
            if (invalid==2) { NativeMemoryBus bad(nullptr,*devices); }
        } catch (const std::invalid_argument&) { rejected=true; }
        expect(rejected);
    }

    // The following devices are deliberately controlled register fixtures.
    // They prove the production memory path, not PPU/APU scheduling or sound.
    std::ifstream rom(rom_path,std::ios::binary); expect(bool(rom));
    rom.seekg(16); rom.read(reinterpret_cast<char*>(program.data()),program.size());
    rom.read(reinterpret_cast<char*>(characters.data()),characters.size()); expect(bool(rom));
    auto real_image=std::make_shared<const NativeCartridgeImage>(program,characters);
    auto hardware=std::make_unique<Devices>(seed);
    hardware->ports.use_controller_samples=true;
    auto machine=std::make_unique<NativeMemoryBus>(real_image,*hardware);
    struct TraceBus final : BootBus {
        explicit TraceBus(NativeMemoryBus& value) : target(value) {}
        NativeMemoryBus& target;
        std::vector<std::pair<std::uint16_t,std::uint8_t>> writes;
        std::uint8_t read(std::uint16_t address) override { return target.read(address); }
        void write(std::uint16_t address,std::uint8_t value) override { writes.emplace_back(address,value); target.write(address,value); }
        void wait_for_vblank() override { target.wait_for_vblank(); }
        void wait_for_sprite_zero_hit() override { target.wait_for_sprite_zero_hit(); }
        void elapse_cpu_cycles(std::uint16_t count) override { target.elapse_cpu_cycles(count); }
        void set_interrupts_enabled(bool value) override { target.set_interrupts_enabled(value); }
        void set_stack_pointer(std::uint8_t value) override { target.set_stack_pointer(value); }
        std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,std::uint16_t address) const override {
            return target.read_prg_bank(bank,address);
        }
    } trace(*machine);
    struct ReferenceBus final : MemoryBus {
        explicit ReferenceBus(const MemoryBus& seed) : MemoryBus(seed) {}
        void wait_for_vblank() override { while ((read(0x2002)&0x80)==0) {} }
    };
    auto reference=std::make_unique<ReferenceBus>(seed);
    reference->memory[0x2002]=0x80; reference->use_controller_samples=true; reference->mirror_cpu_ram=true;
    NativeSession session; const auto reset=session.power_on(trace);
    std::uint8_t expected_x=0;
    run_rom(*reference,0xC000,nullptr,&expected_x,0xA7,nullptr,0xC07E);
    expect(reset.cpu_x==expected_x && machine->state().stack_pointer==0xFF && machine->state().interrupts_enabled);
    const auto compare_machine=[&](const std::string& label) {
        if (trace.writes!=reference->writes) throw std::runtime_error(label+" write mismatch");
        for (unsigned i=0;i<2048;++i)
            if (machine->state().cpu_ram[i]!=reference->memory[i])
                throw std::runtime_error(label+" RAM mismatch "+std::to_string(i));
        for (unsigned i=0;i<8192;++i)
            if (machine->state().cartridge_ram[i]!=reference->memory[0x6000+i])
                throw std::runtime_error(label+" cartridge RAM mismatch "+std::to_string(i));
        for (unsigned i=0x2000;i<=0x4017;++i)
            if (hardware->ports.memory[i]!=reference->memory[i])
                throw std::runtime_error(label+" I/O state mismatch "+std::to_string(i));
        expect((machine->state().mapper.program&7)==reference->mapped &&
            hardware->ports.hardware_reads==reference->hardware_reads &&
            hardware->ports.controller_reads==reference->controller_reads &&
            hardware->sprite_waits==reference->sprite_waits && hardware->cycles==reference->elapsed_cycles);
    };
    compare_machine("production bus reset");
    unsigned connected=0, visited=0, pause_tick=0;
    bool paused=false,resumed=false,ground=false;
    for (unsigned tick=0;tick<10032;++tick) {
        trace.writes.clear(); reference->writes.clear(); hardware->ports.controller_samples={};
        if (!ground && (tick&7)==0) {
            const auto bank=machine->state().cpu_ram[0xFB];
            const auto button=bank==5 ? 3 : bank==3 && (machine->state().cpu_ram[0x418]&15)==3 ? 1 : 0;
            hardware->ports.controller_samples[0][button]=1;
        }
        if (ground) {
            if (pause_tick==0 || (machine->state().cpu_ram[0xFB]==1 && machine->state().cpu_ram[0x500]==2 &&
                    machine->state().cpu_ram[0x10D]==0)) hardware->ports.controller_samples[0][3]=1;
            ++pause_tick;
        }
        reference->controller_samples=hardware->ports.controller_samples;
        const auto bank=machine->state().cpu_ram[0xFB]; const auto incoming=session.execution().cpu_x;
        const auto result=session.advance_interrupt(trace);
        expect(result.status==NativeStepStatus::Advanced && result.interrupt.has_value());
        run_rom(*reference,0xC081,nullptr,&expected_x,incoming,nullptr,0,nullptr,bank==5,bank==1,bank==3);
        compare_machine("production bus interrupt "+std::to_string(tick));
        expect(result.interrupt->cpu_x==expected_x); ++connected;
        visited |= 1u << static_cast<unsigned>(result.interrupt->route);
        ground |= machine->state().cpu_ram[0xFB]==0 && machine->state().cpu_ram[0x14]==3 && machine->state().cpu_ram[0x17]==1;
        paused |= ground && result.interrupt->route==InterruptRoute::Pause;
        resumed |= paused && machine->state().cpu_ram[0xFB]==0;
        if (resumed && machine->state().cpu_ram[0x13A]==0) break;
    }
    expect(ground && paused && resumed && (visited&0x2B)==0x2B &&
        session.execution().completed_interrupts==connected);
    std::cout<<mappings<<" PRG mappings; "<<chr_reads<<" CHR reads; "<<mirrors
        <<" nametable mappings; "<<partial_restores<<" partial-word snapshots; "
        <<connected<<" production-bus boot/pause ROM interrupts\n";
}

void check_native_controller_ports(const MemoryBus& seed) {
    unsigned polls=0, snapshots=0, pin_checks=0;
    struct PadBus final : MemoryBus {
        explicit PadBus(const MemoryBus& seed) : MemoryBus(seed) {}
        NativeControllerPorts pads;
        std::uint8_t pins_one=0,pins_two=0,upper=0xE0;
        std::uint8_t read(std::uint16_t address) override {
            if (address==0x4016) { ++controller_reads; return pads.read_player_one(upper,pins_one); }
            if (address==0x4017) { ++controller_reads; return pads.read_player_two(upper,pins_two); }
            return MemoryBus::read(address);
        }
        void write(std::uint16_t address,std::uint8_t value) override {
            MemoryBus::write(address,value);
            if (address==0x4016) pads.write_strobe(value);
        }
    };
    auto native=std::make_unique<PadBus>(seed);
    auto reference=std::make_unique<MemoryBus>(seed); reference->use_controller_samples=true;
    // Complete Cartesian product of both pads, also covering every pair of
    // old/new player-one held bytes for the ROM's newly-pressed calculation.
    for (unsigned one=0;one<256;++one)
    for (unsigned two=0;two<256;++two) {
        native->writes.clear(); reference->writes.clear();
        native->memory[0x10B]=reference->memory[0x10B]=static_cast<std::uint8_t>(two);
        native->memory[0x10C]=reference->memory[0x10C]=static_cast<std::uint8_t>(one^two);
        native->memory[0x10D]=reference->memory[0x10D]=0x7D;
        native->pads.set_held_buttons(static_cast<std::uint8_t>(one),static_cast<std::uint8_t>(two));
        for (unsigned bit=0;bit<8;++bit) {
            reference->controller_samples[0][bit]=static_cast<std::uint8_t>(0xE0|((one>>bit)&1));
            reference->controller_samples[1][bit]=static_cast<std::uint8_t>(0xE0|((two>>bit)&1));
        }
        SceneInputManager input; input.import_legacy_state(*native); input.poll(*native,nullptr);
        run_rom(*reference,0xC2D9);
        compare(*native,*reference,"native controller ROM poll");
        expect(input.state().player_one_held==one && input.state().player_two_held==two &&
            input.state().player_one_pressed==static_cast<std::uint8_t>(one&~two)); ++polls;
    }
    // Peripheral D1 is merged by the original game poll; D2-D4 and the CPU
    // upper pins are retained in scratch but do not become held buttons.
    for (const std::uint8_t pins : {0,2,4,8,16,30})
    for (unsigned value=0;value<256;++value) {
        native->writes.clear(); reference->writes.clear();
        native->pins_one=pins; native->pins_two=static_cast<std::uint8_t>(pins^0x1C);
        native->pads.set_held_buttons(static_cast<std::uint8_t>(value),static_cast<std::uint8_t>(value^0xA5));
        for (unsigned bit=0;bit<8;++bit) {
            reference->controller_samples[0][bit]=static_cast<std::uint8_t>(0xE0|pins|((value>>bit)&1));
            reference->controller_samples[1][bit]=static_cast<std::uint8_t>(0xE0|(pins^0x1C)|(((value^0xA5)>>bit)&1));
        }
        poll_controllers(*native); run_rom(*reference,0xC2D9);
        compare(*native,*reference,"native controller peripheral pin poll"); ++polls;
    }
    for (unsigned held=0;held<256;++held)
    for (unsigned prefix=0;prefix<13;++prefix) {
        NativeControllerPorts original;
        original.set_held_buttons(static_cast<std::uint8_t>(held),static_cast<std::uint8_t>(held^0xA5));
        original.write_strobe(0x81); original.write_strobe(0x80);
        original.set_held_buttons(static_cast<std::uint8_t>(~held),static_cast<std::uint8_t>(held));
        for (unsigned bit=0;bit<prefix;++bit) {
            const auto expected=bit<8 ? (held>>bit)&1 : 1;
            expect(original.read_player_one(0)==expected);
        }
        const auto snapshot=original.snapshot();
        NativeControllerPorts restored; restored.restore(snapshot);
        // Repeated low writes must not reload the partially consumed words.
        original.write_strobe(0xFE); restored.write_strobe(0);
        for (unsigned bit=prefix;bit<24;++bit) {
            const auto upper=static_cast<std::uint8_t>((held+bit)&0xE0);
            const auto pins=static_cast<std::uint8_t>((held^bit)&0x1E);
            const auto expected=static_cast<std::uint8_t>(upper|pins|(bit<8 ? (held>>bit)&1 : 1));
            expect(original.read_player_one(upper,pins)==expected && restored.read_player_one(upper,pins)==expected);
        }
        for (unsigned bit=0;bit<16;++bit) {
            const auto expected=bit<8 ? ((held^0xA5)>>bit)&1 : 1;
            expect(original.read_player_two(0)==expected && restored.read_player_two(0)==expected);
        }
        expect(original.state().pads[0].held_buttons==static_cast<std::uint8_t>(~held) &&
            original.state().pads[0].shift_register==0xFF && original.state().pads[1].shift_register==0xFF);
        ++snapshots;
    }
    for (unsigned upper=0;upper<256;++upper)
    for (unsigned pins=0;pins<256;++pins) {
        NativeControllerPorts pads;
        pads.set_held_buttons(static_cast<std::uint8_t>(upper),static_cast<std::uint8_t>(~upper));
        pads.write_strobe(1);
        const auto snapshot=pads.snapshot(); NativeControllerPorts restored; restored.restore(snapshot);
        const auto expected_one=static_cast<std::uint8_t>((upper&0xE0)|(pins&0x1E)|(upper&1));
        const auto expected_two=static_cast<std::uint8_t>((upper&0xE0)|(pins&0x1E)|((~upper)&1));
        for (unsigned repeat=0;repeat<3;++repeat) {
            expect(pads.read_player_one(static_cast<std::uint8_t>(upper),static_cast<std::uint8_t>(pins))==expected_one &&
                restored.read_player_one(static_cast<std::uint8_t>(upper),static_cast<std::uint8_t>(pins))==expected_one &&
                pads.read_player_two(static_cast<std::uint8_t>(upper),static_cast<std::uint8_t>(pins))==expected_two);
        }
        expect(pads.state().pads[0].shift_register==snapshot.pads[0].shift_register &&
            pads.state().pads[1].shift_register==snapshot.pads[1].shift_register);
        pads.set_held_buttons(static_cast<std::uint8_t>(~upper),static_cast<std::uint8_t>(upper));
        expect(pads.read_player_one(0)==((~upper)&1) && pads.read_player_two(0)==(upper&1));
        pads.write_strobe(3); pads.write_strobe(2);
        expect(!pads.state().strobe && pads.read_player_one(0)==((~upper)&1)); ++pin_checks;
    }
    std::cout<<polls<<" original controller polls; "<<snapshots<<" partial-poll snapshots; "
        <<pin_checks<<" upper/peripheral-pin and high-strobe checks\n";
}

void check_scene_effect_manager(const MemoryBus& seed) {
    unsigned lookups=0,animations=0,snapshots=0,nmis=0,programs=0,rejects=0;
    const auto check_state=[](const SceneEffectManager& effects,const MemoryBus& bus) {
        const auto& s=effects.state();
        expect(s.effect_id==bus.memory[0x405] && s.stage==bus.memory[0x438] &&
            s.schedule_offset==bus.memory[0x439] && s.delay==bus.memory[0x43A]);
    };
    for (unsigned event_class=0;event_class<4;++event_class)
    for (unsigned room=0;room<79;++room)
    for (unsigned scroll=0;scroll<16;++scroll)
    for (const std::uint8_t stage : {0,1,0x80,0x81,0xFF}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=0;
        native->memory[0x16]=static_cast<std::uint8_t>(event_class);
        native->memory[0x17]=static_cast<std::uint8_t>(room);
        native->memory[0x18]=static_cast<std::uint8_t>(scroll);
        native->memory[0x405]=0xA5; native->memory[0x438]=stage;
        native->memory[0x439]=0x17; native->memory[0x43A]=0x37;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneEffectManager effects; effects.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        const auto result=effects.lookup_event(*native,rooms.state());
        expect(result!=SceneEffectResult::Unsupported);
        run_rom(*reference,0xD7B2,nullptr,nullptr,0,nullptr,0xD13A);
        compare(*native,*reference,"typed scene-event lookup");
        check_state(effects,*native); ++lookups;
    }
    const auto compare_animation=[&](MemoryBus& native,SceneEffectManager& effects,std::uint8_t frame) {
        auto reference=std::make_unique<MemoryBus>(native);
        const auto result=effects.advance(native,frame);
        expect(result!=SceneEffectResult::Unsupported);
        // CompleteScene is a request to the enclosing controller. Stop the
        // instruction reference at exactly that unexecuted $D13A boundary.
        run_rom(*reference,0xD8CB,nullptr,nullptr,0,nullptr,0xD13A);
        compare(native,*reference,"typed scene-effect animation");
        expect(native.hardware_reads==reference->hardware_reads);
        check_state(effects,native); ++animations;
        return result;
    };
    for (unsigned stage=0;stage<256;++stage)
    for (const std::uint8_t delay : {0,1,2,0xFF})
    for (const std::uint8_t frame : {0,1})
    for (const std::uint8_t id : {0,1}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=0;
        native->memory[0x405]=id; native->memory[0x438]=static_cast<std::uint8_t>(stage);
        native->memory[0x439]=0x24; native->memory[0x43A]=delay; native->memory[0x10]=frame;
        native->memory[0xFF]=0xB0; native->memory[0xFE]=0x1E;
        SceneEffectManager effects; effects.import_legacy_state(*native);
        compare_animation(*native,effects,frame);
        if ((stage&31)==0 && id==1) {
            const auto snapshot=effects.snapshot(); SceneEffectManager restored; restored.restore(snapshot);
            auto resumed=std::make_unique<MemoryBus>(*native);
            auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
            check_state(restored,*exported);
            native->writes.clear(); resumed->writes.clear();
            native->memory[0x10]=resumed->memory[0x10]=static_cast<std::uint8_t>(frame^1);
            compare_animation(*native,effects,static_cast<std::uint8_t>(frame^1));
            compare_animation(*resumed,restored,static_cast<std::uint8_t>(frame^1));
            compare(*native,*resumed,"scene-effect restored continuation"); ++snapshots;
        }
    }
    // Original DEY is byte-sized. Offsets 05/06 specifically wrap one or
    // more palette reads past Y=00, unlike the old wider subtraction.
    for (unsigned offset=0;offset<256;++offset)
    for (const std::uint8_t stage : {0x82,0xFF})
    for (const std::uint8_t delay : {0,1,2,0xFF})
    for (const std::uint8_t frame : {0,1}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=0;
        native->memory[0x405]=1; native->memory[0x438]=stage;
        native->memory[0x439]=static_cast<std::uint8_t>(offset); native->memory[0x43A]=delay;
        native->memory[0x10]=frame; native->memory[0xFF]=0xB0; native->memory[0xFE]=0x1E;
        SceneEffectManager effects; effects.import_legacy_state(*native);
        const auto result=compare_animation(*native,effects,frame);
        expect((result==SceneEffectResult::CompleteScene)==(delay==1 && offset==4));
    }
    for (unsigned room=0;room<79;++room)
    for (const std::uint8_t stage : {0,0x80,0x81,0x82})
    for (const std::uint8_t delay : {1,0xFF})
    for (const bool program : {false,true}) {
        auto native=program ? scene_program_fixture(seed,2) : room_interrupt_fixture(seed,2,0,0);
        native->memory[0x17]=static_cast<std::uint8_t>(room);
        native->memory[0x16]=room<0x12 ? 0 : room<0x30 ? 1 : room<0x40 ? 2 : 3;
        const auto address=static_cast<std::uint16_t>(0x8009+6*room);
        native->memory[0x2C]=static_cast<std::uint8_t>(address);
        native->memory[0x2D]=static_cast<std::uint8_t>(address>>8);
        native->memory[0x405]=1; native->memory[0x438]=stage;
        native->memory[0x439]=stage==0x82 ? 4 : 0x24; native->memory[0x43A]=delay;
        SceneController scene;
        if (program) { compare_scene_program(*native,scene,0xA7,"typed scene-effect copied program"); ++programs; }
        else { compare_interrupt_dispatch(*native,scene,0xA7,"typed scene-effect complete NMI"); ++nmis; }
        const auto snapshot=scene.snapshot();
        expect(snapshot.effects.effect_id==native->memory[0x405] && snapshot.effects.stage==native->memory[0x438] &&
            snapshot.effects.schedule_offset==native->memory[0x439] && snapshot.effects.delay==native->memory[0x43A]);
        SceneController restored; restored.restore(snapshot);
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        check_state(restored.effects(),*exported); ++snapshots;
    }
    for (const std::uint8_t stage : {0,0x80})
    for (const std::uint16_t list : {0,0x600,0x6000}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=0;
        native->memory[0x14]=2; native->memory[0x17]=0xFF;
        native->memory[0x405]=1; native->memory[0x438]=stage;
        const auto table=stage==0 ? 0xD88B : 0xD883;
        native->memory[table]=static_cast<std::uint8_t>(list);
        native->memory[table+1]=static_cast<std::uint8_t>(list>>8);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneEffectManager effects; effects.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        expect(effects.lookup_event(*native,rooms.state())==SceneEffectResult::Unsupported);
        bool looping=false;
        try { run_rom(*reference,0xD7B2,nullptr,nullptr,0,nullptr,0,nullptr,false,false,false,3000); }
        catch (const std::runtime_error& error) {
            looping=std::string(error.what()).find("ROM oracle did not terminate")!=std::string::npos;
        }
        expect(looping); compare(*native,*reference,"proved scene-event cycle prefix");
        auto whole=std::make_unique<MemoryBus>(*native); whole->writes.clear();
        const auto before=whole->memory; SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*whole,calls,0xA7) && whole->writes.empty() &&
            whole->memory==before && whole->hardware_reads==0 && calls.count==0); ++rejects;
    }
    {
        auto bus=std::make_unique<MemoryBus>(seed); SceneEffectManager effects;
        effects.restore({0,0xFF,0xA5,0x5A});
        bus->memory[0x405]=1; bus->memory[0x438]=0x80;
        expect(effects.advance(*bus,0)==SceneEffectResult::Continue && bus->writes.empty() &&
            effects.state().effect_id==0 && effects.state().stage==0xFF);
    }
    for (const std::uint8_t stage : {0,0x80})
    for (const std::uint16_t list : {0x100,0x1100,0x2000,0x3000,0x4016,0x5000}) {
        auto native=std::make_unique<MemoryBus>(seed); native->mapped=0;
        native->memory[0x14]=2; native->memory[0x17]=0xFF; native->memory[0x438]=stage;
        const auto table=stage==0 ? 0xD88B : 0xD883;
        native->memory[table]=static_cast<std::uint8_t>(list);
        native->memory[table+1]=static_cast<std::uint8_t>(list>>8);
        native->trace_unsafe_sources=true;
        SceneEffectManager effects; effects.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        native->unsafe_source_reads=0; // Only observe actual list traversal.
        expect(effects.lookup_event(*native,rooms.state())==SceneEffectResult::Unsupported &&
            native->unsafe_source_reads==0 && native->hardware_reads==0 && native->controller_reads==0);
        native->writes.clear(); const auto before=native->memory;
        SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*native,calls,0xA7) && native->writes.empty() &&
            native->memory==before && native->hardware_reads==0 && native->controller_reads==0 && calls.count==0);
        ++rejects;
    }
    for (const std::uint8_t stage : {0,0x80})
    for (const std::uint16_t list : {0,0x600,0x6000,0x100,0x2000,0x4016}) {
        auto native=scene_program_fixture(seed,2);
        native->memory[0x17]=0xFF; native->memory[0x16]=0; native->memory[0x438]=stage;
        const auto table=stage==0 ? 0xD88B : 0xD883;
        native->memory[table]=static_cast<std::uint8_t>(list);
        native->memory[table+1]=static_cast<std::uint8_t>(list>>8);
        const auto before=native->memory; SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_scene_ram_program(*native,calls,0xA7) && native->writes.empty() &&
            native->memory==before && native->hardware_reads==0 && native->controller_reads==0 && calls.count==0);
        ++rejects;
    }
    std::cout<<lookups<<" scene-event ROM lookups; "<<animations<<" effect ROM animations; "
        <<snapshots<<" snapshots; "<<nmis<<" complete NMIs; "<<programs<<" copied programs; "
        <<rejects<<" atomic lookup rejects\n";
}

void check_scene_effect_drawing(const MemoryBus& seed) {
    unsigned accepted=0,source_rejects=0,packets=0,snapshots=0,atomic_rejects=0,programs=0;
    const auto fixture=[&](bool primary,std::uint8_t id) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mapped=0; bus->mirror_cpu_ram=true;
        bus->memory[0x405]=id; bus->memory[0x438]=primary ? 0x80 : 0;
        bus->memory[0x439]=0xA5; bus->memory[0x43A]=0x5A;
        bus->memory[0xFF]=0xB0; bus->memory[0xFE]=0x1E;
        return bus;
    };
    const auto retarget=[](MemoryBus& bus,bool primary,std::uint8_t id,std::uint16_t pointer) {
        auto bank=std::make_shared<std::array<std::uint8_t,16384>>(*bus.bank_three);
        const auto offset=(primary ? 0x30E : 0x32A)+static_cast<std::uint8_t>(id<<1);
        (*bank)[offset]=static_cast<std::uint8_t>(pointer); (*bank)[offset+1]=static_cast<std::uint8_t>(pointer>>8);
        bus.bank_three=bank;
    };
    const auto check=[&](MemoryBus& native,bool must_accept=false) {
        auto reference=std::make_unique<MemoryBus>(native);
        SceneEffectManager effects; effects.import_legacy_state(native);
        const auto before=effects.snapshot();
        const auto result=effects.advance(native,native.memory[0x10]);
        bool unsafe=false;
        try { run_rom(*reference,0xD8CB,nullptr,nullptr,0,nullptr,0xD13A); }
        catch (const std::runtime_error& error) {
            unsafe=std::string(error.what()).find("PPU oracle unsupported data source")!=std::string::npos;
            if (!unsafe) throw;
        }
        expect((result==SceneEffectResult::Unsupported)==unsafe);
        if (must_accept) expect(!unsafe);
        compare(native,*reference,"effect drawing original PPU instructions");
        expect(native.hardware_reads==reference->hardware_reads);
        if (unsafe) {
            expect(effects.state().effect_id==before.effect_id && effects.state().stage==before.stage &&
                effects.state().schedule_offset==before.schedule_offset && effects.state().delay==before.delay);
            ++source_rejects;
        } else ++accepted;
        SceneEffectManager restored; restored.restore(effects.snapshot());
        auto exported=std::make_unique<MemoryBus>(); restored.export_legacy_state(*exported);
        expect(exported->memory[0x405]==native.memory[0x405] && exported->memory[0x438]==native.memory[0x438] &&
            exported->memory[0x439]==native.memory[0x439] && exported->memory[0x43A]==native.memory[0x43A]);
        ++snapshots;
    };
    // Classify actual byte-wrapped selections rather than imposing the
    // extracted table's named ID range. The reference executes both C100
    // and C170 instructions, including each indirect stream fetch.
    for (const bool primary : {false,true})
    for (unsigned id=0;id<256;++id)
    for (const std::uint8_t status : {0,0x40,0x80,0xFF})
    for (const std::uint8_t mask : {0,0x1E}) {
        auto bus=fixture(primary,static_cast<std::uint8_t>(id));
        bus->memory[0x2002]=status; bus->memory[0xFE]=mask;
        check(*bus);
    }
    // Valid RAM data covers every repeat/increment/count combination for
    // each family and for primary's separately parsed inline overlay.
    for (unsigned destination=0;destination<3;++destination)
    for (unsigned control=0;control<256;++control)
    for (const std::uint8_t status : {0,0xA7}) {
        auto bus=fixture(destination!=0,1);
        bus->memory[0x2002]=status;
        if (destination==2) { bus->memory[0xD8FE]=0; bus->memory[0xD8FF]=0x60; }
        else retarget(*bus,destination!=0,1,0x6000);
        bus->memory[0x6000]=(control&1)!=0 ? 0x3F : 0x20;
        bus->memory[0x6001]=0xFD; bus->memory[0x6002]=static_cast<std::uint8_t>(control);
        const unsigned count=(control&0x3F)!=0 ? control&0x3F : 64;
        const unsigned payload=(control&0x40)!=0 ? 1 : count;
        for (unsigned i=0;i<payload;++i) bus->memory[0x6003+i]=static_cast<std::uint8_t>(i*17+control);
        bus->memory[0x6003+payload]=0xFF;
        check(*bus,true); ++packets;
    }
    for (unsigned destination=0;destination<3;++destination)
    for (const std::uint16_t pointer : {0x100,0x1FA,0x1100,0x00FF,0x08FF,0x1FFF,0x2000,0x2002,0x4016,0x5FFF}) {
        auto bus=fixture(destination!=0,1);
        bus->memory[0x7FF]=0x20;
        if (destination==2) { bus->memory[0xD8FE]=static_cast<std::uint8_t>(pointer); bus->memory[0xD8FF]=static_cast<std::uint8_t>(pointer>>8); }
        else retarget(*bus,destination!=0,1,pointer);
        check(*bus);
    }
    // Complete entries must discard even a late second-stream failure.
    // A secondary event at room 03/scroll 07 selects ID 02; primary room
    // 00/scroll 00 selects ID 01. Patch the actual selected table word.
    for (unsigned context=0;context<3;++context)
    for (unsigned destination=0;destination<3;++destination)
    for (const std::uint16_t pointer : {0x100,0x1FFF,0x2002,0x4016}) {
        auto bus=context==0 ? room_interrupt_fixture(seed,2,0,0) : scene_program_fixture(seed,2);
        const bool primary=destination!=0; const auto id=primary ? 1 : 2;
        bus->memory[0x17]=primary ? 0 : 3; bus->memory[0x16]=0; bus->memory[0x18]=primary ? 0 : 7;
        bus->memory[0x438]=primary ? 0x80 : 0; bus->memory[0x405]=1; bus->memory[0x7FF]=0x20;
        if (destination==2) { bus->memory[0xD8FE]=static_cast<std::uint8_t>(pointer); bus->memory[0xD8FF]=static_cast<std::uint8_t>(pointer>>8); }
        else retarget(*bus,primary,static_cast<std::uint8_t>(id),pointer);
        const auto before=bus->memory; const auto mapped=bus->mapped;
        SceneController scene; NoGameplayCalls calls;
        if (context==1) expect(!scene.try_advance_scene_ram_program(*bus,calls,0xA7));
        else expect(!scene.try_advance_interrupt(*bus,calls,0xA7));
        expect(bus->memory==before && bus->writes.empty() && bus->mapped==mapped && bus->hardware_reads==0 &&
            bus->controller_reads==0 && calls.count==0); ++atomic_rejects;
    }
    for (const bool primary : {false,true})
    for (const std::uint16_t address : {0xDA45,0xDA46,0xDA47,0xDA4A,0xD8FB,0xD8FC,0xD8FD}) {
        auto bus=fixture(primary,1); bus->memory[address]^=1;
        if (!primary && address>=0xD8FB && address<=0xD8FD) { check(*bus,true); continue; }
        SceneEffectManager effects; effects.import_legacy_state(*bus); const auto before=bus->memory;
        expect(effects.advance(*bus,0)==SceneEffectResult::Unsupported && bus->memory==before &&
            bus->writes.empty() && bus->hardware_reads==0); ++atomic_rejects;
    }
    // Unused drawing code must not gate inactive or already-running work.
    for (const std::uint8_t stage : {0,1,2,0x80,0x81,0x82,0xFF})
    for (const std::uint8_t id : {0,1}) {
        if (id!=0 && (stage==0 || stage==0x80)) continue;
        auto bus=fixture(false,id); bus->memory[0x438]=stage;
        bus->memory[0xDA45]=bus->memory[0xD8FB]=0;
        check(*bus,true);
    }
    for (const std::uint16_t source : {0x100,0x1FF,0x900,0x11FF,0x1900}) {
        auto bus=std::make_unique<MemoryBus>(seed); bus->mirror_cpu_ram=true;
        bus->memory[0x500]=static_cast<std::uint8_t>(source); bus->memory[0x501]=static_cast<std::uint8_t>(source>>8);
        bus->memory[source&0x7FF]=0xFF;
        const auto before=bus->memory; PpuCommandStreamParser parser;
        parser.restore({0x1234,0x5678,0xA0,0xA7,3});
        expect(!parser.can_upload(*bus,0x500,PpuStreamSourcePolicy::RejectStackRam) &&
            !parser.try_upload(*bus,0x500,PpuStreamSourcePolicy::RejectStackRam) &&
            bus->memory==before && bus->writes.empty() && bus->hardware_reads==0 &&
            parser.state().cursor==0x1234 && parser.state().packets==3);
        expect(parser.try_upload(*bus,0x500)); // Existing default source contract.
        ++atomic_rejects;
    }
    // Shipped events through both normal NMI and copied-program contexts,
    // now with original PPU parser instructions in the reference.
    for (const bool program : {false,true})
    for (const std::uint8_t room : {0,3,9,10,18,23,28,31,34,48,54,60,64,65,66,68,73})
    for (const std::uint8_t scroll : {0,2,3,7})
    for (const std::uint8_t stage : {0,0x80}) {
        auto bus=program ? scene_program_fixture(seed,2) : room_interrupt_fixture(seed,2,0,0);
        bus->memory[0x17]=room; bus->memory[0x18]=scroll;
        bus->memory[0x16]=room<0x12 ? 0 : room<0x30 ? 1 : room<0x40 ? 2 : 3;
        bus->memory[0x438]=stage; bus->memory[0x405]=1;
        const auto record=static_cast<std::uint16_t>(0x8009+6*room);
        bus->memory[0x2C]=static_cast<std::uint8_t>(record); bus->memory[0x2D]=static_cast<std::uint8_t>(record>>8);
        SceneController scene;
        if (program) compare_scene_program(*bus,scene,0xA7,"effect drawing copied program original parser");
        else compare_interrupt_dispatch(*bus,scene,0xA7,"effect drawing complete NMI original parser");
        ++programs;
    }
    std::cout<<accepted<<" original PPU effect frames; "<<source_rejects<<" observed source rejections; "
        <<packets<<" packet variants; "<<snapshots<<" snapshots; "<<atomic_rejects<<" atomic rejects; "
        <<programs<<" complete NMI/program comparisons\n";
}

void check_pause_drawing_results(const MemoryBus& seed) {
    unsigned frames=0,rejected_prefixes=0,snapshots=0,atomic_rejects=0,nmis=0;
    constexpr std::array<std::uint16_t,3> words{{0x83D8,0x8405,0x840A}};
    const auto fixture=[&](std::uint8_t raw=1) {
        auto bus=pause_fixture(seed,raw); bus->mirror_cpu_ram=true; bus->use_controller_samples=true;
        const auto entry=0x41+static_cast<std::uint8_t>(raw<<1);
        bus->bank_one[entry]=0x54; bus->bank_one[entry+1]=0x80;
        for (unsigned bit=0;bit<8;++bit) {
            bus->controller_samples[0][bit]=static_cast<std::uint8_t>((0x81>>bit)&1);
            bus->controller_samples[1][bit]=static_cast<std::uint8_t>((0x42>>bit)&1);
        }
        return bus;
    };
    const auto retarget=[&](MemoryBus& bus,unsigned upload,std::uint16_t pointer) {
        bus.bank_one[words[upload]-0x8000]=static_cast<std::uint8_t>(pointer);
        bus.bank_one[words[upload]-0x8000+1]=static_cast<std::uint8_t>(pointer>>8);
    };
    const auto check=[&](MemoryBus& native,bool must_accept=false) {
        auto reference=std::make_unique<MemoryBus>(native);
        PauseOverlayManager pause; pause.import_legacy_state(native);
        SceneInputManager input; input.import_legacy_state(native);
        AudioSequenceManager audio; NoAudioCalls calls;
        const bool result=pause.advance_frame(native,input,audio,calls);
        bool unsafe=false;
        try { run_rom(*reference,0x802F,nullptr,nullptr,0xA7,nullptr,0,nullptr,false,true); }
        catch (const std::runtime_error& error) {
            unsafe=std::string(error.what()).find("PPU oracle unsupported data source")!=std::string::npos;
            if (!unsafe) throw;
        }
        expect(result!=unsafe);
        if (must_accept) expect(result);
        compare(native,*reference,"pause initialization original PPU parser");
        expect(calls.count==0 && native.hardware_reads==reference->hardware_reads);
        if (!result) { expect(native.controller_reads==0); ++rejected_prefixes; }
        else {
            expect(input.state().player_one_held==native.memory[0x10B] &&
                input.state().player_two_held==native.memory[0x10C] &&
                input.state().player_one_pressed==native.memory[0x10D]); ++frames;
        }
        const auto snapshot=pause.snapshot(); PauseOverlayManager restored; restored.restore(snapshot);
        auto exported=std::make_unique<MemoryBus>(native); restored.export_legacy_state(*exported);
        expect(exported->memory==native.memory); ++snapshots;
    };
    // Every PPUSTATUS byte can be the third upload's outgoing X. The
    // following sound queues must inherit it without normalization.
    for (unsigned status=0;status<256;++status)
    for (const std::uint8_t raw : {0,1,2,3,4,0x80,0x81,0x82,0x83,0x84}) {
        auto bus=fixture(raw); bus->memory[0x2002]=static_cast<std::uint8_t>(status);
        check(*bus,true);
    }
    for (unsigned upload=0;upload<3;++upload)
    for (unsigned control=0;control<256;++control)
    for (const std::uint8_t status : {0,0xA7}) {
        auto bus=fixture(); retarget(*bus,upload,0x6000); bus->memory[0x2002]=status;
        bus->memory[0x6000]=(control&1)!=0 ? 0x3F : 0x20;
        bus->memory[0x6001]=0xFD; bus->memory[0x6002]=static_cast<std::uint8_t>(control);
        const unsigned count=(control&0x3F)!=0 ? control&0x3F : 64;
        const unsigned payload=(control&0x40)!=0 ? 1 : count;
        for (unsigned i=0;i<payload;++i) bus->memory[0x6003+i]=static_cast<std::uint8_t>(i*17+control);
        bus->memory[0x6003+payload]=0xFF;
        check(*bus,true);
    }
    for (unsigned upload=0;upload<3;++upload)
    for (const std::uint16_t source : {0x100,0x1FA,0x1100,0x00FF,0x08FF,0x1FFF,0x2000,0x2002,0x4016,0x5FFF,0xFFFF}) {
        auto bus=fixture(); bus->memory[0x7FF]=0x20; retarget(*bus,upload,source);
        check(*bus);
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {8,0xAA,8}; }
    };
    struct Peripheral final : PausePeripheralSource {
        unsigned samples=0;
        std::uint8_t sample_port_one() override { ++samples; return 4; }
    };
    for (unsigned context=0;context<2;++context)
    for (unsigned upload=0;upload<3;++upload)
    for (const std::uint16_t source : {0x100,0x1FFF,0x2002,0x4016}) {
        auto bus=fixture(); bus->memory[0x7FF]=0x20; retarget(*bus,upload,source);
        const auto before=bus->memory; const auto mapped=bus->mapped;
        SceneController scene; NoGameplayCalls calls; Buttons buttons; Peripheral peripheral;
        auto owner_before=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_before);
        if (context==0) expect(!scene.try_advance_bank_one_pause_interrupt(*bus,calls,&buttons,&peripheral));
        else expect(!scene.try_advance_interrupt(*bus,calls,0xA7,&buttons,&peripheral));
        auto owner_after=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_after);
        expect(bus->memory==before && bus->mapped==mapped && bus->writes.empty() && bus->hardware_reads==0 &&
            bus->controller_reads==0 && buttons.samples==0 && peripheral.samples==0 && calls.count==0 &&
            owner_before->memory==owner_after->memory); ++atomic_rejects;
    }
    for (const std::uint16_t call : {0x83D5,0x8402,0x8407})
    for (unsigned byte=0;byte<3;++byte) {
        auto bus=fixture(); bus->bank_one[call-0x8000+byte]^=1;
        const auto before=bus->memory; SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_interrupt(*bus,calls,0xA7) && bus->memory==before &&
            bus->writes.empty() && bus->hardware_reads==0 && bus->controller_reads==0 && calls.count==0);
        ++atomic_rejects;
    }
    // Initialization-only code changes must not gate save/live/resume.
    for (const std::uint8_t raw : {0,2,3}) {
        auto bus=pause_fixture(seed,raw);
        bus->bank_one[0x3D5]=bus->bank_one[0x402]=bus->bank_one[0x407]=0;
        SceneController scene; compare_pause_interrupt(*bus,scene,"pause unused initialization upload calls"); ++nmis;
    }
    for (unsigned upload=0;upload<3;++upload)
    for (const std::uint8_t status : {0,0x40,0x80,0xFF})
    for (const std::uint8_t control : {0,1,0x40,0x41,0x80,0xFF}) {
        auto bus=fixture(); retarget(*bus,upload,0x6000); bus->memory[0x2002]=status;
        bus->memory[0x6000]=0x3F; bus->memory[0x6001]=0;
        bus->memory[0x6002]=control;
        const unsigned count=(control&0x3F)!=0 ? control&0x3F : 64;
        const unsigned payload=(control&0x40)!=0 ? 1 : count;
        for (unsigned i=0;i<payload;++i) bus->memory[0x6003+i]=static_cast<std::uint8_t>(i*13+7);
        bus->memory[0x6003+payload]=0xFF;
        SceneController scene; compare_interrupt_dispatch(*bus,scene,0xA7,"pause initialization complete NMI drawing"); ++nmis;
        const auto snapshot=scene.snapshot(); SceneController restored; restored.restore(snapshot);
        auto exported=std::make_unique<MemoryBus>(*bus); restored.export_legacy_state(*exported);
        // Export has other scene owners too; check the active pause window.
        for (unsigned i=0x510;i<0x518;++i) expect(exported->memory[i]==bus->memory[i]);
        for (unsigned i=0x550;i<0x558;++i) expect(exported->memory[i]==bus->memory[i]);
        expect(exported->memory[0x500]==bus->memory[0x500]); ++snapshots;
    }
    std::cout<<frames<<" pause initialization ROM frames; "<<rejected_prefixes<<" rejected prefixes; "
        <<snapshots<<" snapshots; "<<atomic_rejects<<" atomic rejects; "<<nmis<<" complete NMIs\n";
}

void check_opening_drawing_results(const MemoryBus& seed) {
    struct UploadCase {
        std::uint8_t frame;
        std::uint16_t word;
        std::uint8_t bank;
        std::uint16_t call_source;
    };
    // Two shared uploads have two enclosing frame paths. Table words are
    // kept separate from the actual call opcode (including copied RAM code).
    constexpr std::array<UploadCase,15> sites{{
        {0x04,0x8AC1,5,0x8ABE}, {0x06,0x9259,5,0x051E},
        {0x11,0x899A,5,0x8997}, {0x19,0x800E,1,0x8FD6},
        {0x25,0x800E,1,0x8FD6}, {0x25,0x90D6,5,0x90D3},
        {0x2D,0x97A9,5,0x97A6}, {0x37,0x94AF,5,0x94AC},
        {0x46,0x94AF,5,0x94AC}, {0x4E,0x9D66,5,0x9D63},
        {0x52,0x9A62,5,0x9A5F}, {0x52,0x9AFB,5,0x8FD6},
        {0x55,0x9DA4,5,0x9DA1}, {0x5B,0x9D28,5,0x9D25},
        {0x5F,0x9DDC,5,0x9DD9}}};
    unsigned frames=0,rejected_prefixes=0,snapshots=0,atomic_rejects=0,nmis=0,programs=0;
    const auto fixture=[&](const UploadCase& site,bool alias=false) {
        auto bus=scene_program_fixture(seed,3);
        bus->mirror_cpu_ram=true; bus->use_controller_samples=true;
        bus->memory[0x600]=0; bus->memory[0x500]=static_cast<std::uint8_t>(site.frame|(alias ? 0x80 : 0));
        bus->memory[0x540]=bus->memory[0x512]=0;
        for (unsigned i=0;i<8;++i) bus->memory[0x51E + i]=bus->bank_five[0xFD6+i];
        return bus;
    };
    const auto retarget=[](MemoryBus& bus,const UploadCase& site,std::uint16_t pointer) {
        auto& bank=site.bank==1 ? bus.bank_one : bus.bank_five;
        bank[site.word-0x8000]=static_cast<std::uint8_t>(pointer);
        bank[site.word-0x8000+1]=static_cast<std::uint8_t>(pointer>>8);
    };
    const auto packet=[](MemoryBus& bus,std::uint8_t control) {
        bus.memory[0x6000]=(control&1)!=0 ? 0x3F : 0x20;
        bus.memory[0x6001]=0xFD; bus.memory[0x6002]=control;
        const unsigned count=(control&0x3F)!=0 ? control&0x3F : 64;
        const unsigned payload=(control&0x40)!=0 ? 1 : count;
        for (unsigned i=0;i<payload;++i) bus.memory[0x6003+i]=static_cast<std::uint8_t>(i*17+control);
        bus.memory[0x6003+payload]=0xFF;
    };
    const auto check=[&](MemoryBus& native,bool must_accept=false) {
        auto reference=std::make_unique<MemoryBus>(native);
        OpeningEngineManager opening; opening.import_legacy_state(native); AudioSequenceManager audio;
        const auto result=opening.advance_state(native,audio);
        bool unsafe=false;
        try { run_rom(*reference,0x804F,nullptr,nullptr,0xA7,nullptr,0,nullptr,true); }
        catch (const std::runtime_error& error) {
            unsafe=std::string(error.what()).find("PPU oracle unsupported data source")!=std::string::npos;
            if (!unsafe) throw;
        }
        expect(result==(unsafe ? OpeningFrameResult::UnsupportedStream : OpeningFrameResult::Complete));
        if (must_accept) expect(result==OpeningFrameResult::Complete);
        compare(native,*reference,"opening checked upload frame "+std::to_string(native.memory[0x500]));
        expect(native.hardware_reads==reference->hardware_reads && native.controller_reads==0);
        if (unsafe) ++rejected_prefixes; else ++frames;
        OpeningEngineManager restored; restored.restore(opening.snapshot());
        auto exported=std::make_unique<MemoryBus>(native), owned=std::make_unique<MemoryBus>(native);
        restored.export_legacy_state(*exported); opening.export_legacy_state(*owned);
        expect(exported->memory==owned->memory);
        for (const unsigned address : {0x500,0x12A,0x50F,0x526,0x528,0x529,0xF8,0xF9,0xFA})
            expect(exported->memory[address]==native.memory[address]);
        for (unsigned i=0x140;i<0x160;++i) expect(exported->memory[i]==native.memory[i]);
        for (unsigned i=0x200;i<0x300;++i) expect(exported->memory[i]==native.memory[i]);
        ++snapshots;
    };
    for (const auto& site : sites)
    for (unsigned status=0;status<256;++status)
    for (const bool alias : {false,true}) {
        auto bus=fixture(site,alias); bus->memory[0x2002]=static_cast<std::uint8_t>(status);
        check(*bus,true);
    }
    for (const auto& site : sites)
    for (unsigned control=0;control<256;++control)
    for (const std::uint8_t status : {0,0xA7}) {
        auto bus=fixture(site); retarget(*bus,site,0x6000); packet(*bus,static_cast<std::uint8_t>(control));
        bus->memory[0x2002]=status; check(*bus,true);
    }
    for (const auto& site : sites)
    for (const std::uint16_t source : {0x100,0x1FA,0x1100,0x00FF,0x08FF,0x1FFF,0x2000,0x2002,0x4016,0x5FFF,0xFFFF}) {
        auto bus=fixture(site); bus->memory[0x7FF]=0x20; retarget(*bus,site,source); check(*bus);
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {8,0xAA,8}; }
    };
    struct Calls final : OpeningCall {
        unsigned count=0;
        void call(BootBus&,std::uint16_t) override { ++count; }
    };
    const auto reject=[&](MemoryBus& bus,unsigned context) {
        const auto before=bus.memory; const auto mapped=bus.mapped;
        SceneController scene; Calls calls; NoGameplayCalls gameplay; Buttons buttons;
        auto owner_before=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_before);
        if (context==0) expect(!scene.try_advance_bank_five_interrupt(bus,calls,0xA7,&buttons));
        else expect(!scene.try_advance_interrupt(bus,gameplay,0xA7,&buttons));
        auto owner_after=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_after);
        expect(bus.memory==before && bus.mapped==mapped && bus.writes.empty() && bus.hardware_reads==0 &&
            bus.controller_reads==0 && buttons.samples==0 && calls.count==0 && gameplay.count==0 &&
            owner_before->memory==owner_after->memory); ++atomic_rejects;
    };
    for (const auto& site : sites)
    for (const std::uint16_t source : {0x100,0x1FFF,0x2002,0x4016})
    for (unsigned context=0;context<3;++context) {
        auto bus=fixture(site); bus->memory[0x7FF]=0x20; retarget(*bus,site,source);
        if (context>=2) bus->memory[0x600]=0x60;
        reject(*bus,context);
    }
    // The copied program returns before the enclosing opening frame runs.
    // Unexecuted opening streams must not block this narrower native entry.
    for (const auto& site : sites) {
        auto bus=fixture(site); bus->memory[0x600]=0x60; retarget(*bus,site,0x100);
        SceneController scene; compare_scene_program(*bus,scene,0xA7,"copied program ignores later opening upload");
        ++programs;
    }
    for (const auto& site : sites)
    for (unsigned byte=0;byte<3;++byte) {
        auto bus=fixture(site);
        if (site.call_source<0x8000) bus->memory[site.call_source+byte]^=1;
        else bus->bank_five[site.call_source-0x8000+byte]^=1;
        reject(*bus,0);
    }
    // A terminated tableau does not execute either of its upload calls.
    {
        auto bus=fixture(sites[10]); bus->bank_five[0x1CB8]=0x80;
        bus->bank_five[0x1A5F]=0; bus->bank_five[0xFD6]=0; check(*bus,true);
    }
    for (const auto& site : sites)
    for (const std::uint8_t status : {0,0x40,0x80,0xFF})
    for (const std::uint8_t mode : {0,0x60}) {
        auto bus=fixture(site); retarget(*bus,site,0x6000); packet(*bus,0xC1);
        bus->memory[0x2002]=status; bus->memory[0x600]=mode;
        SceneController scene; compare_interrupt_dispatch(*bus,scene,0xA7,"opening upload complete interrupt");
        ++nmis;
    }
    std::cout<<frames<<" opening upload ROM frames; "<<rejected_prefixes<<" rejected prefixes; "
        <<snapshots<<" snapshots; "<<atomic_rejects<<" atomic rejects; "<<nmis<<" complete NMIs; "
        <<programs<<" copied programs\n";
}

void check_maze_drawing_results(const MemoryBus& seed) {
    enum class Draw { Icons,Overlay,Interaction,Decoration,Edge,Common,InteractionView,Request,Object };
    struct Case { Draw operation; std::uint16_t entry,word; std::uint8_t bank,variant; };
    const std::array<Case,22> sites{{
        {Draw::Icons,0x9F94,0x9077,4,0},
        {Draw::Overlay,0xA01B,0xA04D,4,0}, {Draw::Overlay,0xA01B,0xA068,4,1},
        {Draw::Overlay,0xA01B,0xA083,4,2}, {Draw::Overlay,0xA01B,0xA09E,4,3},
        {Draw::Interaction,0xA114,0xA117,4,0}, {Draw::Interaction,0xA144,0xA147,4,1},
        {Draw::Decoration,0x9A2C,0x9A2F,4,0},
        {Draw::Edge,0x9F2F,0x9F42,4,0}, {Draw::Edge,0x9F2F,0x9F53,4,1},
        {Draw::Edge,0x9F2F,0x9F68,4,2}, {Draw::Edge,0x9F2F,0x9F79,4,3},
        {Draw::Common,0x9F7C,0xBD83,5,0}, {Draw::Common,0x9F7C,0xBD8F,5,0},
        {Draw::Common,0x9F7C,0xBD95,5,2},
        {Draw::InteractionView,0xA15F,0xBF2D,5,1}, {Draw::InteractionView,0xA15F,0xBF2D,5,2},
        {Draw::Request,0x9049,0x9077,4,1}, {Draw::Request,0x9049,0x907D,4,3},
        {Draw::Request,0x9049,0x0523,0,4}, {Draw::Request,0x9049,0x90AD,4,5},
        {Draw::Object,0xB474,0xAD36,4,0}}};
    unsigned frames=0,prefixes=0,atomic_helpers=0,snapshots=0,nmis=0,rejects=0,strips=0;
    const auto fixture=[&](const Case& site) {
        auto bus=interrupt_fixture(seed,4); bus->mapped=4; bus->mirror_cpu_ram=true;
        bus->use_controller_samples=true;
        for (unsigned i=0;i<6;++i) bus->memory[0x520+i]=bus->bank_four[0x1074+i];
        bus->memory[0x526]=0x3F; bus->memory[0x527]=0; bus->memory[0x528]=0x20;
        for (unsigned i=0;i<32;++i) bus->memory[0x529+i]=0x0F;
        bus->memory[0x549]=0xFF;
        bus->memory[0x54A]=0x20; bus->memory[0x54C]=1;
        bus->memory[0x54D]=0x44; bus->memory[0x54E]=0xFF; bus->memory[0x54F]=1;
        if (site.operation==Draw::Icons) bus->memory[0x51F]=3;
        if (site.operation==Draw::Overlay) {
            constexpr std::array<unsigned,4> gates{{0x50C,0x50B,0x50A,0x508}};
            bus->memory[gates[site.variant]]=1;
        }
        if (site.operation==Draw::Edge) {
            constexpr std::array<unsigned,4> fields{{0xA0,0xA4,0xA1,0xA5}};
            bus->memory[fields[site.variant]]=1;
        }
        if (site.operation==Draw::Common) bus->memory[0x51A]=site.variant;
        if (site.operation==Draw::InteractionView) bus->memory[0x81]=site.variant;
        if (site.operation==Draw::Request) bus->memory[0x502]=site.variant;
        if (site.operation==Draw::Object) {
            bus->memory[0x301]=1; bus->memory[0x310]=0x26; bus->memory[0x318]=3;
        }
        return bus;
    };
    const auto retarget=[](MemoryBus& bus,const Case& site,std::uint16_t pointer) {
        if (site.operation==Draw::Overlay) {
            bus.bank_four[site.word-0x8000+1]=static_cast<std::uint8_t>(pointer);
            bus.bank_four[site.word-0x8000+6]=static_cast<std::uint8_t>(pointer>>8);
        } else if (site.bank==0) {
            bus.memory[site.word]=static_cast<std::uint8_t>(pointer);
            bus.memory[site.word+1]=static_cast<std::uint8_t>(pointer>>8);
        } else {
            auto& bank=site.bank==5 ? bus.bank_five : bus.bank_four;
            bank[site.word-0x8000]=static_cast<std::uint8_t>(pointer);
            bank[site.word-0x8000+1]=static_cast<std::uint8_t>(pointer>>8);
        }
    };
    const auto packet=[](MemoryBus& bus,std::uint8_t control) {
        bus.memory[0x6400]=(control&1)!=0 ? 0x3F : 0x20;
        bus.memory[0x6401]=0xFD; bus.memory[0x6402]=control;
        const unsigned count=(control&0x3F)!=0 ? control&0x3F : 64;
        const unsigned payload=(control&0x40)!=0 ? 1 : count;
        for (unsigned i=0;i<payload;++i) bus.memory[0x6403+i]=static_cast<std::uint8_t>(i*17+control);
        bus.memory[0x6403+payload]=0xFF;
    };
    const auto execute=[](MazeRoomManager& maze,MemoryBus& bus,const Case& site) {
        switch (site.operation) {
        case Draw::Icons: return maze.draw_grenade_charge_icons(bus);
        case Draw::Overlay: return maze.upload_view_overlays(bus);
        case Draw::Interaction: return maze.show_interaction_graphic(bus,site.variant!=0);
        case Draw::Decoration: return maze.upload_view_decoration_stream(bus);
        case Draw::Edge: return maze.upload_view_edge_details(bus);
        case Draw::Common: return maze.upload_view_common_graphics(bus);
        case Draw::InteractionView: return maze.upload_view_interaction_graphics(bus);
        case Draw::Request: return maze.advance_drawing_request(bus,PpuStreamSourcePolicy::RejectStackRam);
        case Draw::Object: {
            AudioSequenceManager audio; SpriteMotionManager sprites; GameplayVitalsManager vitals;
            sprites.import_legacy_state(bus); vitals.import_legacy_state(bus);
            return maze.advance_objects(bus,audio,sprites,vitals,0,0);
        }
        }
        throw std::runtime_error("unclassified maze drawing test");
    };
    const auto check=[&](MemoryBus& native,const Case& site,bool must_accept=false) {
        auto reference=std::make_unique<MemoryBus>(native); const auto before=native.memory;
        MazeRoomManager maze; maze.import_legacy_state(native);
        const auto result=execute(maze,native,site);
        bool unsafe=false;
        try { run_rom(*reference,site.entry,nullptr,nullptr,0xA7); }
        catch (const std::runtime_error& error) {
            unsafe=std::string(error.what()).find("PPU oracle unsupported data source")!=std::string::npos;
            if (!unsafe) throw;
        }
        if (result==unsafe) throw std::runtime_error("maze upload result mismatch word/operation/variant/status: "+
            std::to_string(site.word)+"/"+std::to_string(static_cast<unsigned>(site.operation))+"/"+
            std::to_string(site.variant)+"/"+std::to_string(native.memory[0x2002]));
        if (must_accept && !result) throw std::runtime_error("maze positive source rejected word/operation/variant/status: "+
            std::to_string(site.word)+"/"+std::to_string(static_cast<unsigned>(site.operation))+"/"+
            std::to_string(site.variant)+"/"+std::to_string(native.memory[0x2002]));
        if (!result && (site.operation==Draw::Request || site.operation==Draw::Object)) {
            expect(native.memory==before && native.writes.empty() && native.hardware_reads==0);
            ++atomic_helpers;
        } else {
            compare(native,*reference,"maze checked upload "+std::to_string(site.word));
            expect(native.hardware_reads==reference->hardware_reads);
            if (result) ++frames; else ++prefixes;
        }
        expect(native.controller_reads==0);
        MazeRoomManager restored; restored.restore(maze.state());
        auto exported=std::make_unique<MemoryBus>(native), owned=std::make_unique<MemoryBus>(native);
        maze.export_legacy_state(*owned); restored.export_legacy_state(*exported);
        expect(owned->memory==exported->memory);
        for (const unsigned a : {0x500,0x501,0x502,0x51F,0x301})
            expect(exported->memory[a]==native.memory[a]);
        for (unsigned a=0x54A;a<0x58E;++a) expect(exported->memory[a]==native.memory[a]);
        ++snapshots;
    };
    for (const auto& site : sites)
    for (unsigned status=0;status<256;++status) {
        auto bus=fixture(site); bus->memory[0x2002]=static_cast<std::uint8_t>(status);
        check(*bus,site,true);
    }
    for (const auto& site : sites)
    for (unsigned control=0;control<256;++control)
    for (const std::uint8_t status : {0,0xA7}) {
        auto bus=fixture(site); retarget(*bus,site,0x6400); packet(*bus,static_cast<std::uint8_t>(control));
        bus->memory[0x2002]=status; check(*bus,site,true);
    }
    for (const auto& site : sites)
    for (const std::uint16_t source : {0x100,0x1FA,0x1100,0x00FF,0x08FF,0x1FFF,0x2000,0x2002,0x4016,0x5FFF,0xFFFF}) {
        auto bus=fixture(site); bus->memory[0x7FF]=0x20; retarget(*bus,site,source); check(*bus,site);
    }
    // $9006 has a fixed readback-buffer layout: compare all status bytes
    // and four tile values through all sixteen original upload iterations.
    for (unsigned status=0;status<256;++status)
    for (const std::uint8_t tile : {0,0x20,0x80,0xFF}) {
        auto bus=fixture(sites[0]); bus->memory[0x2002]=static_cast<std::uint8_t>(status);
        bus->memory[0x2007]=tile; auto reference=std::make_unique<MemoryBus>(*bus);
        MazeRoomManager maze; maze.import_legacy_state(*bus); expect(maze.copy_view_nametable_strips(*bus));
        run_rom(*reference,0x9006,nullptr,nullptr,0xA7); compare(*bus,*reference,"maze sixteen readback strips");
        expect(bus->hardware_reads==reference->hardware_reads && maze.state().view_audio_cpu_x==status);
        ++strips;
    }
    // A repeated readback packet can reinterpret sampled tiles as headers
    // and reach $0900, the first stack mirror after the work buffer. Unknown
    // tiles must reject before sampling; stable terminating tiles may run.
    {
        const Case readback{Draw::Request,0x9049,0x9077,4,2};
        auto bus=fixture(readback); bus->memory[0x54C]=0x42; bus->memory[0x2007]=0;
        check(*bus,readback);
        auto base=fixture(readback); base->memory[0x54C]=0x42;
        auto native=std::make_unique<ReadbackMemoryBus>(*base); native->vram.fill(0x80);
        auto reference=std::make_unique<ReadbackMemoryBus>(*native);
        MazeRoomManager maze; maze.import_legacy_state(*native);
        expect(maze.advance_drawing_request(*native,PpuStreamSourcePolicy::RejectStackRam));
        run_rom(*reference,0x9049,nullptr,nullptr,0xA7);
        compare(*native,*reference,"maze known terminating readback tiles");
        expect(native->vram==reference->vram && native->ppu_buffer==reference->ppu_buffer &&
            native->ppu_address==reference->ppu_address && native->high_next==reference->high_next &&
            native->hardware_reads==reference->hardware_reads); ++frames;
    }
    struct Buttons final : InputSource {
        unsigned samples=0;
        InputFrame sample() override { ++samples; return {8,0xAA,8}; }
    };
    for (const auto& site : sites) {
        if (site.operation!=Draw::Common && site.operation!=Draw::InteractionView &&
            site.operation!=Draw::Request && site.operation!=Draw::Object) continue;
        const auto full_fixture=[&] {
            auto bus=fixture(site);
            bus->memory[0x500]=site.operation==Draw::Common ? 0x0D :
                site.operation==Draw::InteractionView ? 0x14 : 6;
            return bus;
        };
        for (const std::uint8_t status : {0,0x40,0x80,0xFF}) {
            auto bus=full_fixture(); bus->memory[0x2002]=status;
            SceneController scene; compare_interrupt_dispatch(*bus,scene,0x40,"maze upload complete NMI"); ++nmis;
        }
        for (const std::uint16_t source : {0x100,0x1FFF,0x2002,0x4016})
        for (const bool direct : {false,true}) {
            auto bus=full_fixture(); bus->memory[0x7FF]=0x20; retarget(*bus,site,source);
            const auto before=bus->memory; SceneController scene; NoGameplayCalls calls; Buttons buttons;
            auto owner_before=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_before);
            if (direct) expect(!scene.try_advance_bank_four_maze_interrupt(*bus,calls,&buttons));
            else expect(!scene.try_advance_interrupt(*bus,calls,0x40,&buttons));
            auto owner_after=std::make_unique<MemoryBus>(); scene.export_legacy_state(*owner_after);
            expect(bus->memory==before && bus->mapped==4 && bus->writes.empty() && bus->hardware_reads==0 &&
                bus->controller_reads==0 && buttons.samples==0 && calls.count==0 &&
                owner_before->memory==owner_after->memory); ++rejects;
        }
        for (unsigned byte=0;byte<3;++byte) {
            auto bus=full_fixture();
            const auto call=static_cast<std::uint16_t>(site.word-3);
            if (site.bank==0) bus->memory[call+byte]^=1;
            else if (site.bank==5) bus->bank_five[call-0x8000+byte]^=1;
            else bus->bank_four[call-0x8000+byte]^=1;
            const auto before=bus->memory; SceneController scene; NoGameplayCalls calls; Buttons buttons;
            expect(!scene.try_advance_interrupt(*bus,calls,0x40,&buttons));
            expect(bus->memory==before && bus->mapped==4 && bus->writes.empty() &&
                bus->hardware_reads==0 && bus->controller_reads==0 && buttons.samples==0 && calls.count==0);
            ++rejects;
        }
    }
    // No enabled overlay/icon/edge/interaction path executes a C100 call.
    for (const auto kind : {Draw::Icons,Draw::Overlay,Draw::Edge,Draw::InteractionView}) {
        Case idle{kind,kind==Draw::Icons ? std::uint16_t{0x9F94} : kind==Draw::Overlay ?
            std::uint16_t{0xA01B} : kind==Draw::Edge ? std::uint16_t{0x9F2F} : std::uint16_t{0xA15F},0,4,0};
        auto bus=interrupt_fixture(seed,4); bus->mapped=4; bus->mirror_cpu_ram=true;
        bus->bank_four[0x1074]=0;
        for (const unsigned call : {0x1F3F,0x1F50,0x1F65,0x1F76}) bus->bank_four[call]=0;
        bus->bank_five[0x3F2A]=0; bus->memory[0x520]=0;
        check(*bus,idle,true);
    }
    std::cout<<frames<<" maze upload ROM frames; "<<prefixes<<" rejected prefixes; "
        <<atomic_helpers<<" atomic helper rejects; "<<snapshots<<" snapshots; "<<strips<<" sixteen-strip copies; "
        <<rejects<<" complete-entry rejects; "<<nmis<<" complete NMIs\n";
}

// Test-only settled register adapter. Production video storage is supplied
// by NativePpuMemory; this adapter deliberately owns no renderer or clock.
class PpuMemoryDevices final : public NativeBusDevices {
public:
    NativePpuMemory video;
    NativePpuRegisters registers;
    unsigned reads=0;
    std::vector<std::pair<std::uint16_t,std::uint8_t>> writes;
    std::uint8_t read_io(NativeMemoryBus& bus,std::uint16_t cpu,std::uint8_t) override {
        const auto reg=NativePpuRegisters::decode(cpu); expect(reg.has_value()); ++reads;
        return registers.read_settled(bus,video,*reg,NativePpuAccess::blanking()).value;
    }
    void write_io(NativeMemoryBus& bus,NativeIoWrite write) override {
        const auto cpu=write.address; const auto value=write.value;
        const auto reg=NativePpuRegisters::decode(cpu); expect(reg.has_value());
        writes.emplace_back(cpu,value);
        registers.write_settled(bus,video,*reg,value,NativePpuAccess::blanking());
    }
    std::optional<std::uint8_t> peek_ppu_memory(const NativeMemoryBus& bus,std::uint16_t at) const override {
        return video.read(bus,at);
    }
    void wait_for_vblank(NativeMemoryBus&) override { throw std::runtime_error("PPU-memory test has no clock"); }
    void wait_for_sprite_zero_hit(NativeMemoryBus&) override { throw std::runtime_error("PPU-memory test has no sprite evaluation"); }
    void elapse_cpu_cycles(NativeMemoryBus&,std::uint16_t) override { throw std::runtime_error("PPU-memory test has no scheduler"); }
};

std::shared_ptr<const NativeCartridgeImage> ppu_test_image(const char* path,
    std::shared_ptr<CapturedPpuBus<MemoryBus>::Chr>& chr) {
    std::ifstream input(path,std::ios::binary); std::array<std::uint8_t,16> header{};
    input.read(reinterpret_cast<char*>(header.data()),header.size());
    expect(input && header[0]=='N' && header[1]=='E' && header[2]=='S' && header[3]==0x1A &&
        header[4]==8 && header[5]==16 && (header[6]&4)==0);
    std::vector<std::uint8_t> program(131072),characters(131072);
    input.read(reinterpret_cast<char*>(program.data()),program.size());
    input.read(reinterpret_cast<char*>(characters.data()),characters.size()); expect(bool(input));
    chr=std::make_shared<CapturedPpuBus<MemoryBus>::Chr>();
    std::copy(characters.begin(),characters.end(),chr->begin());
    return std::make_shared<const NativeCartridgeImage>(std::move(program),std::move(characters));
}

void check_native_ppu_memory(const MemoryBus& seed,const char* rom_path) {
    std::shared_ptr<CapturedPpuBus<MemoryBus>::Chr> chr;
    auto image=ppu_test_image(rom_path,chr);
    PpuMemoryDevices devices; NativeMemoryBus bus(image,devices);
    unsigned chr_reads=0,nametable_accesses=0,palette_accesses=0,oam_accesses=0,restores=0,packets=0;
    for (const std::uint8_t size : {0,0x10})
    for (unsigned bank=0;bank<32;++bank) {
        auto memory=bus.snapshot(); memory.mapper.control=static_cast<std::uint8_t>(0x0C|size);
        memory.mapper.chr_zero=static_cast<std::uint8_t>(bank); memory.mapper.chr_one=static_cast<std::uint8_t>(31-bank);
        expect(bus.restore(memory));
        for (unsigned address=0;address<8192;++address) {
            const unsigned slot=address/4096;
            const unsigned selected=size!=0 ? (slot==0 ? bank : 31-bank) : (bank/2)*2+slot;
            const auto expected=(*chr)[selected*4096+address%4096];
            expect(devices.video.read(bus,static_cast<std::uint16_t>(address))==expected);
            devices.video.write(bus,static_cast<std::uint16_t>(address),static_cast<std::uint8_t>(expected^0xFF));
            expect(devices.video.read(bus,static_cast<std::uint16_t>(address))==expected); ++chr_reads;
        }
    }
    constexpr unsigned maps[4][4]={{0,0,0,0},{1,1,1,1},{0,1,0,1},{0,0,1,1}};
    for (unsigned mirror=0;mirror<4;++mirror) {
        auto memory=bus.snapshot(); memory.mapper.control=static_cast<std::uint8_t>(0x1C|mirror);
        expect(bus.restore(memory));
        std::array<std::uint8_t,2048> expected{};
        expect(devices.video.restore({}));
        for (unsigned address=0x2000;address<0x3F00;++address) {
            const auto value=static_cast<std::uint8_t>(address*13+mirror);
            const unsigned offset=maps[mirror][((address-0x2000)%4096)/1024]*1024+address%1024;
            devices.video.write(bus,static_cast<std::uint16_t>(address),value); expected[offset]=value;
            expect(devices.video.state().nametables==expected); ++nametable_accesses;
        }
        for (unsigned address=0;address<65536;++address) {
            const auto external=address%16384;
            if (external<0x2000 || external>=0x3F00) continue;
            const unsigned offset=maps[mirror][((external-0x2000)%4096)/1024]*1024+external%1024;
            expect(devices.video.read(bus,static_cast<std::uint16_t>(address))==expected[offset]); ++nametable_accesses;
        }
    }
    auto retained=devices.video.snapshot();
    for (const unsigned alias : {16,20,24,28}) retained.palette[alias]=static_cast<std::uint8_t>(alias+7);
    expect(devices.video.restore(retained));
    for (unsigned address=0x3F00;address<0x4000;++address)
    for (unsigned value=0;value<256;++value) {
        unsigned selected=address%32;
        switch (selected) { case 16:selected=0;break; case 20:selected=4;break;
            case 24:selected=8;break; case 28:selected=12;break; default:break; }
        devices.video.write(bus,static_cast<std::uint16_t>(address),static_cast<std::uint8_t>(value));
        expect(devices.video.state().palette[selected]==(value%64));
        for (const unsigned high : {0u,0x4000u,0x8000u,0xC000u})
            expect(devices.video.read(bus,static_cast<std::uint16_t>(address+high))==(value%64));
        for (const unsigned alias : {16,20,24,28}) expect(devices.video.state().palette[alias]==retained.palette[alias]);
        ++palette_accesses;
    }
    for (unsigned address=0;address<256;++address)
    for (unsigned value=0;value<256;++value) {
        devices.video.write_oam(static_cast<std::uint8_t>(address),static_cast<std::uint8_t>(value));
        const unsigned expected=address%4==2 ? value&0xE3 : value;
        expect(devices.video.read_oam(static_cast<std::uint8_t>(address))==expected); ++oam_accesses;
    }
    const auto saved=devices.video.snapshot(); const auto cpu_before=bus.snapshot();
    for (unsigned address=0;address<65536;++address) devices.video.read(bus,static_cast<std::uint16_t>(address));
    expect(bus.state().open_bus==cpu_before.open_bus && bus.state().cpu_ram==cpu_before.cpu_ram &&
        bus.state().cartridge_ram==cpu_before.cartridge_ram && devices.reads==0 && devices.writes.empty());
    for (unsigned invalid=0;invalid<3;++invalid) {
        auto rejected=saved;
        if (invalid<2) rejected.palette[invalid==0 ? 0 : 16]=0x40;
        else rejected.oam[2]=0x1C;
        expect(!devices.video.restore(rejected) && devices.video.state().nametables==saved.nametables &&
            devices.video.state().palette==saved.palette && devices.video.state().oam==saved.oam); ++restores;
    }
    NativePpuMemory restored; expect(restored.restore(saved));
    expect(restored.state().nametables==saved.nametables && restored.state().palette==saved.palette &&
        restored.state().oam==saved.oam); ++restores;
    // Real native CPU-bus/mapper/PPU-storage path, with controlled settled
    // register latches. The reference executes the original C100/C170 code.
    for (unsigned mirror=0;mirror<4;++mirror)
    for (unsigned control=0;control<256;++control)
    for (const std::uint16_t source : {0x06FC,0x6000}) {
        PpuMemoryDevices native; NativeMemoryBus cpu(image,native);
        auto reference=std::make_unique<CapturedPpuBus<MemoryBus>>(seed,chr);
        auto machine=cpu.snapshot(); machine.mapper.control=static_cast<std::uint8_t>(0x1C|mirror);
        machine.mapper.chr_zero=7; machine.mapper.chr_one=12; expect(cpu.restore(machine));
        reference->mapper={{static_cast<std::uint8_t>(0x1C|mirror),7,12,0}};
        NativePpuRegisterState initial; initial.status=0xE0; initial.io_latch=0x17; initial.control=0xB0;
        expect(native.registers.restore(initial));
        reference->status=0xE0; reference->io_latch=0x17; reference->control=0xB0;
        expect(native.video.restore(saved)); reference->ciram=saved.nametables;
        reference->palette=saved.palette; reference->oam=saved.oam;
        const auto store=[&](std::uint16_t at,std::uint8_t value) { cpu.write(at,value); reference->memory[at]=value; };
        store(0xFF,0xB0); store(0x500,static_cast<std::uint8_t>(source)); store(0x501,static_cast<std::uint8_t>(source>>8));
        store(source,(control&1)!=0 ? 0x3F : 0x20); store(source+1,0xFD); store(source+2,static_cast<std::uint8_t>(control));
        const unsigned count=(control&63)!=0 ? control&63 : 64;
        const unsigned payload=(control&64)!=0 ? 1 : count;
        for (unsigned i=0;i<payload;++i) store(static_cast<std::uint16_t>(source+3+i),static_cast<std::uint8_t>(i*17+control));
        store(static_cast<std::uint16_t>(source+3+payload),0xFF);
        PpuCommandStreamParser parser; expect(parser.upload_unchecked(cpu,0x500,PpuStreamSourcePolicy::RejectStackRam));
        const auto expected_x=golgo13::test::run_original_ppu(*reference,0x500,0xC100,true);
        expect(native.video.state().nametables==reference->ciram && native.video.state().palette==reference->palette &&
            native.video.state().oam==reference->oam && parser.state().cpu_x==expected_x);
        expect(std::equal(cpu.state().cpu_ram.begin(),cpu.state().cpu_ram.end(),reference->memory.begin()) &&
            std::equal(cpu.state().cartridge_ram.begin(),cpu.state().cartridge_ram.end(),reference->memory.begin()+0x6000));
        std::vector<std::pair<std::uint16_t,std::uint8_t>> expected_writes;
        for (const auto& write : reference->writes) if (write.first>=0x2000 && write.first<0x4000) expected_writes.push_back(write);
        expect(native.writes==expected_writes && native.reads==reference->hardware_reads &&
            native.registers.state().address==reference->address && native.registers.state().temporary_address==reference->temporary_address &&
            native.registers.state().second_write==reference->second_write && native.registers.state().io_latch==reference->io_latch &&
            native.registers.state().control==reference->control && native.registers.state().status==reference->status);
        ++packets;
    }
    std::cout<<chr_reads<<" CHR reads/ignored writes; "<<nametable_accesses<<" CIRAM accesses; "
        <<palette_accesses<<" palette cases; "<<oam_accesses<<" OAM cases; "<<restores<<" restore checks; "
        <<packets<<" original PPU transfers through native video memory\n";
}

void set_reference_registers(CapturedPpuBus<MemoryBus>& reference,const NativePpuRegisterState& state) {
    reference.control=state.control; reference.mask=state.mask; reference.status=state.status;
    reference.oam_address=state.oam_address; reference.address=state.address;
    reference.temporary_address=state.temporary_address; reference.fine_x=state.fine_x;
    reference.read_buffer=state.read_buffer; reference.io_latch=state.io_latch; reference.second_write=state.second_write;
}

void compare_ppu_registers(const NativePpuRegisters& native,const CapturedPpuBus<MemoryBus>& reference) {
    const auto& state=native.state();
    expect(state.control==reference.control && state.mask==reference.mask && state.status==reference.status &&
        state.oam_address==reference.oam_address && state.address==reference.address &&
        state.temporary_address==reference.temporary_address && state.fine_x==reference.fine_x &&
        state.read_buffer==reference.read_buffer && state.io_latch==reference.io_latch && state.second_write==reference.second_write);
}

void check_native_ppu_registers(const MemoryBus& seed,const char* rom_path) {
    std::shared_ptr<CapturedPpuBus<MemoryBus>::Chr> chr; auto image=ppu_test_image(rom_path,chr);
    PpuMemoryDevices native; NativeMemoryBus cpu(image,native);
    auto reference=std::make_unique<CapturedPpuBus<MemoryBus>>(seed,chr);
    auto machine=cpu.snapshot(); machine.mapper.control=0x1F; machine.mapper.chr_zero=7;
    machine.mapper.chr_one=12; expect(cpu.restore(machine)); reference->mapper={{0x1F,7,12,0}};
    NativePpuMemoryState video;
    for (unsigned i=0;i<video.nametables.size();++i) video.nametables[i]=static_cast<std::uint8_t>(i*17+(i>>8));
    for (unsigned i=0;i<video.palette.size();++i) video.palette[i]=static_cast<std::uint8_t>(i*7%64);
    for (unsigned i=0;i<video.oam.size();++i) video.oam[i]=static_cast<std::uint8_t>(i%4==2 ? (i*13)&0xE3 : i*13);
    expect(native.video.restore(video)); reference->ciram=video.nametables; reference->palette=video.palette; reference->oam=video.oam;
    unsigned decoded=0,rom_scroll=0,mixed=0,reads=0,data_writes=0,scroll_steps=0,oam=0,flags=0,decays=0,snapshots=0,rejected=0;
    const auto blank=NativePpuAccess::blanking();
    for (unsigned address=0;address<65536;++address) {
        const auto reg=NativePpuRegisters::decode(static_cast<std::uint16_t>(address));
        expect(reg.has_value()==(address>=0x2000 && address<0x4000));
        if (reg) expect(static_cast<unsigned>(*reg)==address%8); ++decoded;
    }
    // Fixed C196 executes the original status/scroll/control instructions.
    for (unsigned horizontal=0;horizontal<256;++horizontal)
    for (unsigned vertical=0;vertical<256;++vertical) {
        NativePpuRegisterState state; state.status=0xE0; state.io_latch=0x17;
        state.address=0x7FFF; state.temporary_address=0x7FFF; state.second_write=true;
        expect(native.registers.restore(state)); set_reference_registers(*reference,state);
        native.writes.clear(); native.reads=0; reference->writes.clear(); reference->hardware_reads=0;
        const auto store=[&](std::uint16_t at,std::uint8_t value) { cpu.write(at,value); reference->memory[at]=value; };
        store(0xFD,static_cast<std::uint8_t>(horizontal)); store(0xFC,static_cast<std::uint8_t>(vertical));
        store(0xFF,static_cast<std::uint8_t>(horizontal^vertical));
        restore_ppu_scroll(cpu); run_rom(*reference,0xC196);
        compare_ppu_registers(native.registers,*reference);
        std::vector<std::pair<std::uint16_t,std::uint8_t>> expected;
        for (const auto& write:reference->writes) if (write.first>=0x2000 && write.first<0x4000) expected.push_back(write);
        expect(native.writes==expected && native.reads==reference->hardware_reads); ++rom_scroll;
    }
    for (unsigned first=0;first<256;++first)
    for (unsigned second=0;second<256;++second)
    for (const bool toggle : {false,true})
    for (const bool reverse : {false,true}) {
        NativePpuRegisterState state; state.address=0x1234; state.temporary_address=0x7FFF; state.second_write=toggle;
        expect(native.registers.restore(state)); set_reference_registers(*reference,state);
        const auto a=reverse ? NativePpuRegister::Address : NativePpuRegister::Scroll;
        const auto b=reverse ? NativePpuRegister::Scroll : NativePpuRegister::Address;
        native.registers.write_settled(cpu,native.video,a,static_cast<std::uint8_t>(first),blank);
        reference->write(static_cast<std::uint16_t>(0x2000+static_cast<unsigned>(a)),static_cast<std::uint8_t>(first));
        const auto partial=native.registers.snapshot();
        native.registers.write_settled(cpu,native.video,b,static_cast<std::uint8_t>(second),blank);
        reference->write(static_cast<std::uint16_t>(0x2000+static_cast<unsigned>(b)),static_cast<std::uint8_t>(second));
        compare_ppu_registers(native.registers,*reference);
        if (first%32==0 && second%32==0) {
            NativePpuRegisters restored; expect(restored.restore(partial));
            restored.write_settled(cpu,native.video,b,static_cast<std::uint8_t>(second),blank);
            compare_ppu_registers(restored,*reference); ++snapshots;
        }
        ++mixed;
    }
    reference->writes.clear();
    for (unsigned address=0;address<32768;++address)
    for (const std::uint8_t increment : {0,4})
    for (const std::uint8_t grayscale : {0,1})
    for (const std::uint8_t upper : {0,0x40,0x80,0xC0}) {
        NativePpuRegisterState state; state.address=static_cast<std::uint16_t>(address);
        state.control=increment; state.mask=grayscale; state.read_buffer=static_cast<std::uint8_t>(address*13);
        state.io_latch=static_cast<std::uint8_t>(upper|(address&31)); state.second_write=(address&1)!=0;
        expect(native.registers.restore(state)); set_reference_registers(*reference,state);
        const auto result=native.registers.read_settled(cpu,native.video,NativePpuRegister::Data,blank);
        expect(result.value==reference->read(0x2007) && result.refreshed_bits==0xFF);
        compare_ppu_registers(native.registers,*reference); ++reads;
    }
    for (unsigned address=0;address<32768;++address)
    for (const std::uint8_t increment : {0,4}) {
        NativePpuRegisterState state; state.address=static_cast<std::uint16_t>(address); state.control=increment;
        expect(native.registers.restore(state)); set_reference_registers(*reference,state);
        const auto value=static_cast<std::uint8_t>(address*37+(address>>8));
        native.registers.write_settled(cpu,native.video,NativePpuRegister::Data,value,blank); reference->write(0x2007,value);
        compare_ppu_registers(native.registers,*reference);
        expect(native.video.read(cpu,static_cast<std::uint16_t>(address))==reference->peek_ppu_memory(static_cast<std::uint16_t>(address)).value());
        ++data_writes;
    }
    expect(native.video.state().nametables==reference->ciram && native.video.state().palette==reference->palette &&
        native.video.state().oam==reference->oam);
    // Scroll truth is expressed as coarse/fine coordinates rather than
    // reusing the implementation's register masks.
    const auto scroll_address=[](unsigned original,bool x,bool y) {
        unsigned column=original%32,row=(original/32)%32,nt_x=(original/1024)%2,nt_y=(original/2048)%2,fine=(original/4096)%8;
        if (x && ++column==32) { column=0; nt_x^=1; }
        if (y && ++fine==8) { fine=0; if (row==29) { row=0; nt_y^=1; }
            else if (row==31) row=0; else ++row; }
        return static_cast<std::uint16_t>(column+32*row+1024*nt_x+2048*nt_y+4096*fine);
    };
    for (unsigned address=0;address<32768;++address) {
        NativePpuRegisterState state; state.address=static_cast<std::uint16_t>(address);
        state.temporary_address=static_cast<std::uint16_t>(address^0x7FFF);
        expect(native.registers.restore(state)); native.registers.increment_horizontal();
        expect(native.registers.state().address==scroll_address(address,true,false));
        expect(native.registers.restore(state)); native.registers.increment_vertical();
        expect(native.registers.state().address==scroll_address(address,false,true));
        expect(native.registers.restore(state)); native.registers.reload_horizontal();
        const unsigned expected=(address/32%32)*32+(address/2048%2)*2048+(address/4096%8)*4096+
            (state.temporary_address%32)+(state.temporary_address/1024%2)*1024;
        expect(native.registers.state().address==expected); native.registers.reload_vertical();
        expect(native.registers.state().address==state.temporary_address);
        for (const auto access : {NativePpuAccess::visible(0xA7),NativePpuAccess::prerender()}) {
            state.mask=0x18; expect(native.registers.restore(state));
            native.registers.read_settled(cpu,native.video,NativePpuRegister::Data,access);
            expect(native.registers.state().address==scroll_address(address,true,true)); ++scroll_steps;
        }
        ++scroll_steps;
    }
    for (unsigned address=0;address<256;++address)
    for (const std::uint8_t mask : {0,8,0x10,0x18})
    for (const auto access : {blank,NativePpuAccess::visible(0xA7),NativePpuAccess::prerender()}) {
        NativePpuRegisterState state; state.mask=mask; state.oam_address=static_cast<std::uint8_t>(address);
        expect(native.registers.restore(state));
        const bool active=access.scanline!=NativePpuScanline::Blanking && mask!=0;
        const auto value=native.registers.read_settled(cpu,native.video,NativePpuRegister::OamData,access);
        expect(value.value==(active && access.scanline==NativePpuScanline::Visible ? 0xA7 : native.video.read_oam(state.oam_address)) && value.refreshed_bits==0xFF);
        const auto before=native.video.snapshot();
        native.registers.write_settled(cpu,native.video,NativePpuRegister::OamData,0xFF,access);
        expect(native.registers.state().io_latch==0xFF);
        if (active) expect(native.video.state().oam==before.oam && native.registers.state().oam_address==((address/4+1)%64)*4);
        else expect(native.registers.state().oam_address==static_cast<std::uint8_t>(address+1) &&
            native.video.read_oam(state.oam_address)==(address%4==2 ? 0xE3 : 0xFF));
        ++oam;
    }
    for (unsigned control=0;control<256;++control)
    for (unsigned status=0;status<8;++status) {
        NativePpuRegisterState state; state.control=static_cast<std::uint8_t>(control);
        state.status=static_cast<std::uint8_t>(status*32); state.io_latch=static_cast<std::uint8_t>(control); state.second_write=true;
        expect(native.registers.restore(state)); expect(native.registers.nmi_asserted()==((control&0x80)!=0 && (status&4)!=0));
        const auto result=native.registers.read_settled(cpu,native.video,NativePpuRegister::Status,blank);
        expect(result.value==(status*32+(control&31)) && result.refreshed_bits==0xE0 &&
            !native.registers.nmi_asserted() && !native.registers.state().second_write && native.registers.state().status==((status*32)&0x60));
        native.registers.set_vblank(true); native.registers.set_sprite_zero_hit(true); native.registers.set_sprite_overflow(true);
        expect(native.registers.state().status==0xE0 && native.registers.nmi_asserted()==((control&0x80)!=0));
        native.registers.set_sprite_zero_hit(false); native.registers.set_sprite_overflow(false); native.registers.set_vblank(false);
        expect(native.registers.state().status==0 && !native.registers.nmi_asserted()); ++flags;
    }
    for (unsigned value=0;value<256;++value)
    for (unsigned bits=0;bits<256;++bits) {
        NativePpuRegisterState state; state.io_latch=static_cast<std::uint8_t>(value); expect(native.registers.restore(state));
        native.registers.decay_io_bits(static_cast<std::uint8_t>(bits));
        expect(native.registers.state().io_latch==(value&(255-bits)));
        for (const auto reg : {NativePpuRegister::Control,NativePpuRegister::Mask,NativePpuRegister::OamAddress,
                NativePpuRegister::Scroll,NativePpuRegister::Address}) {
            const auto result=native.registers.read_settled(cpu,native.video,reg,blank);
            expect(result.value==(value&(255-bits)) && result.refreshed_bits==0);
        }
        ++decays;
    }
    for (unsigned invalid=0;invalid<4;++invalid) {
        NativePpuRegisterState state; if (invalid==0) state.address=0x8000;
        if (invalid==1) state.temporary_address=0x8000; if (invalid==2) state.fine_x=8; if (invalid==3) state.status=1;
        const auto saved=native.registers.snapshot(); set_reference_registers(*reference,saved);
        expect(!native.registers.restore(state)); compare_ppu_registers(native.registers,*reference); ++rejected;
    }
    std::cout<<decoded<<" register decodes; "<<rom_scroll<<" original C196 sequences; "<<mixed<<" mixed latch sequences; "
        <<reads<<" data reads; "<<data_writes<<" data writes; "<<scroll_steps<<" scroll steps; "<<oam<<" OAM accesses; "
        <<flags<<" status/NMI cases; "<<decays<<" bus decay cases; "<<snapshots<<" half-write snapshots; "<<rejected<<" invalid restores\n";
}

void check_native_ppu_memory_captures(const MemoryBus& seed,const char* rom_path,const char* fixture_path,bool registers=false) {
    std::shared_ptr<CapturedPpuBus<MemoryBus>::Chr> chr; auto image=ppu_test_image(rom_path,chr);
    std::ifstream input(fixture_path,std::ios::binary);
    const auto byte=[&]() -> std::uint8_t { char value=0; expect(bool(input.get(value))); return static_cast<std::uint8_t>(value); };
    const auto little=[&](unsigned size) { unsigned value=0; for (unsigned i=0;i<size;++i) value|=unsigned(byte())<<(8*i); return value; };
    const auto array=[&](auto& values) { for (auto& value:values) value=byte(); };
    for (const auto expected:std::array<std::uint8_t,8>{{'G','1','3','P','P','U','1',0}}) expect(byte()==expected);
    const auto count=little(4); expect(count>0 && count<1000); unsigned reads=0,operations=0;
    for (unsigned capture=0;capture<count;++capture) {
        const auto size=little(2); for (unsigned i=0;i<size;++i) byte();
        byte(); byte(); // Retained CPU X and initial PRG slot are not video memory.
        PpuMemoryDevices native; NativeMemoryBus cpu(image,native); auto machine=cpu.snapshot();
        array(machine.cpu_ram); array(machine.cartridge_ram);
        std::array<std::uint8_t,4> mapper{}; array(mapper);
        machine.mapper.control=mapper[0]; machine.mapper.chr_zero=mapper[1];
        machine.mapper.chr_one=mapper[2]; machine.mapper.program=mapper[3]; expect(cpu.restore(machine));
        NativePpuMemoryState video; array(video.nametables); array(video.palette); array(video.oam);
        expect(native.video.restore(video));
        NativePpuRegisterState captured;
        captured.control=byte(); captured.mask=byte(); captured.status=byte(); captured.oam_address=byte();
        captured.address=static_cast<std::uint16_t>(little(2)); captured.temporary_address=static_cast<std::uint16_t>(little(2));
        captured.second_write=byte()!=0; captured.fine_x=byte(); captured.read_buffer=byte();
        // The existing fixture has no captured I/O decay latch: zero is an
        // explicit controlled starting value, not a reconstructed FCEUX byte.
        auto reference=std::make_unique<CapturedPpuBus<MemoryBus>>(seed,chr);
        reference->mapper=mapper; reference->ciram=video.nametables; reference->palette=video.palette; reference->oam=video.oam;
        for (unsigned address=0;address<16384;++address) {
            expect(native.video.read(cpu,static_cast<std::uint16_t>(address))==reference->peek_ppu_memory(static_cast<std::uint16_t>(address)).value()); ++reads;
        }
        NativePpuMemory restored; expect(restored.restore(native.video.snapshot()));
        expect(restored.state().nametables==video.nametables && restored.state().palette==video.palette && restored.state().oam==video.oam);
        for (unsigned a=0;a<256;++a) expect(native.video.read_oam(static_cast<std::uint8_t>(a))==reference->oam[a]);
        expect(native.reads==0 && native.writes.empty());
        if (registers) {
            for (unsigned slot=0;slot<8;++slot)
            for (const int write : {-1,0,1,0xE3,0xFF}) {
                expect(native.video.restore(video)); expect(native.registers.restore(captured));
                reference->ciram=video.nametables; reference->palette=video.palette; reference->oam=video.oam;
                set_reference_registers(*reference,captured);
                const auto reg=static_cast<NativePpuRegister>(slot);
                if (write<0) {
                    const auto result=native.registers.read_settled(cpu,native.video,reg,NativePpuAccess::blanking());
                    expect(result.value==reference->read(static_cast<std::uint16_t>(0x2000+slot)));
                } else {
                    native.registers.write_settled(cpu,native.video,reg,static_cast<std::uint8_t>(write),NativePpuAccess::blanking());
                    reference->write(static_cast<std::uint16_t>(0x2000+slot),static_cast<std::uint8_t>(write));
                }
                compare_ppu_registers(native.registers,*reference);
                expect(native.video.state().nametables==reference->ciram && native.video.state().palette==reference->palette && native.video.state().oam==reference->oam);
                NativePpuRegisters restored; expect(restored.restore(native.registers.snapshot()));
                const auto resumed=restored.read_settled(cpu,native.video,NativePpuRegister::Status,NativePpuAccess::blanking());
                expect(resumed.value==reference->read(0x2002)); compare_ppu_registers(restored,*reference); ++operations;
            }
        }
    }
    expect(input.peek()==std::char_traits<char>::eof());
    std::cout<<count<<" captured native video-memory snapshots; "<<reads<<" mapped PPU bytes; original files unchanged\n";
    if (registers) std::cout<<operations<<" captured-state settled register operations and snapshot continuations; I/O latch controlled at zero\n";
}

void check_hud_rom(const MemoryBus& seed) {
    unsigned cases = 0;
    for (unsigned phase : {0u, 6u, 7u, 0x0Fu, 0x10u, 0x2Fu, 0x30u, 0xFFu})
    for (unsigned parity : {0u, 1u})
    for (unsigned count : {0u, 1u, 9u, 10u, 20u, 42u, 99u, 100u, 101u,
                           109u, 110u, 199u, 200u, 201u, 400u, 999u, 1000u,
                           12799u, 12800u, 25599u, 25600u, 25601u, 65535u}) {
        auto original = std::make_unique<MemoryBus>(seed);
        original->memory[0x14] = static_cast<std::uint8_t>(phase);
        original->memory[0x10] = static_cast<std::uint8_t>(parity);
        original->memory[0x38] = original->memory[0x3A] = static_cast<std::uint8_t>(count);
        original->memory[0x39] = original->memory[0x3B] = static_cast<std::uint8_t>(count >> 8);
        std::fill_n(original->memory.begin(), 6, 0xA5);
        std::fill_n(original->memory.begin() + 0x2E0, 32, 0xA5);
        auto translated = std::make_unique<MemoryBus>(*original);
        HudManager hud;
        hud.import_legacy_state(*translated);
        hud.advance(*translated, static_cast<std::uint8_t>(phase),
                    static_cast<std::uint8_t>(parity), static_cast<std::uint16_t>(count));
        // No nested $C929 call: C941/C962/C983/C994/C1A9 run as ROM instructions.
        run_rom(*original, 0xC929);
        if (original->memory != translated->memory)
            throw std::runtime_error("HUD ROM mismatch: phase=" + std::to_string(phase) +
                " parity=" + std::to_string(parity) + " count=" + std::to_string(count));
        const auto oam_writes = [](const MemoryBus& bus) {
            std::vector<std::pair<std::uint16_t, std::uint8_t>> result;
            for (const auto& write : bus.writes)
                if (write.first >= 0x2E0 && write.first < 0x300) result.push_back(write);
            return result;
        };
        expect(oam_writes(*original) == oam_writes(*translated));
        ++cases;
    }
    std::cout << cases << " direct ROM HUD matches, including ordered OAM writes\n";
}

void check_owned_scene_effect_assets(const MemoryBus& seed, const char* path) {
    std::ifstream file(path, std::ios::binary); file.seekg(16);
    std::vector<std::uint8_t> program(8 * 16384);
    file.read(reinterpret_cast<char*>(program.data()), program.size()); expect(bool(file));
    const SceneEffectAssets assets(program);
    expect(assets.supports_drawing_setup() && assets.overlay());
    unsigned lookups = 0, animations = 0;
    for (unsigned event_class : {0u, 1u, 2u, 3u, 128u, 129u, 130u, 131u})
    for (unsigned room = 0; room < 79; ++room)
    for (unsigned scroll = 0; scroll < 16; ++scroll)
    for (const std::uint8_t stage : {0, 1, 0x80, 0x81, 0xFF}) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = 0;
        native->memory[0x16] = static_cast<std::uint8_t>(event_class);
        native->memory[0x17] = static_cast<std::uint8_t>(room);
        native->memory[0x18] = static_cast<std::uint8_t>(scroll);
        native->memory[0x405] = 0xA5; native->memory[0x438] = stage;
        auto reference = std::make_unique<MemoryBus>(*native);
        native->owned_scene_effects = &assets;
        native->trace_program_reads = true;
        SceneEffectManager effects; effects.import_legacy_state(*native);
        RoomManager rooms; rooms.import_legacy_state(*native);
        expect(effects.lookup_event(*native, rooms.state()) != SceneEffectResult::Unsupported);
        expect(native->program_reads == 0);
        run_rom(*reference, 0xD7B2, nullptr, nullptr, 0, nullptr, 0xD13A);
        compare(*native, *reference, "owned scene-event lookup");
        ++lookups;
    }
    for (unsigned family = 0; family < 2; ++family)
    for (unsigned effect = 1; effect <= (family ? 12u : 13u); ++effect)
    for (std::uint8_t initial_control : {0u, 4u, 0xB0u, 0xFFu}) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = 0;
        native->memory[0x405] = static_cast<std::uint8_t>(effect);
        native->memory[0x438] = family ? 0 : 0x80;
        native->memory[0xFF] = initial_control; native->memory[0xFE] = 0x1E;
        auto reference = std::make_unique<MemoryBus>(*native);
        native->owned_scene_effects = &assets;
        SceneEffectManager effects; effects.import_legacy_state(*native);
        expect(effects.advance(*native, 0) == SceneEffectResult::Continue);
        run_rom(*reference, 0xD8CB, nullptr, nullptr, 0, nullptr, 0xD13A);
        compare(*native, *reference, "owned scene drawing");
        expect(native->hardware_reads == reference->hardware_reads);
        ++animations;
    }
    // Imported byte cursors include noncanonical fade positions and wrap.
    for (unsigned cursor = 0; cursor < 256; ++cursor) {
        auto native = std::make_unique<MemoryBus>(seed);
        native->memory[0x405] = 1; native->memory[0x438] = 0x82;
        native->memory[0x439] = static_cast<std::uint8_t>(cursor);
        native->memory[0x43A] = 1;
        auto reference = std::make_unique<MemoryBus>(*native);
        native->owned_scene_effects = &assets;
        SceneEffectManager effects; effects.import_legacy_state(*native);
        expect(effects.advance(*native, 0) != SceneEffectResult::Unsupported);
        run_rom(*reference, 0xD8CB, nullptr, nullptr, 0, nullptr, 0xD13A);
        compare(*native, *reference, "owned scene fade");
        ++animations;
    }
    std::cout << lookups << " owned scene lookups without PRG reads; " << animations
              << " owned drawing/fade original-instruction matches\n";
}

void check_owned_room_assets(const MemoryBus& seed, const char* path) {
    std::ifstream file(path, std::ios::binary); file.seekg(16);
    std::vector<std::uint8_t> program(8 * 16384);
    file.read(reinterpret_cast<char*>(program.data()), program.size()); expect(bool(file));
    const RoomAssets assets(program);
    unsigned initializations = 0, palettes = 0;
    for (unsigned room = 0; room < 256; ++room)
    for (const std::uint8_t scroll : {0, 1, 0x0F, 0x10, 0x70, 0x7F, 0xF0, 0xFF}) {
        auto native = room_interrupt_fixture(seed, 0, 0, 0); native->mirror_cpu_ram = true;
        native->memory[0x29] = static_cast<std::uint8_t>(room); native->memory[0x2A] = scroll;
        for (unsigned i = 0; i < 32; ++i) native->memory[0x160 + i] = static_cast<std::uint8_t>(i * 19 + 7);
        auto reference = std::make_unique<MemoryBus>(*native);
        native->owned_rooms = &assets; native->trace_program_reads = true;
        SceneController scene; scene.import_legacy_state(*native); scene.initialize_scene(*native);
        run_rom(*reference, 0xCBA3);
        compare(*native, *reference, "owned room initialization");
        expect(native->hardware_reads == reference->hardware_reads);
        if (room < RoomAssets::room_count) expect(native->program_reads == 0);
        for (unsigned i = 0; i < 32; ++i) expect(scene.rooms().state().parameters.bytes[i] == native->memory[0x160 + i]);
        ++initializations;
    }
    for (unsigned room = 0; room < 256; ++room)
    for (std::uint8_t bank : {0, 1, 2, 3, 4, 5, 6, 7}) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = bank;
        native->memory[0xFB] = bank; native->memory[0x17] = static_cast<std::uint8_t>(room);
        auto reference = std::make_unique<MemoryBus>(*native);
        native->owned_rooms = &assets; native->trace_program_reads = true;
        RoomManager manager; manager.import_legacy_state(*native); manager.load_palette(*native);
        run_rom(*reference, 0xC4EB);
        compare(*native, *reference, "owned room palette");
        expect(native->program_reads == 0 && native->mapped == bank);
        ++palettes;
    }
    std::cout << initializations << " owned initialization ROM matches (including raw indices); "
              << palettes << " owned palette ROM matches; identified rooms/palettes use zero PRG reads\n";
}

void check_owned_room_tiles(const MemoryBus& seed, const char* path) {
    std::ifstream file(path, std::ios::binary); file.seekg(16);
    std::vector<std::uint8_t> program(8 * 16384);
    file.read(reinterpret_cast<char*>(program.data()), program.size()); expect(bool(file));
    const RoomAssets rooms(program); const RoomTileAssets assets(program);
    unsigned columns = 0;
    for (unsigned room = 0; room < RoomAssets::room_count; ++room) {
        const auto* definition = rooms.room(room); expect(definition && definition->parameters);
        RoomParameterBlock parameters; parameters.bytes = *definition->parameters;
        for (unsigned column = 0; column < definition->record.parameter_words * 16u; ++column) {
            auto native = std::make_unique<MemoryBus>(seed); native->mapped = 0; native->mirror_cpu_ram = true;
            const auto coarse = static_cast<std::uint8_t>(column / 16), fine = static_cast<std::uint8_t>((column % 16) << 4);
            native->memory[0xFB] = 0; native->memory[0x15] = 1;
            native->memory[0x18] = coarse; native->memory[0x19] = fine;
            native->memory[0x111] = definition->record.option_high; native->memory[0x112] = definition->record.option_low;
            std::copy(parameters.bytes.begin(), parameters.bytes.end(), native->memory.begin() + 0x160);
            for (unsigned i = 0; i < 8; ++i) native->memory[0xE0 + i] = static_cast<std::uint8_t>(i * 29);
            auto reference = std::make_unique<MemoryBus>(*native);
            native->owned_room_tiles = &assets; native->trace_program_reads = true;
            RoomPaletteManager palette; palette.import_legacy_state(*native);
            expect(palette.try_prepare_tile_lookup(*native, coarse, fine, definition->record.option_high));
            run_rom(*reference, 0xCF13);
            compare(*native, *reference, "owned tile lookup");
            expect(palette.try_decode_tile_rows(*native, definition->record.option_low, 0));
            run_rom(*reference, 0xCFC2);
            compare(*native, *reference, "owned tile expansion");
            const auto sampled = assets.column(parameters, definition->record.parameter_words,
                definition->record.option_high, definition->record.option_low, column);
            expect(sampled && sampled->left == palette.state().row_a && sampled->right == palette.state().row_b);
            expect(palette.try_merge_scroll_band_attributes(*native, fine));
            run_rom(*reference, 0xD042);
            compare(*native, *reference, "owned tile palette bits");
            expect(native->program_reads == 0 && native->program_view_reads == 0);
            ++columns;
        }
    }
    for (unsigned fine = 0; fine < 256; ++fine) {
        auto native = std::make_unique<MemoryBus>(seed); native->mapped = 0; native->memory[0x19] = fine;
        auto reference = std::make_unique<MemoryBus>(*native); native->owned_room_tiles = &assets;
        RoomPaletteManager palette; palette.select_scroll_band_addresses(*native, static_cast<std::uint8_t>(fine));
        run_rom(*reference, 0xCE7E);
        compare(*native, *reference, "owned scroll band");
    }
    std::cout << columns << " complete owned room columns: lookup/expansion/attributes match ROM, pure query matches rows, zero PRG reads/views; 256 scroll bands match\n";
}

void check_owned_panoramas(const MemoryBus& seed, const char* path) {
    std::ifstream file(path,std::ios::binary); file.seekg(16);
    std::vector<std::uint8_t> program(8*16384);
    file.read(reinterpret_cast<char*>(program.data()),program.size()); expect(bool(file));
    const PanoramaAssets assets(program); unsigned columns=0;
    for (unsigned room=0x50;room<=0x69;++room) {
        const auto* entry=assets.descriptor(room); expect(entry);
        for (unsigned column=0;column<64;++column) {
            auto native=std::make_unique<MemoryBus>(seed); native->mapped=2; native->mirror_cpu_ram=true;
            native->memory[0xFB]=2; native->memory[0x15]=1;
            native->memory[0x18]=column/16; native->memory[0x19]=(column%16)<<4;
            native->memory[0x2C]=entry->background_stream; native->memory[0x2D]=entry->background_stream>>8;
            native->memory[0x111]=entry->palette>>4; native->memory[0x112]=entry->palette&15;
            for (unsigned i=0;i<8;++i) native->memory[0xE0+i]=i*29;
            auto reference=std::make_unique<MemoryBus>(*native);
            native->owned_panoramas=&assets; native->trace_program_reads=true;
            RoomPaletteManager palette; palette.import_legacy_state(*native);
            expect(palette.prepare_pan_zoom_tile_lookup(*native,entry->background_stream,column/16,(column%16)<<4,entry->palette>>4));
            run_rom(*reference,0xC711); compare(*native,*reference,"owned panorama lookup");
            expect(palette.decode_pan_zoom_tile_rows(*native,entry->palette&15));
            run_rom(*reference,0xC77C); compare(*native,*reference,"owned panorama expansion");
            const auto pure=assets.column(entry->background_stream,entry->palette>>4,entry->palette&15,column);
            expect(pure && pure->left==palette.state().row_a && pure->right==palette.state().row_b);
            expect(palette.try_merge_scroll_band_attributes(*native,(column%16)<<4));
            run_rom(*reference,0xD042); compare(*native,*reference,"owned panorama palette merge");
            expect(native->program_reads==0 && native->program_view_reads==0); ++columns;
        }
    }
    std::cout<<columns<<" owned panorama columns match ROM lookup/expansion/attributes with zero PRG reads/views\n";
}

int main(int argc,char** argv) {
    if (argc==3 && std::string(argv[2])=="--panorama-owned-dispatch") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_oam_allocation_bytes(*seed,true,true); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--panorama-assets") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_owned_panoramas(*seed,argv[1]); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--room-tile-assets") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_owned_room_tiles(*seed,argv[1]); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--room-assets") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_owned_room_assets(*seed,argv[1]); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--scene-effect-assets") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_owned_scene_effect_assets(*seed,argv[1]); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--hud-rom") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_hud_rom(*seed); return 0;
    }
    if (argc==4 && std::string(argv[2])=="--native-ppu-register-captures") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_native_ppu_memory_captures(*seed,argv[1],argv[3],true); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--native-ppu-registers") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_native_ppu_registers(*seed,argv[1]); return 0;
    }
    if (argc==4 && std::string(argv[2])=="--native-ppu-memory-captures") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_native_ppu_memory_captures(*seed,argv[1],argv[3]); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--native-ppu-memory") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_native_ppu_memory(*seed,argv[1]); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--maze-drawing-results") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_maze_drawing_results(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--opening-drawing-results") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_opening_drawing_results(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--pause-drawing-results") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_pause_drawing_results(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--scene-effect-drawing") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_scene_effect_drawing(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--scene-effect-manager") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_scene_effect_manager(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--native-controller-ports") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_native_controller_ports(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--native-memory-bus") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_native_memory_bus(*seed,argv[1]); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--native-session") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_native_session(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--maze-interrupt-audio") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_maze_interrupt_audio(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--audio-tick-results") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_audio_tick_results(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--room-bank-six-results") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_room_bank_six_results(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--encounter-frame-results") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_encounter_frame_results(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--opening-frame-results") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_opening_frame_results(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--opening-program-executor") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_opening_program_executor(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--ground-player-context") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_ground_player_context(*seed); return 0;
    }
    if (argc==3 && std::string(argv[2])=="--pan-zoom-room-tables") {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        check_pan_zoom_room_tables(*seed); return 0;
    }
    if (argc==3 && (std::string(argv[2])=="--encounter-entry" ||
                   std::string(argv[2])=="--opening-tableau")) {
        auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
        if (std::string(argv[2])=="--encounter-entry") check_encounter_entry_rom(*seed);
        else check_opening_tableau_rom(*seed);
        return 0;
    }
    expect(argc==2 || ((argc==4 && std::string(argv[2])=="--capture-frames") ||
            (argc>=4 && argc<=6 && std::string(argv[2])=="--capture-ppu")) ||
           (argc==3 && (std::string(argv[2])=="--ground-projectile" || std::string(argv[2])=="--scene-ppu-dispatch" || std::string(argv[2])=="--maze-redraw-dispatch" || std::string(argv[2])=="--room-tile-codec" || std::string(argv[2])=="--pan-zoom-columns" || std::string(argv[2])=="--maze-compaction" || std::string(argv[2])=="--maze-attack" || std::string(argv[2])=="--maze-input-navigation" || std::string(argv[2])=="--maze-room-events" || std::string(argv[2])=="--maze-map-sampling" || std::string(argv[2])=="--maze-spawn-sources" || std::string(argv[2])=="--maze-map-graphics" || std::string(argv[2])=="--maze-background-stream" || std::string(argv[2])=="--maze-graphic-sources" || std::string(argv[2])=="--bank-six-spawn-targets" || std::string(argv[2])=="--audio-live-driver" || std::string(argv[2])=="--pause-frame-targets" || std::string(argv[2])=="--opening-frame-targets" || std::string(argv[2])=="--room-parameters" || std::string(argv[2])=="--audio-stream-dispatch" || std::string(argv[2])=="--audio-bound-stream" || std::string(argv[2])=="--audio-bound-countdown" ||
                                  std::string(argv[2])=="--audio-command-descriptors" ||
                                  std::string(argv[2])=="--audio-stack" || std::string(argv[2])=="--readback-interrupts" ||
                                  std::string(argv[2])=="--room-collision-counts" ||
                                  std::string(argv[2])=="--bank-six-counts" || std::string(argv[2])=="--bank-six" ||
                                  std::string(argv[2])=="--room-interrupt" ||
                                  std::string(argv[2])=="--scene-program" ||
                                  std::string(argv[2])=="--audio-rom" ||
                                  std::string(argv[2])=="--long-audio" ||
                                  std::string(argv[2])=="--bank-three-long-audio" ||
                                  std::string(argv[2])=="--encounter-program" ||
                                  std::string(argv[2])=="--encounter-loops" ||
                                  std::string(argv[2])=="--encounter-mirrors" ||
                                  std::string(argv[2])=="--retry-sources" ||
                                  std::string(argv[2])=="--retry-mirrors" ||
                                  std::string(argv[2])=="--oam-allocation-bytes" ||
                                  std::string(argv[2])=="--pan-zoom-script-sources" ||
                                  std::string(argv[2])=="--hit-marking-bytes" ||
                                  std::string(argv[2])=="--shot-stream-sources" ||
                                  std::string(argv[2])=="--hit-response-bytes" ||
                                  std::string(argv[2])=="--pan-zoom-compaction" ||
                                  std::string(argv[2])=="--target-hud-lookup" ||
                                  std::string(argv[2])=="--projection-sources" ||
                                  std::string(argv[2])=="--renderer-sources" ||
                                  std::string(argv[2])=="--dispatch-counts" ||
                                  std::string(argv[2])=="--header-actors" ||
                                  std::string(argv[2])=="--object-streams" ||
                                  std::string(argv[2])=="--bank-six-allocation-bytes" ||
                                  std::string(argv[2])=="--opening-frame" ||
                                  std::string(argv[2])=="--opening-palette" ||
                                  std::string(argv[2])=="--opening-clear" ||
                                  std::string(argv[2])=="--pause-frame" ||
                                  std::string(argv[2])=="--encounter-frame" ||
                                  std::string(argv[2])=="--encounter-palette" ||
                                  std::string(argv[2])=="--encounter-buffer" ||
                                  std::string(argv[2])=="--encounter-active-ppu" ||
                                  std::string(argv[2])=="--encounter-drawing" ||
                                  std::string(argv[2])=="--encounter-dispatch" ||
                                  std::string(argv[2])=="--encounter-object-mirrors" ||
                                  std::string(argv[2])=="--encounter-object" ||
                                  std::string(argv[2])=="--interrupt-dispatch" ||
                                  std::string(argv[2])=="--room-ammunition" ||
                                  std::string(argv[2])=="--room-input-gate" ||
                                  std::string(argv[2])=="--underwater-projectile" ||
                                  std::string(argv[2])=="--hit-record-overflow" ||
                                  std::string(argv[2])=="--split-header" ||
                                  std::string(argv[2])=="--opening-animation")));
    auto seed=std::make_unique<MemoryBus>(); load_rom(*seed,argv[1]);
    for (unsigned i=0;i<0x800;++i) seed->memory[i]=static_cast<std::uint8_t>(i*37+11);
    seed->memory[0xFB]=2;
    if (argc>=4) {
        if (std::string(argv[2])=="--capture-ppu") {
            if (argc==6) expect(std::string(argv[5])=="cycle" || std::string(argv[5])=="advance");
            check_capture_ppu(*seed,argv[1],argv[3],argc>=5 ? static_cast<unsigned>(std::stoul(argv[4])) : 64,
                argc==6 && std::string(argv[5])=="advance");
        }
        else check_capture_frames(*seed,argv[3]);
        return 0;
    }
    if (argc==3) {
        if (std::string(argv[2])=="--room-tile-codec") {
            check_room_tile_codec(*seed); return 0;
        }
        if (std::string(argv[2])=="--pan-zoom-columns") {
            check_pan_zoom_columns(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-compaction") {
            check_maze_compaction(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-attack") {
            check_maze_attack(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-input-navigation") {
            check_maze_input_navigation(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-room-events") {
            check_maze_room_events(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-map-sampling") {
            check_maze_map_sampling(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-spawn-sources") {
            check_maze_spawn_sources(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-map-graphics") {
            check_maze_map_graphics(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-background-stream") {
            check_maze_background_stream(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-graphic-sources") {
            check_maze_graphic_sources(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-object-mirrors") {
            check_encounter_object_mirrors(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-object") {
            check_encounter_object(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-dispatch") {
            check_encounter_dispatch(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-drawing") {
            check_encounter_drawing(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-active-ppu") {
            check_encounter_active_ppu(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-buffer") {
            check_encounter_transition_buffer(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-palette") {
            check_encounter_palette(*seed); return 0;
        }
        if (std::string(argv[2])=="--audio-bound-countdown") {
            check_audio_bound_countdown(*seed); return 0;
        }
        if (std::string(argv[2])=="--audio-bound-stream") {
            check_audio_bound_stream(*seed); return 0;
        }
        if (std::string(argv[2])=="--audio-stream-dispatch") {
            check_audio_stream_dispatch(*seed); return 0;
        }
        if (std::string(argv[2])=="--room-parameters") {
            check_room_parameters(*seed); return 0;
        }
        if (std::string(argv[2])=="--bank-six-spawn-targets") {
            check_bank_six_spawn_targets(*seed); return 0;
        }
        if (std::string(argv[2])=="--audio-live-driver") {
            check_audio_live_driver(*seed); return 0;
        }
        if (std::string(argv[2])=="--pause-frame-targets") {
            check_pause_frame_targets(*seed); return 0;
        }
        if (std::string(argv[2])=="--opening-frame-targets") {
            check_opening_frame_targets(*seed); return 0;
        }
        if (std::string(argv[2])=="--audio-command-descriptors") {
            check_audio_command_descriptors(*seed); return 0;
        }
        if (std::string(argv[2])=="--audio-stack") {
            check_audio_stack_prefixes(*seed); return 0;
        }
        if (std::string(argv[2])=="--readback-interrupts") {
            check_readback_interrupts(*seed); return 0;
        }
        if (std::string(argv[2])=="--room-collision-counts") {
            check_room_collision_counts(*seed); return 0;
        }
        if (std::string(argv[2])=="--bank-six-counts") {
            check_bank_six_dispatch_counts(*seed); return 0;
        }
        if (std::string(argv[2])=="--bank-six-allocation-bytes") {
            check_bank_six_allocation_bytes(*seed); return 0;
        }
        if (std::string(argv[2])=="--object-streams") {
            check_object_streams(*seed); return 0;
        }
        if (std::string(argv[2])=="--header-actors") {
            check_header_actors(*seed); return 0;
        }
        if (std::string(argv[2])=="--dispatch-counts") {
            check_dispatch_counts(*seed); return 0;
        }
        if (std::string(argv[2])=="--renderer-sources") {
            check_renderer_sources(*seed); return 0;
        }
        if (std::string(argv[2])=="--projection-sources") {
            check_projection_sources(*seed); return 0;
        }
        if (std::string(argv[2])=="--target-hud-lookup") {
            check_target_hud_lookup(*seed); return 0;
        }
        if (std::string(argv[2])=="--pan-zoom-compaction") {
            check_pan_zoom_compaction(*seed); return 0;
        }
        if (std::string(argv[2])=="--hit-response-bytes") {
            check_hit_response_bytes(*seed); return 0;
        }
        if (std::string(argv[2])=="--shot-stream-sources") {
            check_shot_stream_sources(*seed); return 0;
        }
        if (std::string(argv[2])=="--hit-marking-bytes") {
            check_hit_marking_bytes(*seed); return 0;
        }
        if (std::string(argv[2])=="--pan-zoom-script-sources") {
            check_pan_zoom_script_sources(*seed); return 0;
        }
        if (std::string(argv[2])=="--oam-allocation-bytes") {
            check_oam_allocation_bytes(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-mirrors") {
            check_encounter_ram_mirrors(*seed); return 0;
        }
        if (std::string(argv[2])=="--retry-mirrors") {
            check_retry_ram_mirrors(*seed); return 0;
        }
        if (std::string(argv[2])=="--retry-sources") {
            check_retry_list_sources(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-loops") {
            check_encounter_loop_admission(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-program") {
            check_encounter_program_reader(*seed); return 0;
        }
        if (std::string(argv[2])=="--bank-three-long-audio") {
            check_bank_three_long_audio(*seed); return 0;
        }
        if (std::string(argv[2])=="--long-audio") {
            check_long_audio_streams(*seed); return 0;
        }
        if (std::string(argv[2])=="--scene-ppu-dispatch") {
            check_scene_ppu_dispatch(*seed); return 0;
        }
        if (std::string(argv[2])=="--maze-redraw-dispatch") {
            check_maze_redraw_dispatch(*seed); return 0;
        }
        if (std::string(argv[2])=="--opening-palette") {
            check_opening_palette_dispatch(*seed); return 0;
        }
        if (std::string(argv[2])=="--opening-clear") {
            check_opening_clear_transitions(*seed); return 0;
        }
        if (std::string(argv[2])=="--split-header") {
            check_split_header_aliases(*seed); return 0;
        }
        if (std::string(argv[2])=="--opening-animation") {
            check_opening_scene_animation(*seed); return 0;
        }
        if (std::string(argv[2])=="--hit-record-overflow") {
            check_hit_record_overflow(*seed); return 0;
        }
        if (std::string(argv[2])=="--ground-projectile") {
            check_ground_projectile(*seed); return 0;
        }
        if (std::string(argv[2])=="--underwater-projectile") {
            check_underwater_projectile(*seed); return 0;
        }
        if (std::string(argv[2])=="--room-input-gate") {
            check_room_input_gate(*seed); return 0;
        }
        if (std::string(argv[2])=="--room-ammunition") {
            check_room_ammunition(*seed); return 0;
        }
        if (std::string(argv[2])=="--interrupt-dispatch") {
            check_interrupt_dispatch(*seed); return 0;
        }
        if (std::string(argv[2])=="--encounter-frame") {
            check_encounter_interrupts(*seed); return 0;
        }
        if (std::string(argv[2])=="--pause-frame") {
            check_pause_interrupts(*seed); return 0;
        }
        if (std::string(argv[2])=="--opening-frame") {
            check_opening_interrupts(*seed); return 0;
        }
        if (std::string(argv[2])=="--audio-rom") {
            check_audio_rom(*seed); return 0;
        }
        if (std::string(argv[2])=="--scene-program") {
            check_scene_program(*seed);
            return 0;
        }
        if (std::string(argv[2])=="--room-interrupt") {
            check_room_interrupts(*seed);
            check_room_transition_regions(*seed);
            return 0;
        }
        check_bank_six_object_registers(*seed);
        check_bank_six_register_branches(*seed);
        check_bank_six_register_chains(*seed);
        check_bank_six_mask_to_sound_register(*seed);
        check_bank_six_allocation_and_spawn_cursors(*seed);
        check_bank_six_spawn_tail(*seed);
        check_bank_six_transactions(*seed);
        check_bank_six_aligned_spawning(*seed);
        return 0;
    }
    check_bank_two_live_interrupts(*seed);
    check_bank_two_composed_objects(*seed);
    check_bank_two_exit_and_input(*seed);
    check_bank_two_live_events(*seed);
    check_bank_one_returning_actors(*seed);
    check_bank_one_type_zero_actor(*seed);
    check_bank_one_scripted_actors(*seed);
    check_bank_one_scripted_boundaries(*seed);
    check_bank_one_original_normal_rooms(*seed);
    check_bank_one_mixed_scripted_lifecycle(*seed);
    check_bank_one_normal_entrants(*seed);
    check_bank_one_entrant_carry_and_lifecycle(*seed);
    check_bank_one_linked_objects(*seed);
    check_bank_one_linked_boundaries(*seed);
    check_bank_one_room_sixty_nine(*seed);
    check_bank_one_special_objects(*seed);
    check_bank_one_impact_dispatch(*seed);
    check_bank_one_impact_guards_and_palette(*seed);
    check_bank_one_scripts(*seed);
    check_bank_one_script_handlers(*seed);
    check_bank_one_object_dispatch(*seed);
    check_bank_one_script_guards_and_lifecycle(*seed);
    check_bank_one_hit_responses(*seed);
    check_bank_one_shot_router(*seed);
    check_bank_one_router_guards_and_lifecycle(*seed);
    check_camera_helpers(*seed);
    check_scroll_cache(*seed);
    check_live_vitals(*seed);
    check_special_countdown(*seed);
    check_failure_tail(*seed);
    check_bank_one_allocation(*seed);
    check_bank_one_projection(*seed);
    check_bank_one_shot(*seed);
    check_bank_one_hits(*seed);
    check_bank_one_guards_and_shot_lifecycle(*seed);
    for (unsigned incoming=0; incoming<256; ++incoming) {
        auto native=std::make_unique<MemoryBus>(); load_rom(*native,argv[1]);
        native->memory[0xFB]=2; native->memory[0x14]=0x12; native->memory[0x17]=0x51;
        native->memory[0xFA]=3; native->memory[0xFF]=0xB0;
        native->observed_x=static_cast<std::uint8_t>(incoming);
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(scene.try_advance_bank_two_interrupt(*native,calls));
        run_rom(*reference,0x8010,nullptr,nullptr,static_cast<std::uint8_t>(incoming));
        compare(*native,*reference,"observed activation X");
        expect(native->memory[0x118]==incoming && native->memory[0xFA]==3 && calls.count==0);
        expect(scene.pan_zoom().state().cpu_x_known && scene.pan_zoom().state().cpu_x_after_interrupt==0x10);
        scene.import_legacy_state(*native);
        expect(!scene.pan_zoom().state().cpu_x_known);
    }
    for (unsigned room=0x50;room<=0x69;++room) {
        for (unsigned routine=0;routine<4;++routine) {
            auto native=std::make_unique<MemoryBus>(*seed), reference=std::make_unique<MemoryBus>(*seed);
            native->memory[0x17]=static_cast<std::uint8_t>(room);
            native->memory[0x14]=0x10;
            reference->memory=native->memory;
            PanZoomManager pan; pan.import_legacy_state(*native);
            expect(pan.supports_setup(*native));
            const std::uint16_t entries[]{0x827E,0x8211,0x89E2,0x8609};
            if (routine==0) pan.select_room_descriptor(*native);
            if (routine==1) { RoomManager rooms; rooms.import_legacy_state(*native); pan.initialize_scene(*native,rooms); }
            if (routine==2) { SpriteMotionManager sprites; sprites.import_legacy_state(*native); pan.initialize_objects(*native,sprites); }
            if (routine==3) pan.initialize_targets(*native);
            run_rom(*reference,entries[routine]);
            compare(*native,*reference,"room/routine "+std::to_string(room)+"/"+std::to_string(routine));
        }
        auto native=std::make_unique<MemoryBus>(); load_rom(*native,argv[1]);
        native->memory[0x17]=static_cast<std::uint8_t>(room);
        native->memory[0x14]=0x10; native->memory[0xFB]=2; native->memory[0x3A]=0x90; native->memory[0x3B]=1;
        auto reference=std::make_unique<MemoryBus>(*native);
        SceneController scene; NoGameplayCalls calls;
        expect(scene.try_advance_bank_two_interrupt(*native,calls));
        run_rom(*reference,0x8010);
        compare(*native,*reference,"setup interrupt room "+std::to_string(room));
        expect(calls.count==0 && native->memory[0x14]==0x11 && native->mapped==2);
        auto exported=std::make_unique<MemoryBus>(); scene.export_legacy_state(*exported);
        for (unsigned i=0x200;i<0x400;++i) expect(exported->memory[i]==native->memory[i]);
        expect(scene.pan_zoom().state().saved_ammunition==0x190);
        SceneController resumed; resumed.restore(scene.snapshot());
        resumed.export_legacy_state(*exported);
        for (unsigned i=0x200;i<0x400;++i) expect(exported->memory[i]==native->memory[i]);
        for (unsigned i=0x4A0;i<0x4E0;++i) expect(exported->memory[i]==native->memory[i]);
        for (const unsigned i : {0,1,2,3,4,5,6,7,0x14,0x17,0x2C,0x2D,0xF9,0xFA,0x111,0x112,0x495,0x497,0x49D,0x49E})
            expect(exported->memory[i]==native->memory[i]);
        unsigned scrolling_ticks = 0;
        while (native->memory[0x14] == 0x11) {
            native->writes.clear(); reference->writes.clear();
            expect(scene.try_advance_bank_two_interrupt(*native,calls));
            run_rom(*reference,0x8010,nullptr,nullptr,0x10);
            compare(*native,*reference,"scroll interrupt room/tick "+std::to_string(room)+"/"+std::to_string(scrolling_ticks));
            ++scrolling_ticks; expect(scrolling_ticks < 30 && calls.count==0);
            if (scrolling_ticks == 1) {
                expect(native->memory[0x15] == 2);
                SceneController restored; restored.restore(scene.snapshot());
                auto resumed_bus = std::make_unique<MemoryBus>(*native);
                restored.export_legacy_state(*resumed_bus);
                for (unsigned i=0x60;i<0x9E;++i) expect(resumed_bus->memory[i]==native->memory[i]);
                for (unsigned i=0xE0;i<0xE8;++i) expect(resumed_bus->memory[i]==native->memory[i]);
                expect(resumed_bus->memory[0x15]==2);
                scene.restore(restored.snapshot());
            }
        }
        expect(scrolling_ticks==17 && native->memory[0x14]==0x12);
        native->writes.clear(); reference->writes.clear();
        expect(scene.try_advance_bank_two_interrupt(*native,calls));
        run_rom(*reference,0x8010,nullptr,nullptr,0x10);
        compare(*native,*reference,"activation interrupt room "+std::to_string(room));
        expect(native->memory[0x14]==0x13 && native->sprite_waits==1 &&
               native->elapsed_cycles==51 && native->memory[0x118]==0x10 && calls.count==0);
        // The first live frame now follows activation through native stages.
        native->writes.clear(); reference->writes.clear();
        expect(scene.try_advance_bank_two_interrupt(*native,calls));
        run_rom(*reference,0x8010,nullptr,nullptr,0x10);
        compare(*native,*reference,"first live interrupt room "+std::to_string(room));
        expect(calls.count==0 && scene.pan_zoom().state().cpu_x_known);
    }
    // Exercise every packed coordinate and the last legal object slot,
    // independently of the narrower byte values in shipped lists.
    for (const std::uint8_t type : {0x44,0x45,0x48})
    for (const unsigned count : {1u,15u})
    for (unsigned packed=0;packed<256;++packed) {
        auto native=std::make_unique<MemoryBus>(*seed);
        native->memory[0x17]=0x50;
        native->bank_two[0xB16]=0; native->bank_two[0xB17]=0xB0;
        native->bank_two[0x3000]=static_cast<std::uint8_t>(count);
        unsigned cursor=0x3001;
        for (unsigned i=0;i<count;++i) {
            native->bank_two[cursor++]=type;
            if (type==0x48) {
                for (unsigned j=0;j<5;++j) native->bank_two[cursor++]=static_cast<std::uint8_t>(i*17+j);
                native->bank_two[cursor++]=static_cast<std::uint8_t>(packed);
                for (unsigned j=0;j<3;++j) native->bank_two[cursor++]=static_cast<std::uint8_t>(0xA0+j);
            } else {
                native->bank_two[cursor++]=static_cast<std::uint8_t>(i*17);
                native->bank_two[cursor++]=static_cast<std::uint8_t>(packed);
            }
        }
        auto reference=std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native); expect(pan.supports_setup(*native));
        SpriteMotionManager sprites; sprites.import_legacy_state(*native);
        pan.initialize_objects(*native,sprites); run_rom(*reference,0x89E2);
        compare(*native,*reference,"packed coordinate / record capacity");
    }
    {
        auto native=std::make_unique<MemoryBus>(*seed);
        native->memory[0x17]=0x69; native->memory[0x4AA]=1;
        native->bank_two[0x3054]=0; // Empty list must bypass special RNG.
        auto reference=std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        SpriteMotionManager sprites; sprites.import_legacy_state(*native);
        const auto x=pan.initialize_objects(*native,sprites); std::uint8_t expected_x=0;
        run_rom(*reference,0x89E2,nullptr,&expected_x);
        compare(*native,*reference,"empty list"); expect(x==expected_x);
    }
    // Room-$69 RNG gate and both compact record variants are independent
    // of the scene's default initial variant. Sweep every RNG cursor.
    for (unsigned variant=0;variant<5;++variant)
    for (unsigned random=0;random<256;++random) {
        auto native=std::make_unique<MemoryBus>(*seed);
        native->memory[0x17]=0x69; native->memory[0x4AA]=static_cast<std::uint8_t>(variant);
        native->memory[0x108]=static_cast<std::uint8_t>(random);
        auto reference=std::make_unique<MemoryBus>(*native);
        PanZoomManager pan; pan.import_legacy_state(*native);
        SpriteMotionManager sprites; sprites.import_legacy_state(*native);
        const auto x=pan.initialize_objects(*native,sprites); std::uint8_t expected_x=0;
        run_rom(*reference,0x89E2,nullptr,&expected_x);
        compare(*native,*reference,"special RNG"); expect(x==expected_x);
    }
    for (unsigned reason=0;reason<7;++reason) {
        auto bus=std::make_unique<MemoryBus>(); load_rom(*bus,argv[1]);
        bus->memory[0x17]=0x50; bus->memory[0x14]=0x10; bus->memory[0xFB]=2;
        if (reason==0) {
            bus->memory[0x17]=0x4F;
            // This room's wrapped list index is $FE. Reject an actual
            // peripheral source without depending on its numeric room ID.
            bus->bank_two[0xC14]=0; bus->bank_two[0xC15]=0x20;
        }
        if (reason==1) bus->memory[0x14]=0x14; // Unsupported imported phase.
        if (reason==2) { bus->bank_two[0xB16]=0; bus->bank_two[0xB17]=0x20; }
        if (reason==3) bus->unavailable_prg_address=0x8B4A;
        if (reason==4) bus->memory[0x14]=0x12; // Unknown incoming X.
        if (reason==5 || reason==6) {
            bus->memory[0x14]=0x11; bus->memory[0x18]=1; bus->memory[0x19]=0xF8;
            bus->memory[0x2C]=0xB8; bus->memory[0x2D]=0x91;
            if (reason==5) bus->memory[0x2D]=0;
            if (reason==6) bus->memory[0xC75B]=bus->memory[0xC75C]=0;
        }
        const auto before=bus->memory;
        SceneController scene; NoGameplayCalls calls;
        expect(!scene.try_advance_bank_two_interrupt(*bus,calls));
        expect(bus->writes.empty() && bus->memory==before && bus->hardware_reads==0 && calls.count==0);
    }
}
