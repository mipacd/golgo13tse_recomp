#pragma once

#include "boot.hpp"
#include <array>
#include "retained_byte_indices.hpp"

namespace golgo13::decomp {

enum class SubstreamStackOperation : std::uint8_t { Call, Return };

// RAM written by a substream stack or command descriptor outside the
// driver's named owners. The historical class/field name is retained.
// Retain a sparse footprint without allocating or copying unrelated RAM into
// a save. Ordinary $07C0-$07FF stack bytes remain AudioSnapshot::call_stack.
class AudioStackSpillState {
public:
    void retain(std::uint16_t canonical_address, std::uint8_t value) noexcept;
    void synchronize(BootBus& bus);
    void export_legacy_state(BootBus& bus) const;
    bool operator==(const AudioStackSpillState& other) const noexcept;
    template<class Visitor> void for_each_byte(Visitor&& visitor) const {
        if (!has_bytes_) return;
        written_.for_each([&](unsigned address){visitor(static_cast<std::uint16_t>(address),values_[address]);});
    }
private:
    std::array<std::uint8_t, 0x800> values_{};
    RetainedByteIndices<0x800> written_{};
    bool has_bytes_ = false;
};

} // namespace golgo13::decomp
