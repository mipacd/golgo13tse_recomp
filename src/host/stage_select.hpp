#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace golgo::host {
struct ActEntry {
    const char* title;
    std::uint8_t opening_room;
    std::uint8_t sound_variant;
    std::uint8_t packed_scroll = 0;
    std::uint8_t spawn = 0x77;
    // Act 12 starts inside the story sequence reached from the preceding
    // maze exit. Its later return consumes that exit's saved view plan.
    bool restore_maze_plan=false;
};

// Act boundaries come from the primary title events at $D883, not the
// hidden checkpoint selector at $FE8C. Act 5 begins at room $22 / scroll 3.
inline constexpr std::array<ActEntry, 13> acts{{
    {"THE IRON CURTAIN", 0x00, 0x00},
    {"THE MOVING TARGET", 0x09, 0x02},
    {"RIVER OF NO RETURN", 0x0A, 0x05, 0, 0x43},
    {"A FAREWELL TO ARMS", 0x12, 0x06},
    {"SPARTACUS", 0x22, 0x08, 0x30, 0xAC},
    {"THE THIRD MAN", 0x1F, 0x0B, 0, 0x63},
    {"SLEEPING BEAUTY", 0x30, 0x0C},
    {"ALL ABOUT EVE", 0x36, 0x0C},
    {"APOCALYPSE NOW", 0x3C, 0x0D},
    {"FROM HERE TO ETERNITY", 0x40, 0x0D},
    {"THE GODFATHER", 0x42, 0x0D},
    {"IN THE TWILIGHT", 0x44, 0x0E, 0, 0x77, true},
    {"AND THERE WERE NONE", 0x49, 0x0F}
}};

// Portable launch state. Zero means no request in a save; 1-13 identify a
// boot request; 14-26 are requests waiting for scene initialization.
// Invalid restores leave the existing request untouched.
class ActLaunchRequest {
public:
    bool request(unsigned index) {
        if (index >= acts.size()) return false;
        act_ = index;
        preparing_ = false;
        return true;
    }
    std::optional<unsigned> pending() const { return act_; }
    bool preparing_scene() const { return preparing_; }
    void prepare_scene() { if (act_) preparing_ = true; }
    void clear() { act_.reset(); preparing_ = false; }
    std::uint8_t serialized() const {
        return act_ ? static_cast<std::uint8_t>(*act_ + 1 + (preparing_ ? acts.size() : 0)) : 0;
    }
    bool restore(std::uint8_t value) {
        if (value > acts.size()*2) return false;
        if (value) { act_ = (value-1) % acts.size(); preparing_ = value > acts.size(); }
        else clear();
        return true;
    }
private:
    std::optional<unsigned> act_;
    bool preparing_ = false;
};

// Machine adapter for the playable backend. Call only at a frame boundary;
// the host's restart service owns the complete CPU/PPU/APU/mapper reset.
bool stage_select_supported();
bool start_act(unsigned index, bool (*restart)(char*, std::size_t), std::string& error);
} // namespace golgo::host
