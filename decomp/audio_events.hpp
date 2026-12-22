#pragma once

#include <cstdint>

namespace golgo13::decomp {

struct AudioSnapshot;

// A decoded command, after its complete descriptor has been admitted and
// installed. Bits 0..3 identify music/low-priority voices; bits 4..7 identify
// the corresponding high-priority effects. Command zero stops all eight.
struct AudioCommandEvent {
    std::uint8_t command=0;
    std::uint8_t voices=0;
};

// Optional audio presentation boundary. Consumers need neither CPU addresses
// nor instruction hooks. The snapshot is borrowed for this call only. Preview
// execution never publishes events. Callbacks must not reenter the game.
// This interface owns no game state and adds no dependency on an FM library.
struct AudioDriverEvents {
    virtual ~AudioDriverEvents()=default;
    virtual void command_started(AudioCommandEvent) noexcept=0;
    virtual void tick_completed(const AudioSnapshot&) noexcept=0;
};

} // namespace golgo13::decomp
