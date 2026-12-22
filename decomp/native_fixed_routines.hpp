#pragma once

#include "native_cpu_cycles.hpp"

namespace golgo13::decomp {

enum class NativeFixedRoutine : std::uint8_t {
    MapperControl, MapperCharacterZero, MapperCharacterOne, MapperProgram,
    PpuControl, PpuMask, TransferSprites, RestoreScroll, UploadPalette, PollControllers
};
enum class NativeRoutineResult : std::uint8_t { Complete, Interrupt, ControlTransfer, Unsupported };

// Timed fixed-bank device helpers, entered after the caller's real JSR.
// CPU and device state remain in their owners; no callback or interpreter.
// Complete includes the actual outer RTS target in CPU state. A damaged
// inner return produces ControlTransfer at that exact instruction boundary.
class NativeFixedBankRoutines {
public:
    explicit NativeFixedBankRoutines(NativeCpuCycles& cpu) : cpu_(cpu) {}
    static bool supports(const NativeMemoryBus& memory, NativeFixedRoutine routine);
    static std::uint16_t entry(NativeFixedRoutine routine) noexcept;
    NativeRoutineResult run(NativeFixedRoutine routine);

private:
    friend class NativeStartup;
    friend class NativeInterruptController;
    NativeCpuCycles& cpu_;
    void serial_mapper_write();
    void set_video_register();
    void transfer_sprites();
    void restore_scroll();
    void upload_palette();
    void begin_palette();
    void end_palette();
    void poll_controllers();
    void read_controller_port();
};

} // namespace golgo13::decomp
