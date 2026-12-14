#pragma once
#include <array>
#include <chrono>
#include <cstdint>

namespace training { struct Preferences; }

namespace training::judgement_monitor {
struct Totals {
    std::array<std::uint64_t,7> counts{};
    double average_ms{},absolute_average_ms{};
    std::uint64_t timed_hits{};
};
enum class TimingWindow { Standard, WideFx, HoldHead };
struct Press {
    std::chrono::steady_clock::time_point time{};
    float offset{};
    unsigned column{};
    TimingWindow window{};
};
struct Snapshot : Totals {
    bool available{},colors_swapped{},s_critical_enabled{true};
    // Real-time afterimages are transient, independent of the chart history.
    std::array<Press,64> recent{};
    std::size_t next_press{};
};
void set_available(bool available);
void set_colors_swapped(bool swapped);
void set_s_critical_enabled(bool enabled);
void reset();
// Discard judgments after the chart cursor, preserving the current UI options.
void restore(float position);
// `kind` is the native JudgeType. Offset is signed seconds, input means a
// manual chip or hold head, excluding subsequent ticks and automatic misses.
void record(unsigned kind,float offset,bool input,float position=0.f,TimingWindow window=TimingWindow::Standard);
void observe_native(std::uintptr_t result,float position=0.f,std::uintptr_t note=0,bool automatic=false);
Snapshot snapshot();

// The center of the scale is 0. Early and late run to -10 and +10.
float tick_position(const Press& press);
float opacity(float age_seconds);
float default_bottom(const Preferences& options);
bool draw_options(Preferences& value);
void draw(bool playing,bool overlay_visible);
}
