#include "frame_runtime.hpp"
#include "maze_world.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::string& path) {
    std::ifstream input(path,std::ios::binary);require(bool(input),"Missing maze world assets");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
struct ViewBus final : BootBus {
    NativeMemoryBus& source;const MazeWorld* world;
    std::vector<std::pair<std::uint16_t,std::uint8_t>> stores;
    std::uint64_t program_reads=0,reads=0;
    ViewBus(NativeMemoryBus& bus,const MazeWorld* data):source(bus),world(data){stores.reserve(2048);}
    ExecutionContract execution_contract() const noexcept override{return ExecutionContract::ExclusiveUpdate;}
    const MazeWorld* maze_world() const noexcept override{return world;}
    std::uint8_t read(std::uint16_t at) override{++reads;program_reads+=at>=0x8000;return source.read(at);}
    void write(std::uint16_t at,std::uint8_t value) override{stores.emplace_back(at,value);source.write(at,value);}
    void wait_for_vblank() override{source.wait_for_vblank();}
    void set_interrupts_enabled(bool value) override{source.set_interrupts_enabled(value);}
    void set_stack_pointer(std::uint8_t value) override{source.set_stack_pointer(value);}
};
bool equal(const MazeMapViewState& a,const MazeMapViewState& b) {
    return a.forward_step==b.forward_step && a.side_step==b.side_step && a.field_selectors==b.field_selectors &&
        a.cell_bytes==b.cell_bytes && a.near_fields==b.near_fields && a.far_fields==b.far_fields;
}
void stock(const std::shared_ptr<const NativeCartridgeImage>& image) {
    const auto& world=image->maze_world();const auto& program=image->program_data();
    auto a_display=std::make_unique<FrameDevices>(),b_display=std::make_unique<FrameDevices>();
    NativeMemoryBus a(image,*a_display),b(image,*b_display);NativeMemoryState initial;initial.mapper.control=0x1f;initial.mapper.program=4;
    ViewBus native(a,&world),reference(b,nullptr);unsigned queries=0,logical_cells=0;
    for(unsigned selector=0;selector<18;++selector) {
        const auto* room=world.layout(selector);require(room,"Stock world rejected a layout");
        for(unsigned y=0;y<room->height;++y)for(unsigned x=0;x<room->width;++x) {
            require(room->cell(x,y)==program[4*16384+room->identity-0x8000+y*room->width+x],"Logical grid differs from asset cells");++logical_cells;
        }
        require(!room->cell(room->width,0) && !room->cell(0,room->height),"Logical cell query crossed bounds");
        require(a.restore(initial) && b.restore(initial),"Cannot reset maze entry boundary");
        a.write(0x0501,static_cast<std::uint8_t>(selector));b.write(0x0501,static_cast<std::uint8_t>(selector));
        ViewBus native_entry(a,&world),reference_entry(b,nullptr);
        MazeRoomManager entry_native,entry_reference;
        require(entry_native.initialize_room(native_entry) && entry_reference.initialize_room(reference_entry) &&
            native_entry.stores==reference_entry.stores && a.state().cpu_ram==b.state().cpu_ram &&
            a.state().open_bus==b.state().open_bus,"Typed maze entry changed stores, palette or aliases");
        for(unsigned offset=0;offset<256;++offset)for(unsigned facing:{0u,1u,2u,3u,4u,127u,128u,255u}) {
            require(a.restore(initial) && b.restore(initial),"Cannot reset sampling boundary");
            MazeRoomState state;state.selector=static_cast<std::uint8_t>(selector);state.map_address=room->identity;
            state.width=room->width;state.height=room->height;state.grid_x=static_cast<std::uint8_t>(offset%room->width);
            state.grid_y=static_cast<std::uint8_t>(offset/room->width);state.facing=static_cast<std::uint8_t>(facing);
            MazeRoomManager n,r;n.restore(state);r.restore(state);n.export_legacy_state(native);r.export_legacy_state(reference);
            native.stores.clear();reference.stores.clear();
            const auto nr=n.try_sample_map_view(native),rr=r.try_sample_map_view(reference);
            require(nr==rr && nr==255 && native.stores==reference.stores && a.state().cpu_ram==b.state().cpu_ram &&
                a.state().open_bus==b.state().open_bus && equal(n.state().map_view,r.state().map_view) &&
                n.state().object_cursor==r.state().object_cursor && n.state().event_cell_list==r.state().event_cell_list &&
                n.state().forward_path_selector==r.state().forward_path_selector,"Native view changed lookup, ordered stores or aliases");
            ++queries;
        }
    }
    require(!native.program_reads && reference.program_reads && native.reads<reference.reads,"Pure view still fetched ROM through the bus");
    std::cout<<"Maze world: 18 layouts / "<<logical_cells<<" logical cells; "<<queries<<" byte-offset/facing views match legacy output, ordered stores and aliases; PRG reads "
        <<reference.program_reads<<" -> "<<native.program_reads<<", all source reads "<<reference.reads<<" -> "<<native.reads<<'\n';
}
void authored() {
    MazeLayout room;room.identity=1;room.width=room.height=4;room.palette=7;room.start={1,1,MazeFacing::East};
    room.sampling_window.fill(0x55);room.sampling_window[5]=0xe4; // N open, E wall, S interaction, W special.
    MazeWorld world({room},{{0,1,2,3,0,1}});
    const std::array<std::array<std::uint8_t,3>,4> expected{{{{0,3,1}},{{1,0,2}},{{2,1,3}},{{3,2,0}}}};
    for(unsigned facing=0;facing<4;++facing) {
        const auto view=world.sample(0,{1,1,static_cast<MazeFacing>(facing)});require(bool(view),"Authored pose rejected");
        require(view->view.cell_bytes[0]==0xe4 && view->view.near_fields[0]==expected[facing][0] &&
            view->view.near_fields[4]==expected[facing][1] && view->view.near_fields[8]==expected[facing][2],"Authored edge orientation is wrong");
    }
    const auto east=world.sample(0,room.start);require(east && east->offsets==std::array<std::uint8_t,12>{{5,6,7,8,1,2,3,4,9,10,11,12}},"Authored lanes are wrong");
    require(world.layout(0)->cell(1,1)==0xe4 && !world.layout(0)->cell(4,0) && !world.layout(1) &&
        world.sample(0,{255,255,MazeFacing::North}).has_value(),"Logical grid and wrapped view-window contracts were mixed");
    MazeWorld high_selectors({room},{{255,255,255,255,255,255}});
    const auto high=high_selectors.sample(0,room.start);
    require(high && high->view.near_fields[0]==3 && high->view.near_fields[4]==3 && high->view.near_fields[8]==3,
        "Large selector did not take the original six-shift branch");
    std::weak_ptr<const MazeWorld> retained;
    {
        auto shared=std::make_shared<const MazeWorld>(std::vector<MazeLayout>{room},std::array<std::uint8_t,6>{{0,1,2,3,0,1}});
        retained=shared;auto catalog=std::make_shared<const MazeLayoutCatalog>(shared);shared.reset();
        require(!retained.expired(),"Exploration failed to retain its immutable world");
        MazeSurvey survey(catalog);MazeRoomState pose;pose.selector=0;pose.map_address=1;pose.width=pose.height=4;
        pose.grid_x=pose.grid_y=1;pose.facing=1;pose.frame_state=8;
        require(survey.observe(true,pose) && survey.map().available() && survey.map().current_floor()->identity==1 &&
            catalog->accepts(survey.map()),"Authored world did not drive typed exploration");
        const auto bytes=survey.serialize();MazeSurvey restored(catalog);
        require(restored.restore(bytes.data(),bytes.size()) && restored.matches_context(true,pose),"Authored exploration did not survive portable restore");
    }
    require(retained.expired(),"World outlived all of its owners");
    require(!world.sample(0,{0,0,static_cast<MazeFacing>(4)}) && !world.sample(18,room.start),"Invalid typed facing/selector admitted");
    MazeWorld short_assets(std::vector<std::uint8_t>{});require(!short_assets.layout(0),"Short stock assets admitted");
    bool rejected=false;try {MazeWorld invalid(std::vector<MazeLayout>{},{});}catch(const std::invalid_argument&){rejected=true;}
    require(rejected,"Empty authored world admitted");
    room.width=17;rejected=false;try {MazeWorld invalid({room},{});}catch(const std::invalid_argument&){rejected=true;}
    require(rejected,"Oversized authored grid admitted");
    std::cout<<"ROM-free authored maze: exact orientation/lanes, wrapped sampling, shared exploration/portable restore/lifetime, selector branches and invalid input checks passed\n";
}
void malformed(const std::shared_ptr<const NativeCartridgeImage>& image) {
    auto changed=image->program_data();changed[4*16384+0x11cb]=0x80;changed[4*16384+0x11cc]=0xbf;
    MazeWorld crossing(changed);require(!crossing.layout(0),"Bank-crossing sampling window admitted as immutable stock data");
    auto display=std::make_unique<FrameDevices>();NativeMemoryBus bus(image,*display);NativeMemoryState initial;initial.mapper.control=0x1f;initial.mapper.program=4;
    require(bus.restore(initial) && !bus.maze_world(),"World escaped exclusive lease");ViewBus view(bus,&image->maze_world());
    const auto* room=image->maze_world().layout(0);require(room,"Missing mismatch fixture");
    MazeRoomState state;state.selector=0;state.map_address=room->identity+1;state.width=room->width;state.height=room->height;
    MazeRoomManager manager;manager.restore(state);require(!manager.try_sample_map_view(view) && view.stores.empty(),"Foreign descriptor sampled through native world");
    NativeMemoryBus copied(bus);require(!copied.maze_world(),"Copied bus acquired a world lease");
    auto altered=image->program_data();altered[4*16384+room->identity-0x8000]^=0xff;
    auto replacement=std::make_shared<const NativeCartridgeImage>(altered,image->character_data());
    require(replacement->maze_world().layout(0)->cell(0,0)!=room->cell(0,0),"Replacement assets retained stale geometry");
    bus.replace_assets(replacement);require(!bus.maze_world() && image->maze_world().layout(0)==room,"Asset replacement mutated an earlier world");
    std::cout<<"Native world: immutable sharing/replacement, descriptor rejection, bounds and lease isolation passed\n";
}
}
int main(int argc,char** argv){try {
    require(argc==2,"Expected assets directory");const std::string assets=argv[1];
    auto image=std::make_shared<const NativeCartridgeImage>(read(assets+"/prg.bin"),read(assets+"/chr.bin"));
    stock(image);authored();malformed(image);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
