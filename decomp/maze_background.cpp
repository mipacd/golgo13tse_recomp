#include "maze_room.hpp"

namespace golgo13::decomp {
namespace {
constexpr std::uint16_t template_address = 0x99AE;

// A transient plan for $9975, not persistent scene state. The template is
// immutable mapped PRG: PPU writes cannot change its command bytes. At a
// command boundary, repeating Y therefore proves nontermination exactly.
class MazeBackgroundPlan {
public:
    static std::optional<MazeBackgroundPlan> read(BootBus& bus) {
        MazeBackgroundPlan plan;
        std::array<bool,256> visited{};
        std::uint8_t cursor=0;
        for (;;) {
            if (visited[cursor]) return std::nullopt;
            visited[cursor]=true;
            const auto command=bus.read(template_address+cursor);
            if (command==0) return plan;
            ++cursor; // INY wraps before the first data read.
            const bool repeat=(command&0x80)!=0;
            auto count=static_cast<std::uint8_t>(command&0x7F);
            if (repeat && count==0) count=0x80;
            plan.commands_[plan.size_++]={cursor,count,repeat};
            cursor=static_cast<std::uint8_t>(cursor+(repeat ? 1 : count));
        }
    }

    std::uint8_t upload(BootBus& bus, std::uint8_t incoming_x) const {
        bus.read(0x2002);
        bus.write(0x2006,0x20);
        bus.write(0x2006,0);
        for (std::size_t index=0;index<size_;++index) {
            const auto& command=commands_[index];
            auto cursor=command.data_offset;
            if (command.repeat) {
                const auto tile=bus.read(template_address+cursor);
                for (unsigned count=0;count<command.count;++count) bus.write(0x2007,tile);
            } else {
                for (unsigned count=0;count<command.count;++count) {
                    const auto tile=bus.read(template_address+cursor);
                    ++cursor; // Each literal LDA uses the byte-wrapped Y.
                    bus.write(0x2007,tile);
                }
            }
        }
        // An immediate zero leaves incoming X untouched. Every nonempty
        // command exhausts its DEX loop, so any other finite stream leaves 0.
        return size_==0 ? incoming_x : 0;
    }
private:
    struct Command {
        std::uint8_t data_offset=0, count=0;
        bool repeat=false;
    };
    std::array<Command,256> commands_{};
    std::size_t size_=0;
};
}

bool MazeRoomManager::supports_view_background_template(BootBus& bus) const {
    return MazeBackgroundPlan::read(bus).has_value();
}

std::optional<std::uint8_t> MazeRoomManager::try_upload_view_background_template(
    BootBus& bus, std::uint8_t incoming_x) {
    const auto plan=MazeBackgroundPlan::read(bus);
    if (!plan) return std::nullopt;
    return plan->upload(bus,incoming_x);
}

bool MazeRoomManager::upload_view_background_template(BootBus& bus) {
    return try_upload_view_background_template(bus,0).has_value();
}

} // namespace golgo13::decomp
