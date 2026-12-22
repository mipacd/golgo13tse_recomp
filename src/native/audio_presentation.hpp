#pragma once
#include "audio_events.hpp"
#include "psg_audio.hpp"
#include "fm_music.hpp"
#include <memory>
#include <string>
#include <vector>

namespace golgo13::decomp {class NativeCartridgeImage;}
namespace golgo13::native {
// Optional, bounded presentation state. The canonical PSG continues even when
// FM is selected, so reduced builds can resume the game without an FM library.
struct AudioPresentationState {
    golgo::host::AudioRendering mode=golgo::host::AudioRendering::Nes;
    std::vector<std::uint8_t> bytes;
    bool valid() const noexcept {
        return (mode==golgo::host::AudioRendering::Ym2612 || mode==golgo::host::AudioRendering::Opl3) &&
            bytes.size()>=4 && bytes.size()<=32768;
    }
};
class AudioPresentation : public decomp::AudioDriverEvents {
public:
    virtual golgo::host::AudioRendering mode() const noexcept=0;
    // Replace presentation samples only. The supplied canonical PSG state is
    // the state immediately before this buffer; it must never be mutated.
    virtual void render(const PsgState&,std::int16_t*,std::size_t)=0;
    virtual std::shared_ptr<const AudioPresentationState> snapshot() const=0;
};
// Compiled only in the optional full-feature target. Core code calls this
// under its build guard; reduced builds neither instantiate nor link it.
std::unique_ptr<AudioPresentation> make_fm_presentation(golgo::host::AudioRendering,
    unsigned,const decomp::AudioSnapshot&,const decomp::NativeCartridgeImage&,
    const AudioPresentationState*,std::string& error);
} // namespace golgo13::native
