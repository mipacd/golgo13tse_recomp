#pragma once
#include "frame_runtime.hpp"
#include "checkpoint_codec.hpp"
#include <stdexcept>
namespace golgo13::native::test {
using namespace decomp;
// Vary only helper admission, holding the session entry and asset data fixed.
struct ObservedBus final : BootBus {
    NativeMemoryBus& source;const NativeCartridgeImage& image;ExecutionContract contract;
    std::uint64_t reads=0,program_reads=0;
    std::vector<std::pair<std::uint16_t,std::uint8_t>> writes;
    ObservedBus(NativeMemoryBus& bus,const NativeCartridgeImage& data,ExecutionContract mode):source(bus),image(data),contract(mode){}
    ExecutionContract execution_contract() const noexcept override{return contract;}
    const PanoramaAssets* panorama_assets(std::uint8_t bank) const noexcept override{return (source.state().mapper.program&7)==bank ? &image.panoramas() : nullptr;}
    const RoomAssets* room_assets(std::uint8_t bank) const noexcept override{return (source.state().mapper.program&7)==bank ? &image.rooms() : nullptr;}
    const RoomTileAssets* room_tile_assets(std::uint8_t bank) const noexcept override{return (source.state().mapper.program&7)==bank ? &image.room_tiles() : nullptr;}
    GameplayRules gameplay_rules() const noexcept override{return source.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override{return source.actor_viewport(room,phase,camera);}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override{return source.actor_hitbox_assets();}
    void gameplay_event(GameplayEvent event) noexcept override{source.gameplay_event(event);}
    void audio_command(AudioCommandEvent event) noexcept override{source.audio_command(event);}
    void audio_tick(const AudioSnapshot& state) noexcept override{source.audio_tick(state);}
    std::uint8_t read(std::uint16_t at) override{++reads;program_reads+=at>=0x8000;return source.read(at);}
    void write(std::uint16_t at,std::uint8_t value) override{writes.emplace_back(at,value);source.write(at,value);}
    void wait_for_vblank() override{source.wait_for_vblank();}
    void wait_for_sprite_zero_hit() override{source.wait_for_sprite_zero_hit();}
    void elapse_cpu_cycles(std::uint16_t amount) override{source.elapse_cpu_cycles(amount);}
    void present_background_band(BackgroundBand band) override{source.present_background_band(band);}
    void set_interrupts_enabled(bool value) override{source.set_interrupts_enabled(value);}
    void set_stack_pointer(std::uint8_t value) override{source.set_stack_pointer(value);}
    std::optional<std::uint8_t> read_prg_bank(std::uint8_t bank,std::uint16_t at) const override{return source.read_prg_bank(bank,at);}
    std::optional<std::uint8_t> peek_ppu_memory(std::uint16_t at) const override{return source.peek_ppu_memory(at);}
};
struct ObservedGame {
    FrameDevices display;NativeMemoryBus memory;NativeSession session;ObservedBus bus;
    ObservedGame(const std::shared_ptr<const NativeCartridgeImage>& image,const FrameCheckpoint& state,ExecutionContract contract)
        :memory(image,display),bus(memory,*image,contract){
        if(!memory.restore(state.memory) || !display.restore(state.devices))throw std::runtime_error("Invalid observed fixture");session.restore(state.session);
    }
    NativeStepResult step(std::uint8_t buttons){
        bus.writes.clear();display.begin_frame();FrameInputSource input(memory,buttons);
        const auto result=session.advance_owned_interrupt(bus,&input);
        if(result.status==NativeStepStatus::Advanced){display.finish_frame(memory);display.finish_audio();}
        return result;
    }
    std::vector<std::uint8_t> save(const NativeCartridgeImage& image) const {
        return encode_checkpoint({memory.snapshot(),session.snapshot(),display.snapshot()},image.identity());
    }
};
} // namespace golgo13::native::test

