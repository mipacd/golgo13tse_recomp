#pragma once
#include "console_policy.hpp"
#include <array>
#include <cstdint>
#include <iosfwd>
#include <string>

namespace golgo13::native {
enum class InputAction : std::uint8_t { A,B,Select,Start,Up,Down,Left,Right,Menu,Autofire,Map,Count };
constexpr unsigned input_action_count=static_cast<unsigned>(InputAction::Count);
enum class BindingKind : std::uint8_t { None,Key,Button,AxisNegative,AxisPositive };
enum class InputDevices : std::uint8_t { Combined,Keyboard,Controller };
struct InputBinding {
    BindingKind kind=BindingKind::None;
    std::uint16_t code=0;
    bool operator==(const InputBinding& b) const noexcept {return kind==b.kind && code==b.code;}
};
struct InputProfile {
    std::array<InputBinding,input_action_count> keys{},controller{};
    InputDevices devices=InputDevices::Combined;
};
struct PhysicalInput {
    std::array<bool,512> keys{};
    std::array<bool,32> buttons{};
    std::array<std::int16_t,16> axes{};
    bool connected=false,focused=true;
};
struct MappedInput {
    std::uint16_t held=0,pressed=0;
    bool down(InputAction action) const noexcept {return (held&(1u<<static_cast<unsigned>(action)))!=0;}
    bool hit(InputAction action) const noexcept {return (pressed&(1u<<static_cast<unsigned>(action)))!=0;}
};
enum class CaptureResult { Idle,Waiting,Captured,Cancelled,Cleared,Rejected };

bool valid_input_profile(const InputProfile& profile) noexcept;
// Code tables belong to platform adapters; the core does not include SDL/KOS.
bool binding_held(const InputBinding& binding,const PhysicalInput& input) noexcept;
class InputMapper {
public:
    explicit InputMapper(InputProfile profile);
    const InputProfile& profile() const noexcept {return profile_;}
    bool replace(const InputProfile& profile) noexcept;
    void begin_capture(InputAction action,bool controller);
    bool capturing() const noexcept {return capture_;}
    CaptureResult poll_capture(const PhysicalInput&,bool cancel=false,bool clear=false);
    MappedInput sample(const PhysicalInput&);
    // Called once per game update. Menu/display refreshes never advance fire.
    std::uint8_t game_buttons(const MappedInput&,bool blocked) noexcept;
    void suppress_until_release() noexcept {release_=true;autofire_.apply(0,false,true);}
private:
    InputProfile profile_;
    ConsoleAutofire autofire_;
    std::uint16_t previous_=0;
    bool release_=false,capture_=false,armed_=false,controller_=false;
    InputAction action_=InputAction::A;
};

// Transactional versioned text format. No object bytes, pointers, device handles,
// platform paths or emulated-port bit order enter this persistence boundary.
bool read_input_profile(std::istream& stream,const std::string& platform,InputProfile& output,std::string& error);
bool write_input_profile(std::ostream& stream,const std::string& platform,const InputProfile& profile);
} // namespace golgo13::native
