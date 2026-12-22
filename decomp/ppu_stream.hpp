#pragma once

#include "boot.hpp"

#include <cstdint>

namespace golgo13::decomp {

// Semantic results of fixed $C100/$C170. CPU-stack bookkeeping remains
// the caller's responsibility, as with the existing PPU bus interface.
struct PpuStreamState {
    std::uint16_t cursor = 0; // $00/$01
    std::uint16_t inline_return = 0; // $05/$06, before skipping the word
    std::uint8_t ppu_control = 0; // $FF
    std::uint8_t cpu_x = 0; // final LDX $2002
    std::uint16_t packets = 0;
};

// Some callers cannot supply the live CPU call-stack bytes. Reject that
// source range in those contexts, including its internal-RAM mirrors.
enum class PpuStreamSourcePolicy : std::uint8_t { AllowStackRam, RejectStackRam };

class PpuCommandStreamParser {
public:
    const PpuStreamState& state() const noexcept { return state_; }
    void restore(const PpuStreamState& state) noexcept { state_ = state; }
    // Execute on isolated mirrored RAM. No hardware reads/writes escape,
    // and neither the manager state nor the production RAM changes.
    bool can_upload(BootBus& bus, std::uint16_t inline_pointer,
                    PpuStreamSourcePolicy policy = PpuStreamSourcePolicy::AllowStackRam) const;
    bool try_upload(BootBus& bus, std::uint16_t inline_pointer,
                    PpuStreamSourcePolicy policy = PpuStreamSourcePolicy::AllowStackRam);
    // Compatibility entry for callers whose enclosing frame is admitted
    // separately. A false result may follow writes; use try_upload otherwise.
    bool upload_unchecked(BootBus& bus, std::uint16_t inline_pointer,
                          PpuStreamSourcePolicy policy = PpuStreamSourcePolicy::AllowStackRam);
private:
    PpuStreamState state_{};
};

} // namespace golgo13::decomp
