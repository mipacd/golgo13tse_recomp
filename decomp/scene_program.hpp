#pragma once

#include "boot.hpp"
#include <cstdint>
#include <optional>

namespace golgo13::decomp {

enum class SceneProgramReturn : std::uint8_t { Subroutine, Interrupt };
struct SceneProgramResult {
    SceneProgramReturn route = SceneProgramReturn::Subroutine;
    std::uint8_t cpu_x = 0;
};

// Executes the known copied gameplay program as a semantic operation.
// Implementations own caller-register/input context and validate the whole
// composition before committing. Unsupported work returns nullopt without
// bus/owner/input effects; it never invokes a CPU-address fallback.
class SceneProgramExecutor {
public:
    virtual ~SceneProgramExecutor() = default;
    virtual std::optional<SceneProgramResult> execute(BootBus& bus) = 0;
};

} // namespace golgo13::decomp
