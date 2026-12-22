#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace golgo13::native {
// Bounded device staging, measured in complete frames rather than interleaved
// samples. Never evict half a stereo frame. This is output history, not a save.
class PcmFrameQueue {
public:
    static constexpr unsigned capacity=16384;
    bool configure(unsigned channels) noexcept {
        if(channels!=1 && channels!=2)return false;
        channels_=channels;clear();return true;
    }
    void clear() noexcept {head_=count_=0;}
    unsigned channels() const noexcept {return channels_;}
    unsigned frames() const noexcept {return count_;}
    std::size_t append(const std::int16_t* input,std::size_t frames) noexcept {
        if(frames==0)return 0;

        // Keep only the newest frames, counting discarded input and queued
        // frames separately so a large batch need not pass through the ring.
        const auto skipped=frames>capacity ? frames-capacity : 0;
        const auto retained=static_cast<unsigned>(frames-skipped);
        const auto free_frames=capacity-count_;
        const auto evicted=retained>free_frames ? retained-free_frames : 0u;
        head_=(head_+evicted)%capacity;
        count_-=evicted;

        const auto tail=(head_+count_)%capacity;
        const auto first=std::min(retained,capacity-tail);
        input+=skipped*channels_;
        std::copy_n(input,first*channels_,data_.data()+tail*channels_);
        std::copy_n(input+first*channels_,(retained-first)*channels_,data_.data());
        count_+=retained;
        return skipped+evicted;
    }
    std::size_t read(std::int16_t* output,std::size_t frames) noexcept {
        if(frames==0)return 0;

        const auto available=static_cast<unsigned>(std::min<std::size_t>(frames,count_));
        const auto first=std::min(available,capacity-head_);
        std::copy_n(data_.data()+head_*channels_,first*channels_,output);
        std::copy_n(data_.data(),(available-first)*channels_,output+first*channels_);
        const auto missing=frames-available;
        std::fill_n(output+available*channels_,missing*channels_,std::int16_t{0});
        head_=(head_+available)%capacity;
        count_-=available;
        return missing;
    }
private:
    std::array<std::int16_t,capacity*2> data_{};
    unsigned channels_=1,head_=0,count_=0;
};
} // namespace golgo13::native
