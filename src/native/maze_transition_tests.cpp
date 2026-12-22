#include "frame_runtime.hpp"
#include "maze_transition.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <utility>
using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::string& path) {
    std::ifstream file(path,std::ios::binary);require(bool(file),"Missing maze transition assets");
    return {std::istreambuf_iterator<char>(file),std::istreambuf_iterator<char>()};
}
unsigned byte(const std::vector<std::uint8_t>& data,unsigned at){return data.at(4*16384+at-0x8000);}
unsigned word(const std::vector<std::uint8_t>& data,unsigned at){return byte(data,at)|byte(data,at+1)<<8;}
// Independent transcription of the original destination routines, driven by
// the asset's handler table rather than the new catalog's action descriptions.
MazeArrival original(unsigned target,std::uint8_t selector,MazePose pose,bool fall) {
    unsigned destination=selector;
    if(!fall) {
        switch(target) {
        case 0x8c5c:pose.x=5;pose.y=0;destination=2;break;
        case 0x8c6b:pose.x=4;pose.y=4;destination=0;break;
        case 0x8c81:destination=5;break;case 0x8c86:destination=4;break;
        case 0x8c8b:destination=3;break;case 0x8c90:destination=1;break;
        case 0x8c95:destination=7;break;case 0x8c9a:destination=6;break;
        case 0x8c9f:destination=8;break;case 0x8ca4:destination=10;break;
        case 0x8ca9:pose.y=0;destination=11;break;case 0x8cb3:destination=9;break;
        case 0x8cb8:pose.y=4;destination=16;break;
        case 0x8ccb:pose.x=0;--pose.y;destination=15;break;
        case 0x8ce1:pose.x=2;++pose.y;destination=13;break;
        case 0x8cee:pose.x=2;pose.y=3;destination=17;break;
        case 0x8cfd:pose.x=3;pose.y=5;destination=15;break;
        default:return {selector,pose}; // No-op or a campaign room handoff.
        }
        pose.facing=static_cast<MazeFacing>((static_cast<unsigned>(pose.facing)+2)&3);
    } else switch(target) {
    case 0xa745:destination=2;++pose.x;pose.y=static_cast<std::uint8_t>(pose.y-4);break;
    case 0xa759:destination=3;break;
    case 0xa762:++destination;break;
    case 0xa768:++destination;[[fallthrough]];
    case 0xa76b:++destination;pose.x=1;--pose.y;break;
    case 0xa779:destination=17;pose.x=1;pose.y=0;break;
    default:break;
    }
    return {static_cast<std::uint8_t>(destination),pose};
}
struct TransitionBus final : BootBus {
    NativeMemoryBus& source;const MazeTransitionCatalog* catalog;
    std::vector<std::pair<std::uint16_t,std::uint8_t>> stores;
    std::uint64_t program_reads=0;
    TransitionBus(NativeMemoryBus& bus,const MazeTransitionCatalog* data):source(bus),catalog(data){stores.reserve(256);}
    const MazeTransitionCatalog* maze_transitions() const noexcept override {return catalog;}
    std::uint8_t read(std::uint16_t at) override {program_reads+=at>=0x8000;return source.read(at);}
    void write(std::uint16_t at,std::uint8_t value) override {stores.emplace_back(at,value);source.write(at,value);}
    void wait_for_vblank() override {source.wait_for_vblank();}
    void set_interrupts_enabled(bool value) override {source.set_interrupts_enabled(value);}
    void set_stack_pointer(std::uint8_t value) override {source.set_stack_pointer(value);}
};
void check(const std::shared_ptr<const NativeCartridgeImage>& image) {
    const auto& catalog=image->maze_transitions();const auto& program=image->program_data();
    auto ad=std::make_unique<FrameDevices>(),bd=std::make_unique<FrameDevices>();
    NativeMemoryBus a(image,*ad),b(image,*bd);NativeMemoryState initial;initial.mapper.control=31;initial.mapper.program=4;
    TransitionBus native(a,&catalog),reference(b,nullptr);unsigned cases=0;
    require(!a.maze_transitions(),"Transition catalog exposed outside an update");
    for(unsigned kind=0;kind<2;++kind)for(unsigned index=0;index<256;++index) {
        const auto* decision=kind ? catalog.fall(static_cast<std::uint8_t>(index)) : catalog.interaction(static_cast<std::uint8_t>(index));
        const unsigned masked=index&127;
        if(masked>=(kind ? 18u : 22u)){require(!decision,"Invalid transition admitted");continue;}
        require(decision && decision->compatibility_handler==word(program,(kind ? 0xa721 : 0x8c2f)+2*masked),"Destination decoding changed handler projection");
        if(!kind) {
            const auto target=decision->compatibility_handler;
            const auto expected=target==0x8c78 ? 2 : target==0x8cc2 ? 23 : target==0x8cd8 ? 26 : -1;
            require(expected<0 ? !decision->transition.campaign_room : decision->transition.campaign_room==expected,"Campaign exit changed destination");
        }
        for(unsigned x:{0u,1u,127u,255u})for(unsigned y:{0u,1u,127u,255u})for(unsigned facing:{0u,1u,2u,3u,127u,128u,255u}) {
            const auto selector=static_cast<std::uint8_t>(kind ? index : 13);
            const MazePose pose{static_cast<std::uint8_t>(x),static_cast<std::uint8_t>(y),static_cast<MazeFacing>(facing)};
            const auto result=decision->transition.arrive(selector,pose),expected=original(decision->compatibility_handler,selector,pose,kind!=0);
            require(result.selector==expected.selector && result.pose.x==expected.pose.x && result.pose.y==expected.pose.y && result.pose.facing==expected.pose.facing,
                "Typed arrival differs from original destination");
            require(a.restore(initial) && b.restore(initial),"Cannot restore destination boundary");
            MazeRoomState state;state.selector=selector;state.grid_x=pose.x;state.grid_y=pose.y;state.facing=static_cast<std::uint8_t>(facing);
            state.interaction_index=static_cast<std::uint8_t>(index);
            MazeRoomManager n,r;n.restore(state);r.restore(state);n.export_legacy_state(native);r.export_legacy_state(reference);
            native.stores.clear();reference.stores.clear();
            const auto nr=kind ? n.apply_visual_event_destination(native) : n.apply_interaction_destination(native);
            const auto rr=kind ? r.apply_visual_event_destination(reference) : r.apply_interaction_destination(reference);
            require(nr && nr==rr && native.stores==reference.stores && a.state().cpu_ram==b.state().cpu_ram &&
                a.state().open_bus==b.state().open_bus && n.state().selector==r.state().selector && n.state().grid_x==r.state().grid_x &&
                n.state().grid_y==r.state().grid_y && n.state().facing==r.state().facing,"Typed destination changed state, stores or final latch");
            ++cases;
        }
    }
    for(unsigned i=0;i<256;++i)require(catalog.graphic_flags(static_cast<std::uint8_t>(i))==byte(program,0xa0fe + i),"Interaction graphic flags changed");
    require(native.program_reads<reference.program_reads,"Native transitions still read handler tables");
    std::cout<<cases<<" arrivals: original coordinate/facing results and ordered stores/RAM/latch match; PRG reads "<<reference.program_reads<<" -> "<<native.program_reads<<'\n';
    auto bad=program;bad[4*16384+0xc18]=0;MazeTransitionCatalog invalid_prefix(bad);
    require(!invalid_prefix.interaction(0) && invalid_prefix.fall(0),"Bad interaction prefix admitted or invalidated falls");
    bad=program;bad[4*16384+0xc2f]=0;MazeTransitionCatalog invalid_target(bad);
    require(!invalid_target.interaction(0) && invalid_target.interaction(1),"Bad pointer invalidated an unrelated destination");
    bad=program;bad[4*16384+0x2721]=0;MazeTransitionCatalog invalid_fall(bad);
    require(!invalid_fall.fall(0) && invalid_fall.fall(1),"Bad fall pointer admitted");
    MazeTransitionCatalog empty({});require(!empty.interaction(0) && !empty.fall(0),"Truncated transition assets admitted");
    // Authored transformations have no dependency on handler addresses or assets.
    MazeTransition authored;authored.room={MazeCoordinateChange::Kind::Set,3};authored.room_steps=1;
    authored.x={MazeCoordinateChange::Kind::Set,2};authored.y={MazeCoordinateChange::Kind::Add,255};authored.reverse_facing=true;
    const auto arrival=authored.arrive(0,{5,0,MazeFacing::North});
    require(arrival.selector==3 && arrival.pose.x==2 && arrival.pose.y==255 && arrival.pose.facing==MazeFacing::South,"Authored transition failed");
    auto replacement=std::make_shared<const NativeCartridgeImage>(std::vector<std::uint8_t>(131072),image->character_data());
    a.replace_assets(replacement);NativeMemoryBus copy(a);
    require(!a.maze_transitions() && !copy.maze_transitions() && !replacement->maze_transitions().interaction(0) && image->maze_transitions().interaction(0),
        "Replacement/copy leaked a transition lease or retained stale catalog");
}
}
int main(int argc,char** argv) {try {
    require(argc==2,"Expected assets directory");const std::string assets=argv[1];
    check(std::make_shared<const NativeCartridgeImage>(read(assets+"/prg.bin"),read(assets+"/chr.bin")));
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
