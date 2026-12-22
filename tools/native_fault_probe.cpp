// Development-only isolation of a saved maze-resume rejection. The full-frame
// result is authoritative; the individual drawing stages deliberately omit
// the interrupt prefix and are localization aids, not an equivalence test.
#include "frame_runtime.hpp"
#include <fstream>
#include <iostream>
using namespace golgo13::native;using namespace golgo13::decomp;
std::vector<std::uint8_t> bytes(const std::string& p){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error(p);return {std::istreambuf_iterator<char>(f),{}};}
struct Bus final : BootBus {
    NativeMemoryBus& source;const NativeCartridgeImage& image;
    Bus(NativeMemoryBus& s,const NativeCartridgeImage& i):source(s),image(i){}
    ExecutionContract execution_contract() const noexcept override{return ExecutionContract::ExclusiveUpdate;}
    const MazeWorld* maze_world() const noexcept override{return &image.maze_world();}
    const MazeEventCatalog* maze_event_catalog() const noexcept override{return &image.maze_events();}
    const MazeTransitionCatalog* maze_transitions() const noexcept override{return &image.maze_transitions();}
    std::uint8_t read(std::uint16_t at) override{return source.read(at);}
    void write(std::uint16_t at,std::uint8_t v) override{source.write(at,v);}
    void wait_for_vblank() override{source.wait_for_vblank();}
    void wait_for_sprite_zero_hit() override{source.wait_for_sprite_zero_hit();}
    void elapse_cpu_cycles(std::uint16_t v) override{source.elapse_cpu_cycles(v);}
    void set_interrupts_enabled(bool v) override{source.set_interrupts_enabled(v);}
    void set_stack_pointer(std::uint8_t v) override{source.set_stack_pointer(v);}
    void present_background_band(BackgroundBand v) override{source.present_background_band(v);}
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t b,std::uint16_t a) const override{return source.read_prg_bank(b,a);}
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t a) const override{return source.peek_ppu_memory(a);}
};
int main(int argc,char** argv){try{
    if(argc!=3)throw std::runtime_error("Expected assets/save");
    auto image=std::make_shared<const NativeCartridgeImage>(bytes(std::string(argv[1])+"/prg.bin"),bytes(std::string(argv[1])+"/chr.bin"));
    auto game=std::make_unique<FrameRuntime>(image);std::string error;if(!game->import_save(bytes(argv[2]),error))throw std::runtime_error(error);
    const auto saved=*game->checkpoint();std::cout<<"Full frame status="<<unsigned(game->update(16).status)<<'\n';
    if(saved.session.scene.maze.frame_state!=0x1D && saved.session.scene.maze.frame_state!=0x1E)
        throw std::runtime_error("Expected a maze-resume frame");
    auto display=std::make_unique<FrameDevices>();NativeMemoryBus memory(image,*display);
    if(!memory.restore(saved.memory) || !display->restore(saved.devices))throw std::runtime_error("restore");
    Bus bus(memory,*image);display->begin_frame();MazeRoomManager maze;maze.restore(saved.session.scene.maze);
    const auto dump=[&](){const auto& s=maze.state();std::cout<<"maze="<<unsigned(s.selector)<<" frame="<<unsigned(s.frame_state)<<" size="<<unsigned(s.width)<<','<<unsigned(s.height)<<" pose="<<unsigned(s.grid_x)<<','<<unsigned(s.grid_y)<<','<<unsigned(s.facing)<<" map="<<std::hex<<s.map_address<<std::dec<<'\n';};
    dump();std::cout<<"resume support="<<maze.supports_native_resume_view_frame(bus)<<'\n';
    maze.select_frame_handler(bus);maze.begin_resume_view_frame(bus);dump();
    std::cout<<"map sample="<<maze.sample_map_view(bus)<<'\n';
    std::cout<<"view support="<<maze.supports_native_view_builder(bus)<<'\n';
    std::cout<<"background="<<maze.upload_view_background_template(bus)<<'\n';
    std::cout<<"decoration="<<maze.upload_view_decoration_stream(bus)<<'\n';
    std::cout<<"fields="<<maze.upload_map_field_graphics(bus)<<'\n';
    std::cout<<"edges="<<maze.upload_view_edge_details(bus)<<'\n';
    AudioSequenceManager audio;audio.import_legacy_state(bus);
    std::cout<<"audio1="<<unsigned(audio.advance_mapped_tick(bus,4))<<'\n';
    std::cout<<"audio2="<<unsigned(audio.advance_mapped_tick(bus,4))<<'\n';
    maze.import_legacy_state(bus);std::cout<<"icons="<<maze.draw_grenade_charge_icons(bus)<<'\n';
    std::cout<<"overlays="<<maze.upload_view_overlays(bus)<<'\n';
    std::cout<<"interaction="<<maze.update_view_interaction(bus)<<'\n';
    std::cout<<"strips="<<maze.copy_view_nametable_strips(bus)<<'\n';
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
