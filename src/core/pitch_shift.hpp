#pragma once
#include <array>
#include <span>

namespace training {
// Audio-thread state for the 44.1 kHz music bus. Each input frame produces
// exactly one output frame, regardless of the selected pitch.
class PitchShifter {
public:
    void reset() noexcept;
    void process(std::span<float> stereo,int semitones) noexcept;
private:
    struct Frame { float left{},right{}; };
    static constexpr int capacity=2048,overlap=96,initial_delay=512;
    static constexpr int low_delay=192,high_delay=784,bass_delay=1600;
    std::array<Frame,capacity> history_{};
    int write_{},filled_{},fade_{};
    int delay_limit_=high_delay;
    double delay_{},next_delay_{};
    const Frame& sample(int lag) const noexcept { return history_[(write_-lag)&(capacity-1)]; }
    Frame read(double lag,double cutoff) const noexcept;
    void start_overlap(bool rising) noexcept;
};
}
