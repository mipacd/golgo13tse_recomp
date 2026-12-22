#pragma once
#include "frame_runtime.hpp"
#include <filesystem>

namespace golgo13::native {
// Desktop file policy only. Console hosts provide their own storage and reuse
// FrameRuntime's portable byte format. Does not own the game or wall clock.
class NativeFileSaves {
public:
    NativeFileSaves(FrameRuntime& game,std::filesystem::path directory):game_(game),directory_(std::move(directory)){}
    bool exists(unsigned slot) const;
    bool save(unsigned slot,std::string& error);
    bool load(unsigned slot,std::string& error);
private:
    FrameRuntime& game_;
    std::filesystem::path directory_;
    std::filesystem::path path(unsigned slot) const;
};
} // namespace golgo13::native
