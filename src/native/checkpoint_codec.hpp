#pragma once
#include "frame_runtime.hpp"
#include <string>

namespace golgo13::native {
using SaveAssetIdentity=std::array<std::uint64_t,2>;
// Optional FM state writes V12: a bounded presentation envelope around an
// unchanged V1..V11 canonical save. PSG-only writes retain their prior version.
// Standalone stock/generated runs write V7: canonical selection, component
// selectors, run clock/completion and pending portal. Ordinary games write V6.
// Version 6 appends bounded overworld exploration after the unchanged V5 prefix.
// Version 5 appends bounded maze exploration after the unchanged V4 prefix.
// Version 4 appends physical maze wall keys and the current breach-image pose
// after version 3's pulse-restart and version 2's enemy half-hit extensions.
// Versions 1-4 migrate with empty exploration; versions 1-3 with empty walls.
// Explicit little-endian fields, bounded sparse retained bytes,
// strict bool/optional tags and IEEE binary32 filter history. No platform data.
constexpr std::size_t maximum_native_save_bytes=65536;
std::vector<std::uint8_t> encode_checkpoint(const FrameCheckpoint& state,const SaveAssetIdentity& assets);
// Decodes into a temporary, leaving output unchanged on rejection. Integrity
// checks detect accidental corruption; saves are not authenticated content.
bool decode_checkpoint(const std::vector<std::uint8_t>& bytes,const SaveAssetIdentity& assets,
                       FrameCheckpoint& output,std::string& error);
} // namespace golgo13::native
