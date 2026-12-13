#include "core/pitch_shift.hpp"
#include "core/playback_rate.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace training {
namespace {
// Windowed sinc interpolation. Scaling the kernel for upward shifts filters
// out frequencies that would otherwise alias after resampling.
constexpr int lobes=8,resolution=256;
const auto kernel=[] {
    std::array<float,lobes*resolution+1> values{1.f};
    for(int i=1;i<lobes*resolution;++i) {
        const double x=i*std::numbers::pi/resolution;
        values[i]=static_cast<float>((std::sin(x)/x)*(std::sin(x/lobes)/(x/lobes)));
    }
    return values;
}();
}

void PitchShifter::reset() noexcept {
    if(filled_) history_.fill({});
    filled_=fade_=0;
    delay_limit_=high_delay;
}

PitchShifter::Frame PitchShifter::read(double lag,double cutoff) const noexcept {
    const double radius=lobes/cutoff;
    const int last=static_cast<int>(lag+radius);
    Frame result{};
    float sum=0;
    for(int i=static_cast<int>(lag-radius)+1;i<=last;++i) {
        const auto index=static_cast<int>(std::abs(lag-i)*cutoff*resolution+.5);
        const float weight=kernel[index];
        result.left+=weight*sample(i).left;
        result.right+=weight*sample(i).right;
        sum+=weight;
    }
    return {result.left/sum,result.right/sum};
}

// Match the waveform across the upcoming overlap before moving the read
// head. One normalized correlation for both channels preserves stereo phase.
void PitchShifter::start_overlap(bool rising) noexcept {
    const int from=static_cast<int>(delay_);
    const int first=rising?384:224;
    const int last=rising?832:from-112;
    const auto score=[&](int lag) {
        float product=0.f,power=1.e-12f;
        for(int i=0;i<overlap;i+=2) {
            const auto& a=sample(from-i);
            const auto& b=sample(lag-i);
            product+=a.left*b.left+a.right*b.right;
            power+=a.left*a.left+a.right*a.right+b.left*b.left+b.right*b.right;
        }
        return 2.f*product/power;
    };
    int best=first;
    float peak=score(first);
    const auto search=[&](int begin,int end) {
        for(int lag=begin;lag<=end;++lag) {
            const float value=score(lag);
            if(value>peak) { best=lag; peak=value; }
        }
    };
    search(first+1,last);
    // Only widen the search for smooth bass waveforms that do not fit a
    // full cycle in the short window. Keep percussion on the short delay.
    float energy=0,variation=0;
    for(int i=0;i<overlap;++i) {
        const auto& a=sample(from-i);
        const auto& b=sample(from-i-1);
        const float dl=a.left-b.left,dr=a.right-b.right;
        energy+=a.left*a.left+a.right*a.right;
        variation+=dl*dl+dr*dr;
    }
    if(peak<.99998f && variation<.002f*energy) {
        if(rising) search(last+1,bass_delay);
        else if(delay_limit_!=bass_delay) { delay_limit_=bass_delay; return; }
    }
    // A fractional peak avoids accumulating a tuning error on sustained notes.
    const float left=score(best-1),right=score(best+1);
    const float curvature=2*peak-left-right;
    const float correction=curvature>0.f?std::clamp(.5f*(right-left)/curvature,-.5f,.5f):0.f;
    next_delay_=delay_+(best-from)+correction;
    fade_=overlap;
    delay_limit_=!rising && next_delay_>=high_delay ? bass_delay : high_delay;
}

void PitchShifter::process(std::span<float> stereo,int semitones) noexcept {
    if(!semitones && filled_<=initial_delay) { reset(); return; }
    const double ratio=std::exp2(std::clamp(semitones,-max_pitch_semitones,max_pitch_semitones)/12.);
    // Leave transition bandwidth below the new Nyquist limit.
    const double cutoff=ratio>1. ? .93/ratio : 1.;
    // Reading faster than the writer consumes delay. Reading slower builds
    // it up. Crossfade to another point before either end of the ring.
    const double step=1.-ratio;
    for(std::size_t i=0;i+1<stereo.size();i+=2) {
        write_=(write_+1)&(capacity-1);
        history_[write_]={stereo[i],stereo[i+1]};
        // Fade in once the delay line is primed. On return to zero, fade
        // directly back to the input, then leave the rest of the bus untouched.
        if(semitones) {
            filled_=std::min(filled_+1,initial_delay+overlap);
            if(filled_<=initial_delay) { delay_=initial_delay; continue; }
        } else if(--filled_==initial_delay) { reset(); return; }
        if(!fade_ && ((step<0 && delay_<=low_delay) || (step>0 && delay_>=delay_limit_)))
            start_overlap(step<0);
        auto frame=read(delay_,cutoff);
        delay_+=step;
        if(fade_) {
            const auto next=read(next_delay_,cutoff);
            next_delay_+=step;
            const float t=1.f-static_cast<float>(--fade_)/overlap;
            const float blend=t*t*(3.f-2.f*t);
            frame.left+=blend*(next.left-frame.left);
            frame.right+=blend*(next.right-frame.right);
            if(!fade_) delay_=next_delay_;
        }
        const float wet=static_cast<float>(filled_-initial_delay)/overlap;
        stereo[i]+=wet*(frame.left-stereo[i]);
        stereo[i+1]+=wet*(frame.right-stereo[i+1]);
    }
}
}
