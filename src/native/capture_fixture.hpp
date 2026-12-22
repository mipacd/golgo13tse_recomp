#pragma once
// Test-only reader for the existing exported, annotated FCEUX storage fixture.
// This adopts completed storage, not an emulator beam/APU continuation.
#include "frame_runtime.hpp"
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace golgo13::native::test {
class Fixture {
public:
    explicit Fixture(const std::string& path):stream_(path,std::ios::binary) {
        check(bool(stream_),"Cannot open capture fixture");
        for(char c:std::string("G13PPU1\0",8))check(byte()==static_cast<std::uint8_t>(c),"Bad capture header");
    }
    std::uint8_t byte() {
        char c=0;check(bool(stream_.get(c)),"Truncated capture fixture");return static_cast<std::uint8_t>(c);
    }
    unsigned little(unsigned count) {
        unsigned value=0;for(unsigned i=0;i<count;++i)value|=unsigned(byte())<<(8*i);return value;
    }
    template<class T> void array(T& values){for(auto& value:values)value=byte();}
    std::string name() {
        const auto size=little(2);check(size && size<4096,"Invalid capture name");
        std::string value;for(unsigned i=0;i<size;++i)value.push_back(static_cast<char>(byte()));return value;
    }
    bool done(){return stream_.peek()==std::char_traits<char>::eof();}
private:
    static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
    std::ifstream stream_;
};
struct CapturedScene {std::string name;FrameCheckpoint checkpoint;};
inline std::vector<CapturedScene> captured_checkpoints(const std::string& path,
    std::shared_ptr<const decomp::NativeCartridgeImage> image) {
    Fixture reader(path);const auto count=reader.little(4);
    if(!count || count>256)throw std::runtime_error("Invalid capture count");
    std::vector<CapturedScene> scenes;scenes.reserve(count);
    for(unsigned i=0;i<count;++i) {
        const auto name=reader.name();const auto incoming_x=reader.byte();reader.byte();
        decomp::NativeMemoryState memory;reader.array(memory.cpu_ram);reader.array(memory.cartridge_ram);
        memory.mapper.control=reader.byte();memory.mapper.chr_zero=reader.byte();
        memory.mapper.chr_one=reader.byte();memory.mapper.program=reader.byte();
        decomp::NativePpuMemoryState video;reader.array(video.nametables);reader.array(video.palette);reader.array(video.oam);
        decomp::NativePpuRegisterState registers;
        registers.control=reader.byte();registers.mask=reader.byte();registers.status=reader.byte();registers.oam_address=reader.byte();
        registers.address=reader.little(2);registers.temporary_address=reader.little(2);
        registers.second_write=reader.byte()!=0;registers.fine_x=reader.byte();registers.read_buffer=reader.byte();
        auto display=std::make_unique<FrameDevices>();decomp::NativeMemoryBus bus(image,*display);decomp::NativeSession session;
        if(!bus.restore(memory) || !display->restore_video(video,registers))throw std::runtime_error("Invalid captured storage");
        session.adopt_machine_state(bus,incoming_x);
        scenes.push_back({name,{bus.snapshot(),session.snapshot(),display->snapshot()}});
    }
    if(!reader.done())throw std::runtime_error("Trailing capture fixture bytes");
    return scenes;
}
} // namespace golgo13::native::test
