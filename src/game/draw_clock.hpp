#pragma once
#include <cstdint>

namespace training::draw_clock {
using Update=void(__fastcall*)(std::uintptr_t,float);
void update(Update original,std::uintptr_t draw,float song_seconds,float rate,std::int64_t frame_ns);
}
