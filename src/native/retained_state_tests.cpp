#include "retained_byte_indices.hpp"
#include "audio_stack.hpp"
#include "encounter_palette.hpp"
#include "encounter_transition_buffer.hpp"
#include <algorithm>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <vector>

using namespace golgo13::decomp;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
template<unsigned Count> void indices() {
    static_assert(std::is_trivially_copyable_v<RetainedByteIndices<Count>>,"Index must have value-only copy semantics");
    RetainedByteIndices<Count> index;std::array<bool,Count> expected{};
    const auto check=[&]() {
        std::vector<unsigned> actual,wanted;
        index.for_each([&](unsigned i){actual.push_back(i);});
        for(unsigned i=0;i<Count;++i) {
            require(index.contains(i)==expected[i],"Retained membership changed");
            if(expected[i])wanted.push_back(i);
        }
        require(actual==wanted,"Retained traversal not unique/ascending/exact");
        auto copy=index;require(copy==index,"Copied index lost occupancy");
        actual.clear();copy.for_each([&](unsigned i){actual.push_back(i);});require(actual==wanted,"Copied sparse traversal changed");
    };
    check();
    // Inserting every address, including every byte/word/group boundary,
    // covers dense footprints as well as the sparse prefixes of this order.
    for(unsigned step=0;step<Count;++step) {
        const auto at=Count-1-step;index.insert(at);index.insert(at);expected[at]=true;check();
    }
    index={};expected={};
    for(unsigned i=0;i<Count;++i) {
        index={};expected={};index.insert(i);expected[i]=true;check();
    }
}
struct Bus final : BootBus {
    std::array<std::uint8_t,2048> memory{};
    std::vector<unsigned> reads,writes;
    std::uint8_t read(std::uint16_t address) override{require(address<memory.size(),"Unexpected retained read");reads.push_back(address);return memory[address];}
    void write(std::uint16_t address,std::uint8_t value) override{require(address<memory.size(),"Unexpected retained write");writes.push_back(address);memory[address]=value;}
    void wait_for_vblank() override{}
    void set_interrupts_enabled(bool) override{}
    void set_stack_pointer(std::uint8_t) override{}
};
template<class Owner> void owner(Owner& state,const std::vector<unsigned>& addresses) {
    Bus bus;state.synchronize(bus);require(bus.reads.empty(),"Empty owner read unrelated RAM");
    for(auto at=addresses.rbegin();at!=addresses.rend();++at)state.retain(*at,0);
    unsigned count=0;state.for_each_byte([&](auto,auto value){require(value==0,"Retained zero lost");++count;});
    require(count==addresses.size(),"Retained footprint lost zero entries");
    for(auto at:addresses)bus.memory[at]=static_cast<std::uint8_t>(at*29);
    state.synchronize(bus);require(bus.reads==addresses,"Synchronize changed read footprint/order");
    auto copy=state;count=0;
    copy.for_each_byte([&](auto at,auto value){require(at==addresses[count++] && value==bus.memory[at],"Copied owner changed live bytes");});
    state.export_legacy_state(bus);require(bus.writes==addresses,"Export changed write footprint/order");
}
void checks() {
    indices<1>();indices<31>();indices<32>();indices<33>();indices<184>();indices<227>();
    indices<1023>();indices<1024>();indices<1025>();indices<2048>();
    AudioStackSpillState audio;owner(audio,{0,1,31,32,1023,1024,2047});
    auto copy=audio;require(copy==audio,"Audio sparse equality changed");copy.retain(31,0);require(!(copy==audio),"Audio equality ignores retained value");
    EncounterPaletteSpill palette;owner(palette,{0x460,0x4A0,0x542});
    EncounterCaptureSpill capture;owner(capture,{0x488,0x500,0x53F});
    Bus bus;require(!palette.retain(0x543,1) && !capture.retain(0x540,1),"Invalid retained address admitted");
    bus.memory[0x461]=0x8A;require(palette.read(bus,33)==0x8A && bus.reads==std::vector<unsigned>{0x461},"Unretained palette fallback changed");
    bus.reads.clear();require(palette.read(bus,32)==0xE0 && bus.reads.empty(),"Retained palette read reached bus");
    bus.memory[0x57F]=0x71;require(capture.read(bus,319)==0x71,"Capture fallback beyond retained span changed");
    AudioStackSpillState dense;std::vector<unsigned> all(2048);std::iota(all.begin(),all.end(),0);owner(dense,all);
}
}
int main(){try{checks();std::cout<<"Retained indices: sparse/dense domains, boundaries, order, zero values, copies and bus footprints passed\n";}
catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
