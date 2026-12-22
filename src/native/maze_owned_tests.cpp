#include "capture_fixture.hpp"
#include "checkpoint_codec.hpp"
#include <iostream>

using namespace golgo13::decomp;
using namespace golgo13::native;
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::vector<std::uint8_t> read(const std::string& path) {
    std::ifstream input(path,std::ios::binary);require(bool(input),"Missing maze ownership assets");
    return {std::istreambuf_iterator<char>(input),std::istreambuf_iterator<char>()};
}
// Both paths are complete owned sessions. This view varies only the local
// helpers' admission contract, keeping the same cached event data in both.
struct ObservedBus final : BootBus {
    NativeMemoryBus& source;const MazeEventCatalog& catalog;ExecutionContract contract;
    std::uint64_t reads=0,program_reads=0,writes=0;
    ObservedBus(NativeMemoryBus& bus,const MazeEventCatalog& events,ExecutionContract mode):source(bus),catalog(events),contract(mode){}
    ExecutionContract execution_contract() const noexcept override{return contract;}
    const MazeEventCatalog* maze_event_catalog() const noexcept override{return &catalog;}
    GameplayRules gameplay_rules() const noexcept override{return source.gameplay_rules();}
    void gameplay_event(GameplayEvent event) noexcept override{source.gameplay_event(event);}
    void audio_command(AudioCommandEvent event) noexcept override{source.audio_command(event);}
    void audio_tick(const AudioSnapshot& state) noexcept override{source.audio_tick(state);}
    std::uint8_t read(std::uint16_t at) override{++reads;program_reads+=at>=0x8000;return source.read(at);}
    void write(std::uint16_t at,std::uint8_t value) override{++writes;source.write(at,value);}
    void wait_for_vblank() override{source.wait_for_vblank();}
    void wait_for_sprite_zero_hit() override{source.wait_for_sprite_zero_hit();}
    void elapse_cpu_cycles(std::uint16_t amount) override{source.elapse_cpu_cycles(amount);}
    void present_background_band(BackgroundBand band) override{source.present_background_band(band);}
    void set_interrupts_enabled(bool value) override{source.set_interrupts_enabled(value);}
    void set_stack_pointer(std::uint8_t value) override{source.set_stack_pointer(value);}
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,std::uint16_t at) const override{return source.read_prg_bank(bank,at);}
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t at) const override{return source.peek_ppu_memory(at);}
};
struct Game {
    FrameDevices display;NativeMemoryBus memory;NativeSession session;ObservedBus bus;
    Game(const std::shared_ptr<const NativeCartridgeImage>& image,const FrameCheckpoint& state,ExecutionContract contract)
        :memory(image,display),bus(memory,image->maze_events(),contract) {
        require(memory.restore(state.memory) && display.restore(state.devices),"Invalid maze ownership fixture");session.restore(state.session);
    }
    NativeStepResult step(std::uint8_t buttons) {
        display.begin_frame();FrameInputSource input(memory,buttons);
        const auto result=session.advance_owned_interrupt(bus,&input);
        if(result.status==NativeStepStatus::Advanced){display.finish_frame(memory);display.finish_audio();}
        return result;
    }
    std::vector<std::uint8_t> save(const NativeCartridgeImage& image) const {
        return encode_checkpoint({memory.snapshot(),session.snapshot(),display.snapshot()},image.identity());
    }
};
void compare(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures) {
    unsigned scenes=0,updates=0;std::uint64_t before_reads=0,after_reads=0,before_prg=0,after_prg=0;
    for(const auto& capture:captures)if(capture.checkpoint.session.scene.opening.prg_bank_shadow==4) {
        auto checked=std::make_unique<Game>(image,capture.checkpoint,ExecutionContract::AtomicAdmission);
        auto owned=std::make_unique<Game>(image,capture.checkpoint,ExecutionContract::ExclusiveUpdate);
        for(unsigned tick=0;tick<128;++tick) {
            const auto buttons=static_cast<std::uint8_t>((tick%24==0 ? 0x80 : tick%24==12 ? 0x10 : 0) | (tick%48==6 ? 1 : 0));
            const auto a=checked->step(buttons),b=owned->step(buttons);
            require(a.status==NativeStepStatus::Advanced && b.status==a.status,"Paired maze ownership stopped");
            require(checked->save(*image)==owned->save(*image) && checked->display.pixels()==owned->display.pixels() &&
                checked->display.pcm()==owned->display.pcm(),"Local admission policy changed state, display or PCM");
            ++updates;
        }
        require(checked->bus.writes==owned->bus.writes,"Local previews changed production writes");
        before_reads+=checked->bus.reads;after_reads+=owned->bus.reads;before_prg+=checked->bus.program_reads;after_prg+=owned->bus.program_reads;++scenes;
        // Explicitly exercise the expensive turn composition as well as the
        // naturally reached intermediate/idle states in the sequence above.
        auto turn=capture.checkpoint;turn.memory.cpu_ram[0x500]=0x0b;turn.session.scene.maze.frame_state=0x0b;
        auto a=std::make_unique<Game>(image,turn,ExecutionContract::AtomicAdmission);
        auto b=std::make_unique<Game>(image,turn,ExecutionContract::ExclusiveUpdate);
        require(a->step(0).status==NativeStepStatus::Advanced && b->step(0).status==NativeStepStatus::Advanced &&
            a->save(*image)==b->save(*image) && a->display.pixels()==b->display.pixels() && a->display.pcm()==b->display.pcm(),
            "Paired turn redraw changed continuation or output");
        require(a->bus.writes==b->bus.writes && b->bus.reads<a->bus.reads,"Owned turn did not remove rehearsal work");
        std::cout<<"Turn redraw "<<capture.name<<": source reads "<<a->bus.reads<<" -> "<<b->bus.reads<<"; exact save/pixels/PCM\n";
    }
    require(scenes==7 && after_reads<before_reads && after_prg<before_prg,"Native maze did not remove duplicate execution");
    std::cout<<"Paired local admission: "<<scenes<<" maze contexts / "<<updates<<" exact save/pixel/PCM updates; source reads "
        <<before_reads<<" -> "<<after_reads<<", PRG reads "<<before_prg<<" -> "<<after_prg<<"; production writes identical\n";
}
void late_failure(const std::shared_ptr<const NativeCartridgeImage>& image,const std::vector<test::CapturedScene>& captures) {
    const FrameCheckpoint* fixture=nullptr;
    for(const auto& capture:captures)if(capture.checkpoint.session.scene.opening.prg_bank_shadow==4)fixture=&capture.checkpoint;
    require(fixture,"Missing failure fixture");auto bad=*fixture;
    bad.memory.cpu_ram[0x500]=0x0b;bad.session.scene.maze.frame_state=0x0b;
    bad.memory.cpu_ram[0x520]=0;bad.session.scene.maze.ppu_upload_stub.call_opcode=0;
    auto checked=std::make_unique<Game>(image,bad,ExecutionContract::AtomicAdmission);
    auto owned=std::make_unique<Game>(image,bad,ExecutionContract::ExclusiveUpdate);
    const auto a=checked->step(0),b=owned->step(0);
    require(a.status==NativeStepStatus::Unsupported && b.status==a.status && checked->session.execution().faulted &&
        owned->session.execution().faulted,"Late stream failure was accepted");
    require(owned->bus.writes>checked->bus.writes,"Exclusive failure still rehearsed the whole redraw");
    const auto reads=owned->bus.reads,writes=owned->bus.writes;
    require(owned->step(0).status==NativeStepStatus::Unsupported && reads==owned->bus.reads && writes==owned->bus.writes,"Failed native maze retried partial work");
    auto runtime=std::make_unique<FrameRuntime>(image);TileFrame tiles;runtime->set_tile_output(&tiles,false);
    require(runtime->restore(bad),"Cannot restore structurally valid bad-stream fixture");
    const auto result=runtime->update(0);std::vector<std::uint8_t> bytes;std::string error;
    require(result.status==NativeStepStatus::Unsupported && !runtime->can_continue() && !runtime->checkpoint() &&
        !runtime->export_save(bytes,error) && !tiles.ready() && runtime->display().pcm().empty(),"Failed maze published playable output or save");
    require(runtime->restore(*fixture) && runtime->update(0).status==NativeStepStatus::Advanced,"Healthy restore did not recover failed maze");
    std::cout<<"Late redraw rejection, sticky failure/no retry, output/save exclusion and healthy recovery passed\n";
}
}
int main(int argc,char** argv){try {
    require(argc==3,"Expected assets and annotated capture fixture");const std::string assets=argv[1];
    auto image=std::make_shared<const NativeCartridgeImage>(read(assets+"/prg.bin"),read(assets+"/chr.bin"));
    const auto captures=test::captured_checkpoints(argv[2],image);compare(image,captures);late_failure(image,captures);
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
