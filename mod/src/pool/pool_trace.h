// A small record of each shot of an online pool game, so that the two PCs can be compared afterwards: see
// tools/pool_trace_diff.cpp. Numbers only: no names, addresses or codes.
#pragma once
#include <string>
#include "pool_online.h"
namespace pool {
namespace trace {
std::string FileName(const Record& r);                  // the same on both PCs
std::string Text(const Record& r);
} // namespace trace
} // namespace pool
