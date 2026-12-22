#pragma once

#include "cpu_data_source.hpp"

namespace golgo13::decomp::detail {

// A script's indirect CPU pointer is retained verbatim. Only the effective
// address is resolved through NES RAM mirroring, after 16-bit addition.
using PanZoomScriptSource = CpuDataSource;

} // namespace golgo13::decomp::detail
