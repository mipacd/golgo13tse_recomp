#include "maze_room.hpp"
#include "maze_preview_bus.hpp"
#include "ppu_stream.hpp"

#include <cassert>

namespace golgo13::decomp {
namespace {
// $9A7B is zero-page,X: the addition wraps within page zero. This is
// distinct from the 16-bit indexed sources consumed by the PPU parser.
class MazeDrawFieldSource {
public:
    explicit MazeDrawFieldSource(std::uint8_t index) : index_(index) {}
    std::uint8_t read(BootBus& bus) const {
        return bus.read(static_cast<std::uint8_t>(0x9B+index_));
    }
private:
    std::uint8_t index_;
};

// The shared parser leaves CPU-stack bookkeeping to its caller. This
// standalone drawing owner has no incoming stack context: do not admit a
// stream that can observe active JSR return bytes or their RAM mirrors.
class MazeDrawStreamBus final : public BootBus {
public:
    GameplayRules gameplay_rules() const noexcept override {return source_.gameplay_rules();}
    ActorViewport actor_viewport(std::uint8_t room,std::uint8_t phase,std::uint16_t camera) const noexcept override {return source_.actor_viewport(room,phase,camera);}
    const ActorSpawnAssets* actor_spawn_assets() const noexcept override {return source_.actor_spawn_assets();}
    const ActorHitboxAssets* actor_hitbox_assets() const noexcept override {return source_.actor_hitbox_assets();}
    explicit MazeDrawStreamBus(BootBus& source) : source_(source) {}
    bool valid() const noexcept { return valid_; }
    std::uint8_t read(std::uint16_t address) override {
        const auto storage=static_cast<std::uint16_t>(address&0x7FF);
        if (address<0x2000 && storage>=0x100 && storage<0x200) {
            valid_=false; return 0xFF;
        }
        return source_.read(address);
    }
    void write(std::uint16_t address,std::uint8_t value) override { source_.write(address,value); }
    void wait_for_vblank() override {}
    void set_interrupts_enabled(bool) override {}
    void set_stack_pointer(std::uint8_t) override {}
private:
    BootBus& source_;
    bool valid_=true;
};
}

std::optional<std::uint8_t> MazeRoomManager::upload_map_field_graphics_unchecked(BootBus& bus) {
    PpuCommandStreamParser parser;
    const auto upload=[&](std::uint16_t inline_pointer) -> std::optional<std::uint8_t> {
        MazeDrawStreamBus source(bus);
        if (!parser.upload_unchecked(source,inline_pointer) || !source.valid()) return std::nullopt;
        return parser.state().cpu_x;
    };
    const auto through_stub=[&](std::uint16_t entry) -> std::optional<std::uint8_t> {
        const auto& stub=state_.ppu_upload_stub;
        if (stub.call_opcode!=0x20 || stub.uploader!=0xC100 || stub.return_opcode!=0x60)
            return std::nullopt;
        // Publish each ROM pointer byte before entering the executable stub.
        const auto low=bus.read(entry);
        state_.ppu_upload_stub.stream=static_cast<std::uint16_t>((stub.stream&0xFF00)|low);
        bus.write(0x0523,low);
        const auto high=bus.read(entry+1);
        state_.ppu_upload_stub.stream=static_cast<std::uint16_t>(low|(high<<8));
        bus.write(0x0524,high);
        return upload(0x0523);
    };
    state_.view_overlay_cursor=0; bus.write(0x6C,0);
    std::uint8_t cpu_x=0;
    do {
        cpu_x=bus.read(static_cast<std::uint16_t>(0x9AF9+state_.view_overlay_cursor));
        const auto field=MazeDrawFieldSource(cpu_x).read(bus);
        if (field!=0) {
            state_.event_cell_key=field; bus.write(0x6A,field);
            const auto first=through_stub(static_cast<std::uint16_t>(0x9B0D+2*state_.view_overlay_cursor));
            if (!first) return std::nullopt;
            cpu_x=*first;
            if (state_.event_cell_key==3) {
                const auto second=through_stub(static_cast<std::uint16_t>(0x9B35+2*state_.view_overlay_cursor));
                if (!second) return std::nullopt;
                cpu_x=*second;
                const auto offset=bus.read(static_cast<std::uint16_t>(0x9B5D+state_.view_overlay_cursor));
                if ((offset&0x80)==0) {
                    state_.event_cell_list=static_cast<std::uint16_t>((state_.event_cell_list&0xFF00)|offset);
                    bus.write(0x60,offset);
                    const auto index=static_cast<std::uint8_t>((state_.facing&2)+offset);
                    const auto third=through_stub(static_cast<std::uint16_t>(0x9B71+index));
                    if (!third) return std::nullopt;
                    cpu_x=*third;
                }
            }
        }
        ++state_.view_overlay_cursor; bus.write(0x6C,state_.view_overlay_cursor);
    } while (state_.view_overlay_cursor<20);
    if (bus.read(0x9B)==3) {
        const auto final=upload((state_.facing&2)==0 ? 0x9AE6 : 0x9AEC);
        if (!final) return std::nullopt;
        cpu_x=*final;
    }
    import_legacy_state(bus);
    return cpu_x;
}

bool MazeRoomManager::supports_map_field_graphics(BootBus& bus) const {
    detail::MazePreviewBus memory(bus); auto preview=*this;
    return preview.upload_map_field_graphics_unchecked(memory).has_value() && memory.valid();
}

bool MazeRoomManager::supports_decorated_map_field_graphics(BootBus& bus) const {
    detail::MazePreviewBus memory(bus);
    MazeDrawStreamBus source(memory);
    PpuCommandStreamParser decoration;
    if (!decoration.upload_unchecked(source,0x9A2F) || !source.valid()) return false;
    auto preview=*this;
    return preview.upload_map_field_graphics_unchecked(memory).has_value() && memory.valid();
}

std::optional<std::uint8_t> MazeRoomManager::try_upload_map_field_graphics(BootBus& bus) {
    const bool exclusive=bus.execution_contract()==ExecutionContract::ExclusiveUpdate;
    if (!exclusive && !supports_map_field_graphics(bus)) return std::nullopt;
    const auto result=upload_map_field_graphics_unchecked(bus);
    assert(result || exclusive);
    return result;
}

bool MazeRoomManager::upload_map_field_graphics(BootBus& bus) {
    return try_upload_map_field_graphics(bus).has_value();
}

} // namespace golgo13::decomp


