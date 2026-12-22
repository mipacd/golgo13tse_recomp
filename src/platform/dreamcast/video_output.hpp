#pragma once
#include <kos.h>
#include <array>
#include <cstdint>
#include <string>

namespace golgo13::dreamcast {
enum class VideoMode : unsigned { Standard480, Anamorphic480, DreamHal720 };
// Owns scanout surfaces only. KOS/PowerVR initialization remains with the host.
// Game state, clocks, camera and input are independent of display changes.
class VideoOutput {
public:
    VideoOutput()=default;
    VideoOutput(const VideoOutput&)=delete;
    VideoOutput& operator=(const VideoOutput&)=delete;
    ~VideoOutput();
    bool set_mode(VideoMode,std::string& error);
    VideoMode mode() const noexcept {return mode_;}
    unsigned width() const noexcept {return mode_==VideoMode::DreamHal720 ? 448 : 640;}
    unsigned height() const noexcept {return mode_==VideoMode::DreamHal720 ? 704 : 480;}
    unsigned bands() const noexcept {return mode_==VideoMode::DreamHal720 ? 2 : 1;}
    std::uint32_t scanout_address() const noexcept {return addresses_[front_];}
    bool begin_band(unsigned band);
    bool finish_band();
    void finish_frame();
    void shutdown();
private:
    VideoMode mode_=VideoMode::Standard480;
    pvr_ptr_t allocation_=nullptr;
    std::array<std::uint32_t,2> addresses_{};
    unsigned front_=0,rendered_bands_=0;
    bool band_open_=false;
};
}
