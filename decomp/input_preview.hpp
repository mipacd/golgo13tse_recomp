#pragma once

#include "boot.hpp"
#include "scene_input.hpp"

namespace golgo13::decomp::detail {

// A preflight never samples its upstream source. Preserve an immutable frame
// contract through nested transactions; derive edges against each overlay's
// current held byte, since an earlier scene operation can clear that byte.
class PreviewInput final : public InputSource {
public:
    PreviewInput(BootBus& memory,InputSource* upstream,InputFrame fallback)
        : memory_(memory),upstream_(upstream),fallback_(fallback) {}
    std::optional<InputFrame> preview(std::uint8_t previously_held) const override {
        return upstream_ ? upstream_->preview(previously_held) : std::nullopt;
    }
    InputFrame sample() override {
        if(const auto frame=preview(memory_.read(0x10B)))return *frame;
        return fallback_;
    }
private:
    BootBus& memory_;
    InputSource* upstream_;
    InputFrame fallback_;
};

} // namespace golgo13::decomp::detail
