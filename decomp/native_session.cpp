#include "native_session.hpp"
#include "native_memory_bus.hpp"
#include "native_startup.hpp"

#include <stdexcept>

namespace golgo13::decomp {
namespace {
// The scene's import routines read game RAM, with no physical CPU access.
// This local adapter cannot be reused to run a semantic frame on hardware.
class StartupRamView final : public BootBus {
public:
    explicit StartupRamView(const NativeMemoryState& state) : state_(state) {}
    std::uint8_t read(std::uint16_t address) override {
        if (address>=0x2000) throw std::logic_error("startup import requested non-RAM data");
        return state_.cpu_ram[address&0x7FF];
    }
    void write(std::uint16_t,std::uint8_t) override { reject(); }
    void wait_for_vblank() override { reject(); }
    void wait_for_sprite_zero_hit() override { reject(); }
    void elapse_cpu_cycles(std::uint16_t) override { reject(); }
    void set_interrupts_enabled(bool) override { reject(); }
    void set_stack_pointer(std::uint8_t) override { reject(); }
private:
    const NativeMemoryState& state_;
    [[noreturn]] static void reject() { throw std::logic_error("startup RAM view is read only"); }
};
}

bool NativeSession::adopt_startup(const NativeMachine& machine, const NativeStartup& startup) {
    if (startup.state().phase!=NativeStartupPhase::Ready ||
        machine.state().phase!=NativeCyclePhase::Ready) return false;
    StartupRamView view(machine.memory().state());
    SceneController scene;
    scene.import_legacy_state(view);
    scene_=scene;
    execution_={true,startup.state().cpu.x,0};
    return true;
}

ResetResult NativeSession::power_on(BootBus& bus) {
    const auto reset = reset_entry(bus);
    scene_ = SceneController{};
    scene_.import_legacy_state(bus);
    execution_ = {true, reset.cpu_x, 0};
    return reset;
}

void NativeSession::adopt_machine_state(BootBus& bus, std::uint8_t incoming_cpu_x,
    std::uint64_t completed_interrupts) {
    scene_ = SceneController{};
    scene_.import_legacy_state(bus);
    execution_ = {true, incoming_cpu_x, completed_interrupts};
}

NativeStepResult NativeSession::advance_interrupt(BootBus& bus, InputSource* input,
    PausePeripheralSource* peripheral) {
    if (!execution_.initialized)
        return {NativeStepStatus::NotStarted, std::nullopt};
    if (execution_.faulted)
        return {NativeStepStatus::Unsupported, std::nullopt};
    const auto result = scene_.try_advance_interrupt(bus, execution_.cpu_x, input, peripheral);
    if (!result)
        return {NativeStepStatus::Unsupported, std::nullopt};
    execution_.cpu_x = result->cpu_x;
    ++execution_.completed_interrupts;
    return {NativeStepStatus::Advanced, result};
}

NativeStepResult NativeSession::advance_owned_interrupt(BootBus& bus, InputSource* input,
    PausePeripheralSource* peripheral) {
    if (!execution_.initialized) return {NativeStepStatus::NotStarted, std::nullopt};
    if (execution_.faulted) return {NativeStepStatus::Unsupported, std::nullopt};
    // Mark before entering game code, so exceptions cannot leave a resumable
    // partially committed session. Successful completion clears the marker.
    execution_.faulted=true;
    const auto result=scene_.advance_owned_interrupt(bus,execution_.cpu_x,input,peripheral);
    if (!result) return {NativeStepStatus::Unsupported,std::nullopt};
    execution_.cpu_x=result->cpu_x;
    ++execution_.completed_interrupts;
    execution_.faulted=false;
    return {NativeStepStatus::Advanced,result};
}
NativeStepResult NativeSession::advance_owned_interrupt(NativeMemoryBus& bus,InputSource* input,
    PausePeripheralSource* peripheral) {
    if(!execution_.initialized)return {NativeStepStatus::NotStarted,std::nullopt};
    if(execution_.faulted)return {NativeStepStatus::Unsupported,std::nullopt};
    // A different session must not enter memory already leased by an update.
    if(bus.interrupt_context_){execution_.faulted=true;return {NativeStepStatus::Unsupported,std::nullopt};}
    NativeMemoryBus::InterruptScope context(bus,execution_.cpu_x);
    return advance_owned_interrupt(static_cast<BootBus&>(bus),input,peripheral);
}

NativeSessionSnapshot NativeSession::snapshot() const noexcept {
    return {execution_, scene_.snapshot()};
}
bool NativeSession::prepare_act_choice(BootBus& bus,std::uint8_t room) {
    if(!execution_.initialized || execution_.faulted || execution_.completed_interrupts!=0)return false;
    scene_.prepare_act_choice(bus,room);return true;
}
bool NativeSession::prepare_maze_entry(BootBus& bus,std::uint8_t selector) {
    return execution_.initialized && !execution_.faulted && execution_.completed_interrupts==0 &&
        scene_.prepare_maze_entry(bus,selector);
}
bool NativeSession::finish_act_choice(BootBus& bus,ActStartRequest request,const MazeWorld* world) {
    return execution_.initialized && !execution_.faulted && execution_.completed_interrupts==1 && scene_.finish_act_choice(bus,request,world);
}

void NativeSession::restore(const NativeSessionSnapshot& snapshot) noexcept {
    scene_.restore(snapshot.scene);
    execution_ = snapshot.execution;
}

} // namespace golgo13::decomp
