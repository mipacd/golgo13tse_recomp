#pragma once

#include "gameplay.hpp"

#include <stdexcept>

namespace golgo13::decomp::detail {

// Private compatibility context for signatures whose address-call arguments
// are retired. Native execution reports unsupported work through results.
// A future accidental reintroduction is an invariant failure, never a route
// back to the original CPU or an ignored failure in a release build.
class RetiredAddressCalls : public GameplayCall, public OpeningCall, public AudioCall {
public:
    void call(BootBus&, std::uint16_t) override {
        throw std::logic_error("Native execution invoked a retired address callback");
    }
};

} // namespace golgo13::decomp::detail
