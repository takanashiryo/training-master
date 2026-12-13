#include "game/lane_speed.hpp"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace training::lane_speed {
namespace {
template<class T> T& field(Ptr p,std::size_t offset) { return *reinterpret_cast<T*>(p+offset); }
thread_local Controller* building{};
struct Segment { float time{},bpm{}; bool stop{}; unsigned char padding[3]{}; float factor{1.f}; };
struct Vector { Ptr begin{},end{},capacity{}; };
struct alignas(16) KnobPoint { float x,distance,slam_depth; std::uint8_t flag; };
static_assert(sizeof(Segment)==16 && sizeof(Vector)==24);
static_assert(sizeof(KnobPoint)==16);
bool positive(float value) { return std::isfinite(value) && value>0.f && value<1e7f; }
bool same_coordinate(float left,float right) {
    return std::fabs(left-right)<=std::max({1.f,std::fabs(left),std::fabs(right)})*std::numeric_limits<float>::epsilon();
}
}
void Controller::configure(Layout layout) {
    layout_=layout; binding_={}; active_=borrowed_=false;
    reference_rate_=0.f; playback_scale_=1.f;
}
bool Controller::bind(Ptr world,Binding& result,const char** reason) const {
    if(reason) *reason="native functions are unavailable";
    if(!world || !layout_.build || !layout_.load || !layout_.destroy) return false;
    __try {
        Binding b; b.world=world;
        if(reason) *reason="world vtable mismatch";
        if(field<Ptr>(world,0)!=layout_.world_vtable) return false;
        b.context=field<Ptr>(world,layout_.context_offset); b.player=field<Ptr>(world,200);
        b.draw=field<Ptr>(world,248); b.chart=field<Ptr>(world,152);
        b.input=field<Ptr>(world,layout_.world.input); b.converter=field<Ptr>(world,layout_.world.converter);
        if(reason) *reason="world object graph or vtable mismatch";
        if(!b.context || !b.player || !b.draw || !b.chart || !b.input || !b.converter ||
           field<Ptr>(b.context,0)!=layout_.context_vtable || field<Ptr>(b.player,0)!=layout_.player_vtable ||
           field<Ptr>(b.draw,0)!=layout_.draw_timer_vtable || field<Ptr>(b.chart,0)!=layout_.fumen_vtable) return false;
        b.params=field<Ptr>(b.context,8); b.objects=field<Ptr>(b.player,24);
        b.calculator=field<Ptr>(b.draw,88);
        if(reason) *reason="player/display timer binding mismatch";
        if(!b.params || !b.objects || !b.calculator || field<Ptr>(b.objects,16)!=b.draw) return false;
        const Ptr range=field<Ptr>(b.draw,72);
        if(reason) *reason="display range/HiSpeed binding mismatch";
        if(!range || field<Ptr>(range,0)!=layout_.range_vtable || field<Ptr>(range,16)!=b.params) return false;
        result=b; return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Controller::read_params(const Binding& b,float* values) const {
    __try {
        std::memcpy(values,reinterpret_cast<void*>(b.params),12);
        return positive(values[0]) && positive(values[1]) && std::isfinite(values[2]) && std::fabs(values[2])<1e7f;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Controller::write_params(const Binding& b,const float* values) const {
    __try { std::memcpy(reinterpret_cast<void*>(b.params),values,12); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Controller::available(Ptr world,const char** reason) const {
    Binding b; float params[3];
    if(!bind(world,b,reason)) return false;
    if(reason) *reason="invalid HiSpeed display parameters";
    if(!read_params(b,params)) return false;
    if(reason) *reason="invalid configured Lane Speed";
    if(!positive(params[1]/params[0])) return false;
    if(reason) *reason="ready";
    return true;
}
bool Controller::rebuild(const Binding& b) {
    alignas(16) unsigned char output[120]{};
    bool made=false,ok=false;
    Controller* previous=building;
    building=this;
    __try {
        __try {
            made=layout_.build(b.input,reinterpret_cast<Ptr>(output),b.world+152,b.world+layout_.world.converter,
                               -std::numeric_limits<float>::epsilon())==reinterpret_cast<Ptr>(output);
            if(made) { layout_.load(b.objects,reinterpret_cast<Ptr>(output)); ok=true; }
        } __finally {
            building=previous;
            if(made) layout_.destroy(reinterpret_cast<Ptr>(output));
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { ok=false; }
    return ok;
}
Ptr Controller::construct_timing(Construct original,Ptr output,Ptr input,bool fixed) {
    if(building!=this || !active_) return original(output,input,fixed);
    // One segment spans negative lead-in, ordinary playback, seeks and loops.
    // Keep the original time origin to avoid unnecessary large-coordinate rounding.
    float start=0.f;
    __try {
        const auto bounds=field<Vector>(input,0);
        if(bounds.begin && bounds.end>bounds.begin) start=std::min(0.f,field<float>(bounds.begin,0));
    } __except(EXCEPTION_EXECUTE_HANDLER) { start=0.f; }
    Segment segment{start,bpm_};
    Vector uniform{reinterpret_cast<Ptr>(&segment),reinterpret_cast<Ptr>(&segment)+sizeof(segment),reinterpret_cast<Ptr>(&segment)+sizeof(segment)};
    return original(output,reinterpret_cast<Ptr>(&uniform),false);
}
bool Controller::before_update(Ptr world) {
    if(!borrowed_) return true;
    Binding current;
    if(!bind(world,current) || current.params!=binding_.params || current.world!=binding_.world) return false;
    if(!write_params(current,native_)) return false;
    borrowed_=false; return true;
}
bool Controller::apply_display(Ptr world,float scale) {
    Binding current;
    if(!bind(world,current) || current.params!=binding_.params || current.world!=binding_.world ||
       (!borrowed_ && !read_params(current,native_))) return false;
    // The native draw range divides by the multiplier in slot zero. Compensate
    // there, leaving the user's configurable HiSpeed in slot one.
    const float speed=native_[1]*scale;
    const float display[]={speed/bpm_,native_[1],speed};
    if(!positive(speed) || !positive(display[0]) || !write_params(current,display)) return false;
    borrowed_=true; return true;
}
bool Controller::after_update(Ptr world) { return !active_ || apply_display(world,playback_scale_); }
bool Controller::set_playback_rate(Ptr world,float rate) {
    if(!reference_rate_) return true;
    if(!positive(rate)) return false;
    const float scale=reference_rate_/rate;
    if(scale==playback_scale_) return true;
    if(!apply_display(world,scale)) return false;
    playback_scale_=scale;
    return true;
}
char Controller::draw_knob(Ptr world,KnobDraw original,Ptr note,const float* range) const {
    if (!borrowed_ || world!=binding_.world || playback_scale_==1.f || !layout_.knob_vtable ||
        field<Ptr>(note,0)!=layout_.knob_vtable) return original(note,range);

    auto& bounds=field<Vector>(note,32);
    if(!bounds.begin || bounds.end<=bounds.begin || bounds.end>bounds.capacity ||
       (bounds.end-bounds.begin)%sizeof(KnobPoint)) return original(note,range);
    const auto* begin=reinterpret_cast<const KnobPoint*>(bounds.begin);
    const auto* end=reinterpret_cast<const KnobPoint*>(bounds.end);
    const auto slam=[](const KnobPoint& left,const KnobPoint& right) {
        return same_coordinate(left.distance,right.distance) && !same_coordinate(left.x,right.x);
    };
    if(std::adjacent_find(begin,end,slam)==end) return original(note,range);

    // The renderer projects slam depth through the same range as travel.
    // Undo that depth scaling on a temporary point list for this draw only.
    std::vector<KnobPoint> points(begin,end);
    for(std::size_t i=1;i<points.size();++i)
        if(slam(points[i-1],points[i])) points[i].slam_depth/=playback_scale_;
    struct RestorePoints {
        Vector& bounds;
        Vector saved;
        ~RestorePoints() { bounds=saved; }
    } restore{bounds,bounds};
    const auto start=reinterpret_cast<Ptr>(points.data());
    const auto finish=start+points.size()*sizeof(KnobPoint);
    bounds={start,finish,finish};
    return original(note,range);
}
bool Controller::matches_updater(Ptr updater,bool event_interface) const {
    if(!active_ || !updater) return false;
    __try { return field<Ptr>(updater,event_interface?8:16)==binding_.params; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Controller::set_locked(Ptr world,bool locked,LaneSpeedScope scope,float rate) {
    const bool compensate=locked && scope==LaneSpeedScope::All;
    if(compensate && !positive(rate)) return false;
    if(locked==active_) {
        if(!locked || compensate==(reference_rate_>0.f)) return true;
        if(!apply_display(world,1.f)) return false;
        reference_rate_=compensate?rate:0.f;
        playback_scale_=1.f;
        return true;
    }
    Binding b;
    if(!before_update(world) || !bind(world,b)) return false;
    if(locked) {
        if(!read_params(b,native_)) return false;
        // HispUpdater keeps multiplier (+0), configured speed (+4), and actual
        // BPM/scroll-adjusted speed (+8) separately. Recover the user's reference
        // BPM from configured speed / multiplier. Keep this timing reference
        // fixed while later manual HiSpeed changes update the display multiplier.
        bpm_=native_[1]/native_[0];
        if(!positive(bpm_)) return false;
        binding_=b;
    }
    active_=locked;
    reference_rate_=compensate?rate:0.f;
    playback_scale_=1.f;
    if(!rebuild(b)) return false;
    return after_update(world);
}
void Controller::release(Ptr world) {
    before_update(world); active_=borrowed_=false; binding_={};
    reference_rate_=0.f; playback_scale_=1.f;
}
}
