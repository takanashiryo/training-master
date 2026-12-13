#include "core/pitch_shift.hpp"
#include "core/reverse_audio.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace training;
namespace {
constexpr int sample_rate=PcmClip::sample_rate;
void check(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
std::vector<float> tone(double frequency) {
    std::vector<float> audio(sample_rate*2);
    for(int i=0;i<sample_rate;++i) {
        audio[2*i]=static_cast<float>(std::sin(2*std::numbers::pi*frequency*i/sample_rate));
        audio[2*i+1]=-.5f*audio[2*i];
    }
    return audio;
}
// Measure how much of the output is coherent at the expected frequency.
double amplitude(std::span<const float> audio,double frequency) {
    double real{},imaginary{};
    constexpr int skip=sample_rate/10;
    for(int i=skip;i<sample_rate;++i) {
        const double phase=2*std::numbers::pi*frequency*i/sample_rate;
        real+=audio[2*i]*std::cos(phase);
        imaginary+=audio[2*i]*std::sin(phase);
    }
    return 2*std::hypot(real,imaginary)/(sample_rate-skip);
}
void check_tempo(int semitones) {
    // Eight short bursts at 120 BPM, split across unrelated callback boundaries.
    constexpr int beat=sample_rate/2,burst=sample_rate/25;
    std::vector<float> audio(8*beat*2);
    const auto signal=tone(440);
    for(int i=0;i<8;++i) std::copy_n(signal.begin(),burst*2,audio.begin()+i*beat*2);
    PitchShifter shifter;
    std::span<float> remaining=audio;
    while(!remaining.empty()) {
        const auto frames=std::min<std::size_t>(remaining.size()/2,257);
        shifter.process(remaining.first(frames*2),semitones);
        remaining=remaining.subspan(frames*2);
    }
    for(int i=0;i<8;++i) {
        const auto start=audio.begin()+i*beat*2;
        const auto loud=[](float x){return std::abs(x)>.3f;};
        constexpr int tolerance=sample_rate/50;
        check(std::any_of(start,start+tolerance*2,loud),"a beat was skipped or delayed by over 20 ms");
        check(std::none_of(start+(burst+tolerance)*2,start+beat*2,loud),"audio drifted into the rest between beats");
    }
}
}
int main() {
    try {
        const auto original=tone(440);
        PitchShifter shifter;
        check_tempo(-12);
        check_tempo(12);
        for(auto [semitones,hz]:{std::pair{12,880.}, {-12,220.}, {1,466.1638}, {-7,293.6648}, {0,440.}}) {
            auto audio=original;
            shifter.reset();
            shifter.process(audio,semitones);
            if(!semitones) check(audio==original,"zero pitch must preserve PCM exactly");
            const double level=amplitude(audio,hz);
            std::cout<<semitones<<" semitones, "<<hz<<" Hz amplitude "<<level<<'\n';
            check(level>.9 && level<1.1,"shifted A4 must stay in tune");
            for(int i=0;i<sample_rate;++i)
                check(audio[2*i+1]==-.5f*audio[2*i],"stereo channels must remain aligned");
        }
        for(int shift:{-12,12}) {
            auto bass=tone(55);
            shifter.reset();
            shifter.process(bass,shift);
            check(amplitude(bass,shift>0?110.:27.5)>.9,"sustained bass notes must stay in tune");
        }
        // The waveform should stay continuous as the slider passes through zero.
        shifter.reset();
        auto live=original;
        const auto middle=sample_rate; // half a second of interleaved stereo
        shifter.process(std::span(live).first(middle),7);
        shifter.process(std::span(live).subspan(middle),0);
        for(int i=middle;i<middle+512;i+=2)
            check(std::abs(live[i]-live[i-2])<.15f,"returning to original pitch must avoid a sudden waveform jump");
        check(std::equal(live.begin()+middle+512,live.end(),original.begin()+middle+512),
              "returning to zero must bypass all processing after the transition");
        shifter.reset();
        auto high=tone(16000);
        shifter.process(high,12);
        check(amplitude(high,12100)<.01,"ultrasonic content must not fold back into the audible band");
        shifter.reset();
        std::vector<float> silence(4096);
        shifter.process(silence,12);
        check(std::all_of(silence.begin(),silence.end(),[](float x){return x==0.f;}),
              "a seek must discard all pre-seek audio");
        auto clip=std::make_shared<PcmClip>();
        clip->samples=original;
        ReversePlayer reverse;
        reverse.start(clip,1,.5f);
        auto reversed=original;
        check(reverse.render(reversed,12) && amplitude(reversed,440)>.9,
              "one octave up must double the pitch of half-speed reverse audio");
        check(std::abs(reverse.position()-.5)<1.e-6,"reverse cursor must advance at the selected rate");
        reverse.pause(true);
        reverse.render(silence,12);
        check(std::all_of(silence.begin(),silence.end(),[](float x){return x==0.f;}),
              "paused reverse playback must be silent immediately");
        return 0;
    } catch(const std::exception& error) { std::cerr<<error.what()<<'\n'; return 1; }
}
