#include "game/draw_clock.hpp"
#include <algorithm>
#include <cmath>

namespace training::draw_clock {
namespace {
float seconds(std::int64_t nanoseconds) { return static_cast<float>(nanoseconds)*1e-9f; }
}

void update(Update original,std::uintptr_t draw,float song_seconds,float rate,std::int64_t frame_ns) {
    if(rate==1.f || rate<=0.f || !std::isfinite(rate) || frame_ns<=0 || !std::isfinite(song_seconds)) {
        original(draw,song_seconds);
        return;
    }

    auto& calibration=*reinterpret_cast<const float**>(draw+24);
    auto& invalidate=*reinterpret_cast<std::uint8_t*>(draw+40);
    auto& previous=*reinterpret_cast<std::int64_t*>(draw+48);
    auto& next=*reinterpret_cast<std::int64_t*>(draw+56);
    const auto song_ns=static_cast<std::int64_t>(static_cast<double>(song_seconds)*1'000'000'000.);
    auto display_ns=song_ns+static_cast<std::int64_t>(static_cast<double>(frame_ns)*rate);
    // As a rate drop shortens the lookahead, ease its excess out while the
    // visible clock still advances. A backward song sample can rebase directly.
    if(song_ns>previous) display_ns=std::max(display_ns,next+(song_ns-previous)/2);

    // The reset branch rounds to the refresh interval before computing the BPM
    // range center. Borrow a calibration that makes it use the same timestamp
    // that every other DrawTimer consumer will read after the callback.
    const auto native_ns=static_cast<std::int64_t>(song_seconds*1'000'000'000.f);
    const auto native_display_ns=native_ns-native_ns%frame_ns+frame_ns;
    const float adjusted_calibration=(seconds(display_ns)+*calibration)-seconds(native_display_ns);
    {
        struct RestoreCalibration {
            const float*& slot;
            const float* saved;
            ~RestoreCalibration() { slot=saved; }
        } restore{calibration,calibration};
        calibration=&adjusted_calibration;
        invalidate=1;
        original(draw,song_seconds);
    }
    previous=song_ns;
    next=display_ns;
    // The next native update can rebase its clock when scaled playback ends.
    invalidate=1;
}
}
