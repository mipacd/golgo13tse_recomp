#include "ppu_stream.hpp"
#include "maze_room.hpp"
#include "ppu_stream_oracle.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace golgo13::decomp;
namespace {
bool same(const PpuStreamState& a,const PpuStreamState& b) {
    return a.cursor==b.cursor && a.inline_return==b.inline_return &&
        a.ppu_control==b.ppu_control && a.cpu_x==b.cpu_x && a.packets==b.packets;
}
void require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}
struct Memory final : BootBus {
    std::array<std::uint8_t,65536> bytes{};
    std::vector<std::pair<std::uint16_t,std::uint8_t>> writes;
    unsigned status_reads=0, other_io_reads=0;
    std::vector<std::uint8_t> ppu_samples;
    unsigned ppu_data_reads=0;
    std::uint8_t read(std::uint16_t address) override {
        if (address<0x2000) address &= 0x7FF;
        if (address==0x2002) return static_cast<std::uint8_t>(0x80 + 13*status_reads++);
        if (address>=0x2000 && address<0x6000) ++other_io_reads;
        if (address==0x2007) {
            const auto index=ppu_data_reads++;
            if (!ppu_samples.empty()) return ppu_samples[index % ppu_samples.size()];
        }
        return bytes[address];
    }
    void write(std::uint16_t address,std::uint8_t value) override {
        if (address<0x2000) address &= 0x7FF;
        bytes[address]=value; writes.emplace_back(address,value);
    }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
};

// Execute the actual fixed-bank parser, including $C170's stack-relative
// inline-word reads. CPU-stack bookkeeping uses a private overlay and is
// omitted from bus comparisons, as in the semantic interrupt oracles.
std::uint8_t original(Memory& bus, std::uint16_t inline_pointer, std::uint16_t entry=0xC100) {
    return golgo13::test::run_original_ppu(bus, inline_pointer, entry);
}

void compare(const Memory& a,const Memory& b,const std::string& label) {
    require(a.bytes==b.bytes && a.writes==b.writes && a.status_reads==b.status_reads &&
        a.other_io_reads==b.other_io_reads && a.ppu_data_reads==b.ppu_data_reads,label+" differs from ROM");
}
void byte(Memory& bus,std::uint16_t address,std::uint8_t value) {
    bus.bytes[address<0x2000 ? address&0x7FF : address]=value;
}
void pointer(Memory& bus,std::uint16_t inline_pointer,std::uint16_t stream) {
    byte(bus,inline_pointer,static_cast<std::uint8_t>(stream));
    byte(bus,std::uint16_t(inline_pointer+1),static_cast<std::uint8_t>(stream>>8));
}
void packet(Memory& bus,std::uint16_t stream,std::uint8_t control,std::uint8_t high=0x20) {
    byte(bus,stream,high); byte(bus,std::uint16_t(stream+1),0xEF);
    byte(bus,std::uint16_t(stream+2),control);
    const unsigned size=(control&0x40)!=0 ? 1 : (control&63)==0 ? 64 : control&63;
    for (unsigned i=0;i<size;++i) byte(bus,std::uint16_t(stream+3+i),std::uint8_t(i*13+0x31));
    byte(bus,std::uint16_t(stream+3+size),0xFF);
}
void check(Memory bus,std::uint16_t inline_pointer,const std::string& label) {
    auto reference=bus;
    PpuCommandStreamParser parser;
    require(parser.can_upload(bus,inline_pointer),label+" preflight rejected");
    require(bus.writes.empty() && bus.status_reads==0 && bus.other_io_reads==0,label+" preview escaped");
    require(parser.try_upload(bus,inline_pointer),label+" rejected");
    const auto x=original(reference,inline_pointer);
    compare(bus,reference,label);
    require(parser.state().cursor==(bus.bytes[0] | (bus.bytes[1]<<8)) && parser.state().cpu_x==x,
        label+" typed result differs");
    require(parser.state().packets+1==bus.status_reads && parser.state().ppu_control==bus.bytes[0xFF] &&
        parser.state().inline_return==(bus.bytes[5] | (bus.bytes[6]<<8)),label+" scratch result differs");
    const auto state=parser.state(); PpuCommandStreamParser restored; restored.restore(state);
    require(same(restored.state(),state),
        label+" snapshot differs");
}
}

int main(int argc,char** argv) {
    require(argc==2,"ROM argument required");
    Memory seed;
    std::ifstream rom(argv[1],std::ios::binary);
    rom.seekg(16+7*16384); rom.read(reinterpret_cast<char*>(seed.bytes.data()+0xC000),16384);
    require(bool(rom),"cannot read fixed ROM bank");
    rom.seekg(16+4*16384); rom.read(reinterpret_cast<char*>(seed.bytes.data()+0x8000),16384);
    require(bool(rom),"cannot read maze ROM bank");
    unsigned compared=0;
    unsigned rejected_prefix=0;
    for (unsigned control=0;control<256;++control)
    for (const std::uint8_t high : {0x20,0x3F})
    for (const std::uint16_t stream : {0x600,0x6FC,0x6000}) {
        auto bus=seed; bus.bytes[0xFF]=0xB3;
        pointer(bus,0x500,stream); packet(bus,stream,std::uint8_t(control),high);
        check(bus,0x500,"packet "+std::to_string(control)+"/"+std::to_string(stream)); ++compared;
    }
    for (const std::uint16_t stream : {0,1,5,6,0xFC,0xFD,0xFF,0x800,0x806,0x8FC,0x1800,0x6000,0x7FFC}) {
        auto bus=seed; bus.bytes[0xFF]=0xF0;
        packet(bus,stream,1); pointer(bus,0x500,stream);
        // The inline convention and cursor stores deliberately replace
        // some headers/terminators at these shared scratch addresses.
        check(bus,0x500,"RAM alias "+std::to_string(stream)); ++compared;
    }
    {
        auto bus=seed; pointer(bus,0x500,0xFC); packet(bus,0xFC,0x81);
        bus.bytes[0xFF]=0xF0;
        check(bus,0x500,"PPUCTRL aliases payload"); ++compared;
    }
    {
        auto bus=seed; bus.bytes[0xFFFF]=0x80; bus.bytes[0]=0;
        bus.bytes[0x8080]=0xFF;
        check(bus,0xFFFF,"inline word wraps into newly written low pointer"); ++compared;
    }
    {
        auto bus=seed; pointer(bus,0x500,0xFFFC); packet(bus,0xFFFC,1);
        bus.bytes[2]=1; bus.bytes[3]=0x5A; bus.bytes[4]=0xFF;
        check(bus,0x500,"stream wraps into pointer scratch"); ++compared;
    }
    for (const std::uint16_t inline_pointer : {0,1,5,6,7,0x800}) {
        auto bus=seed; packet(bus,0x600,0x81); pointer(bus,inline_pointer,0x600);
        bus.bytes[4]=0xFF;
        check(bus,inline_pointer,"inline alias "+std::to_string(inline_pointer)); ++compared;
    }
    for (unsigned packets : {255u,256u,257u,511u,1024u,4096u}) {
        auto bus=seed; pointer(bus,0x500,0x6000);
        for (unsigned i=0;i<packets;++i) packet(bus,std::uint16_t(0x6000+4*i),0x41);
        check(bus,0x500,"long finite stream "+std::to_string(packets)); ++compared;
    }
    {
        auto bus=seed;
        // Deliberately overwrite the ROM-data windows for a rejection-only
        // fixture: there is no terminator, even in mirrored RAM. No ROM
        // instruction comparison is claimed for this synthetic address map.
        constexpr std::array<std::uint8_t,4> pattern{{0x20,0,0x41,0x33}};
        for (unsigned address=0;address<0x800;++address) bus.bytes[address]=pattern[address&3];
        for (unsigned address=0x6000;address<65536;++address) bus.bytes[address]=pattern[address&3];
        pointer(bus,0x505,0x6000); // Return scratch $0504 has no terminator bit.
        const auto before=bus.bytes; PpuCommandStreamParser parser;
        const PpuStreamState state{0x1234,0x5678,0xA0,0xA7,3}; parser.restore(state);
        require(!parser.try_upload(bus,0x505) && bus.bytes==before && bus.writes.empty() &&
            bus.status_reads==0 && bus.other_io_reads==0 && same(parser.state(),state),
            "unterminated stream was committed");
        // On an isolated execution, rejection must occur after the former
        // 256-packet ceiling, without any source I/O read escaping.
        auto isolated=bus; PpuCommandStreamParser probe;
        require(!probe.upload_unchecked(isolated,0x505) && probe.state().packets>256 &&
            probe.state().packets<=0xC000/4 && isolated.other_io_reads==0,
            "source-address bound did not terminate the stream");
        rejected_prefix=probe.state().packets;
    }
    for (const std::uint16_t source : {0,0xFC,0x6000}) {
        auto bus=seed; packet(bus,source,1); pointer(bus,0x523,source);
        bus.bytes[0x520]=0x20; bus.bytes[0x521]=0; bus.bytes[0x522]=0xC1; bus.bytes[0x525]=0x60;
        bus.bytes[0x502]=4;
        auto reference=bus;
        MazeRoomManager maze; maze.import_legacy_state(bus);
        require(maze.advance_drawing_request(bus),"maze upload rejected");
        const auto x=original(reference,0x7FFF,0x9049);
        compare(bus,reference,"maze source "+std::to_string(source));
        require(maze.state().drawing_cpu_x==x && maze.state().object_cursor==(bus.bytes[0] | (bus.bytes[1]<<8)),
            "maze typed upload result differs"); ++compared;
    }
    {
        auto bus=seed;
        const std::array<std::uint8_t,10> command{{0x20,0,2,0xAA,0xBB,0x80,0xFF,0x41,0x33,0xFF}};
        for (unsigned i=0;i<command.size();++i) bus.bytes[0x54A+i]=command[i];
        bus.bytes[0x502]=3; bus.bytes[0xFF]=0xB6;
        auto reference=bus; MazeRoomManager maze; maze.import_legacy_state(bus);
        require(maze.advance_drawing_request(bus),"finite repeated job rejected");
        const auto x=original(reference,0x7FFF,0x9049);
        compare(bus,reference,"finite repeated job with shared counter/terminator");
        require(maze.state().drawing_cpu_x==x,"repeated-job outgoing X differs"); ++compared;
    }
    for (const std::uint8_t control : {0x41,0xC1})
    for (unsigned tile=0;tile<256;++tile)
    for (const std::uint8_t high : {0x20,0x3F,0xFF}) {
        auto bus=seed; bus.bytes[0x502]=2;
        bus.bytes[0x54A]=high; bus.bytes[0x54B]=0xFE; bus.bytes[0x54C]=control;
        bus.bytes[0xFF]=0xB2;
        bus.ppu_samples={static_cast<std::uint8_t>(tile ^ 0xA5),static_cast<std::uint8_t>(tile)};
        auto reference=bus; MazeRoomManager maze; maze.import_legacy_state(bus);
        require(maze.advance_drawing_request(bus),"single-tile repeat readback rejected");
        const auto x=original(reference,0x7FFF,0x9049);
        compare(bus,reference,"single-tile readback "+std::to_string(control)+"/"+std::to_string(tile));
        require(bus.ppu_data_reads==2 && bus.bytes[0x54D]==tile && bus.bytes[0x54E]==0xFF &&
            maze.state().drawing_cpu_x==x && maze.state().ppu_work_stream[3]==tile,
            "readback dummy/data/typed result differs");
        ++compared;
    }
    const auto check_readback = [&](Memory bus, const std::string& label) {
        auto reference=bus; MazeRoomManager maze; maze.import_legacy_state(bus);
        require(maze.advance_drawing_request(bus),label+" rejected");
        const auto x=original(reference,0x7FFF,0x9049);
        compare(bus,reference,label);
        require(maze.state().drawing_cpu_x==x &&
            maze.state().object_cursor==(bus.bytes[0] | (bus.bytes[1]<<8)) &&
            maze.state().ppu_inline_return_address==0x9076,label+" typed result differs");
        const unsigned count=(bus.bytes[0x54C]&63)==0 ? 64 : bus.bytes[0x54C]&63;
        require(bus.ppu_data_reads==count+1,label+" sampled production PPU in preview");
        for (unsigned i=0;i<count;++i)
            require(maze.state().ppu_work_stream[3+i]==bus.bytes[0x54D+i],label+" typed tile differs");
        ++compared;
    };
    const auto readback_fixture = [&](std::uint8_t control, std::uint8_t first, std::uint8_t second) {
        auto bus=seed; bus.bytes[0x502]=2; bus.bytes[0xFF]=0xB2;
        bus.bytes[0x54A]=0x20; bus.bytes[0x54B]=0xFE; bus.bytes[0x54C]=control;
        const unsigned count=(control&63)==0 ? 64 : control&63;
        bus.ppu_samples.push_back(static_cast<std::uint8_t>(first ^ 0xA5)); // Dummy, not tile zero.
        for (unsigned i=0;i<count;++i) bus.ppu_samples.push_back(i%2==0 ? first : second);
        // A known negative suffix bounds every possible unknown-header or
        // unknown-control interpretation, including a 64-byte literal leap.
        for (unsigned i=0;i<68;++i) bus.bytes[0x54E + count+i]=0xFF;
        return bus;
    };
    for (unsigned control=0;control<256;++control) {
        if ((control&0x40)==0) continue;
        for (unsigned tile=0;tile<256;++tile) {
            auto bus=readback_fixture(static_cast<std::uint8_t>(control),static_cast<std::uint8_t>(tile),
                static_cast<std::uint8_t>(tile*37+11));
            check_readback(std::move(bus),"symbolic repeat "+std::to_string(control)+"/"+std::to_string(tile));
        }
    }
    for (const std::uint8_t control : {0x42,0xC2})
    for (unsigned first=0;first<256;++first)
    for (unsigned second=0;second<256;++second)
        check_readback(readback_fixture(control,static_cast<std::uint8_t>(first),static_cast<std::uint8_t>(second)),
            "exhaustive two-tile readback "+std::to_string(control)+"/"+std::to_string(first)+"/"+std::to_string(second));
    for (unsigned mirror=0;mirror<3;++mirror)
    for (const std::uint8_t control : {0x42,0xC2})
    for (const std::uint8_t shadow : {0,0x80})
    for (const std::uint8_t tile : {0,0x7F,0x80,0xFF}) {
        auto bus=readback_fixture(control,static_cast<std::uint8_t>(tile ^ 0xA5),tile);
        bus.bytes[0xFF]=shadow; bus.bytes[0x550]=0x41; bus.bytes[0x551]=0x33;
        const unsigned target=mirror==1 ? 0x805 : 0x800;
        const unsigned last=target-64;
        unsigned cursor=0x552;
        const unsigned first_span=4+(last-cursor)%4;
        bus.bytes[cursor]=0x20; bus.bytes[cursor+1]=0;
        bus.bytes[cursor+2]=static_cast<std::uint8_t>(first_span-3);
        for (unsigned i=3;i<first_span;++i) byte(bus,static_cast<std::uint16_t>(cursor+i),0x33);
        cursor+=first_span;
        for (;cursor<last;cursor+=4) packet(bus,static_cast<std::uint16_t>(cursor),0x41);
        packet(bus,static_cast<std::uint16_t>(last),61); // Payload crosses scratch without using it as headers.
        if (mirror==0) { bus.bytes[2]=0x41; bus.bytes[3]=0xAB; bus.bytes[4]=0xFF; }
        if (mirror==1) { bus.bytes[7]=0x41; bus.bytes[8]=0xAB; bus.bytes[9]=0xFF; }
        if (mirror==2) {
            bus.bytes[2]=0x3F; // $0800 -> $0842 -> $0882 -> $08C2 -> $08FF.
            for (unsigned address : {0x42u,0x82u,0xC2u}) {
                bus.bytes[address]=0x20; bus.bytes[address+1]=0;
                bus.bytes[address+2]=address==0xC2 ? 0xBA : 0x3D;
            }
            bus.bytes[0x101]=0x41; bus.bytes[0x102]=0x33; bus.bytes[0x103]=0xFF;
        }
        check_readback(std::move(bus),"symbolic mirrored scratch "+std::to_string(mirror)+"/"+
            std::to_string(control)+"/"+std::to_string(shadow)+"/"+std::to_string(tile));
    }
    for (const std::uint8_t control : {0x40,0x42,0x7F,0xC0,0xC2,0xFF}) {
        auto bus=seed; bus.bytes[0x502]=2; bus.bytes[0x54C]=control;
        MazeRoomManager maze; maze.import_legacy_state(bus); const auto before=bus.bytes;
        require(!maze.advance_drawing_request(bus),"unknown repeat readback admitted");
        require(bus.bytes==before && bus.writes.empty() && bus.ppu_data_reads==0 &&
            bus.status_reads==0 && maze.state().stage==2,"rejected readback changed state");
    }
    for (const std::uint16_t source : {0x1FFF,0x2000,0x2002,0x4016,0x5FFF}) {
        auto bus=seed; pointer(bus,0x500,source); const auto before=bus.bytes;
        PpuCommandStreamParser parser; const PpuStreamState state{0x1234,0x5678,0xA0,0xA7,3}; parser.restore(state);
        require(!parser.try_upload(bus,0x500),"I/O stream admitted");
        require(bus.bytes==before && bus.writes.empty() && bus.status_reads==0 && bus.other_io_reads==0 &&
            same(parser.state(),state),"rejected stream changed state");
    }
    for (const std::uint16_t inline_pointer : {0x1FFF,0x2000}) {
        auto bus=seed; const auto before=bus.bytes; PpuCommandStreamParser parser;
        require(!parser.try_upload(bus,inline_pointer) && bus.bytes==before && bus.writes.empty() &&
            bus.status_reads==0 && bus.other_io_reads==0,"I/O inline word was committed");
    }
    std::cout << compared << " PPU parser/drawing cases matched ROM; 14 atomic rejections passed\n";
    std::cout << "Unterminated source reached " << rejected_prefix << " packets before I/O rejection\n";
    return 0;
}
