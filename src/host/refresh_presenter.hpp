#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace golgo::host {
// Fixed gameplay step, independent of the display clock. No SDL or machine state.
class FrameAccumulator {
public:
    int advance(double elapsed,double step,bool active,bool reset=false) {
        if (!active) { remainder_=0; alpha_=0; active_=false; return 0; }
        step_=step;
        if (reset || !active_ || elapsed<0 || elapsed>0.25) remainder_=step;
        else remainder_+=elapsed;
        active_=true;
        const int count=std::min(8,static_cast<int>(std::floor((remainder_+1e-10)/step)));
        remainder_=std::max(0.0,remainder_-count*step);
        alpha_=std::clamp(remainder_/step,0.0,1.0);
        return count;
    }
    double alpha(double since_sample=0) const {
        return active_ ? std::clamp(alpha_+std::max(0.0,since_sample)/step_,0.0,1.0) : 0.0;
    }
private:
    double remainder_=0,alpha_=0,step_=1.0/60.0;
    bool active_=false;
};

// One-frame delayed temporal interpolation. Extra images never run game logic.
// State loads, scene cuts, dimensions and pause invalidate the image history.
class FrameInterpolator {
public:
    void reset() { previous_.clear(); current_.clear(); output_.clear(); }
    void push(const std::uint32_t* pixels,int width,int height,std::uint64_t scene) {
        const auto count=static_cast<std::size_t>(width)*height;
        if (width!=width_ || height!=height_ || scene!=scene_ || current_.size()!=count) reset();
        width_=width; height_=height; scene_=scene;
        previous_.swap(current_); current_.assign(pixels,pixels+count);
    }
    const std::uint32_t* present(const std::uint32_t* latest,double alpha,bool smooth) {
        blended_=false;
        if (!smooth || previous_.empty() || previous_.size()!=current_.size()) return latest;
        const unsigned weight=static_cast<unsigned>(std::clamp(alpha,0.0,1.0)*256);
        output_.resize(current_.size());
        for (std::size_t i=0;i<output_.size();++i) {
            const auto a=previous_[i],b=current_[i];
            const auto rb=(((a&0xFF00FF)*(256-weight)+(b&0xFF00FF)*weight+0x800080)>>8)&0xFF00FF;
            const auto g=(((a&0x00FF00)*(256-weight)+(b&0x00FF00)*weight+0x008000)>>8)&0x00FF00;
            output_[i]=0xFF000000|rb|g;
        }
        blended_=weight>0 && weight<256;
        return output_.data();
    }
    bool blended() const { return blended_; }
    const std::uint32_t* latest(int& width,int& height) const {
        if (current_.empty()) return nullptr;
        width=width_; height=height_; return current_.data();
    }
private:
    int width_=0,height_=0;
    std::uint64_t scene_=0;
    bool blended_=false;
    std::vector<std::uint32_t> previous_,current_,output_;
};
}
