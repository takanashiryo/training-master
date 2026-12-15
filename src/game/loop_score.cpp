#include "game/loop_score.hpp"
#include <windows.h>
#include <algorithm>
#include <cmath>

namespace training::loop_score {
namespace {
constexpr std::int64_t max_score=10'000'000;
template<class T> T& field(Ptr p,Ptr offset) { return *reinterpret_cast<T*>(p+offset); }
struct Notes { Ptr begin,end,capacity; };
bool read_notes(Ptr player,Ptr vtable,Notes& notes) {
    __try {
        if(!player || !vtable || field<Ptr>(player,0)!=vtable) return false;
        const auto objects=field<Ptr>(player,24);
        if(!objects) return false;
        notes=field<Notes>(objects,80);
        return notes.begin && notes.end>=notes.begin && notes.capacity>=notes.end &&
               (notes.end-notes.begin)%16==0 && (notes.end-notes.begin)/16<=1000000;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}
bool Controller::update(Ptr player,Ptr vtable,judgment_filter::Region region,bool paused) {
    if(!paused) completed_.reset();
    Notes notes{};
    const bool valid=region.active && std::isfinite(region.in) && std::isfinite(region.out) &&
        region.in<region.out && read_notes(player,vtable,notes);
    if(valid && region_.active && region.in==region_.in && region.out==region_.out &&
       player==player_ && notes.begin==begin_ && notes.end==end_) return true;
    points_.clear();
    completed_.reset();
    earned_=0;
    region_={};
    if(!valid) return !region.active;

    // Mirror NoteScorer's 16-byte shared_ptr array and 48-byte point spans.
    // A single hold or laser can contribute on both sides of either mark.
    __try {
        Ptr count=0;
        for(Ptr n=notes.begin;n<notes.end;n+=16) {
            judgment_filter::Points span;
            if(!judgment_filter::note_points(field<Ptr>(n,0),span)) return false;
            count+=(span.end-span.begin)/judgment_filter::point_stride;
            if(count>1000000) return false;
            for(Ptr p=span.begin;p<span.end;p+=judgment_filter::point_stride) {
                const float time=field<float>(p,0);
                if(!std::isfinite(time)) return false;
                if(time>=region.in && time<=region.out) points_.push_back({p,time});
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    std::sort(points_.begin(),points_.end(),[](const Point& a,const Point& b){return a.address<b.address;});
    region_=region;
    player_=player; player_vtable_=vtable; begin_=notes.begin; end_=notes.end;
    return true;
}
void Controller::observe(judgment_filter::Hit hit) {
    if(!region_.active || !hit.point || !hit.kind || hit.kind>10 ||
       !(hit.song_time>=region_.in && hit.song_time<=region_.out)) return;
    const auto it=std::lower_bound(points_.begin(),points_.end(),hit.point,
        [](const Point& p,Ptr address){return p.address<address;});
    if(it==points_.end() || it->address!=hit.point || it->credit>=0) return;
    // Native normal score weights (10/5/0), in half-critical units.
    it->credit=hit.kind>=3 && hit.kind<=7?2:hit.kind==2 || hit.kind==8?1:0;
    it->judged_at=hit.song_time;
    earned_+=it->credit;
}
void Controller::seek(float target,bool hold_result) {
    completed_.reset();
    if(hold_result) completed_=value();
    // Seeking across an early or late hit must allow the point to be replayed.
    for(auto& p:points_) if(p.credit>=0 && (p.time>=target || p.judged_at>=target)) {
        earned_-=p.credit;
        p.credit=-1;
    }
}
int Controller::value() const {
    if(completed_) return *completed_;
    if(points_.empty()) return 0;
    return static_cast<int>(max_score*earned_/(2*static_cast<int>(points_.size())));
}
void Controller::after_events(Ptr hud,Ptr music,Ptr player) {
    if((!region_.active && !applied_) || !hud || !music || !player || player!=player_) return;
    __try {
        // The event receiver is the secondary GameHudView interface (+8).
        if(field<Ptr>(hud,8)!=music || field<Ptr>(player,0)!=player_vtable_) return;
        const Ptr display=field<Ptr>(hud,64);
        if(!display) return;
        const Ptr table=field<Ptr>(display,0);
        // Validate both accessors for +76. HudScoreExScoreOnly uses +72
        // instead and draws EX in the large digits, so leave it untouched.
        if(!table || field<unsigned>(field<Ptr>(table,24),0)!=0xc34c5189u ||
           field<unsigned>(field<Ptr>(table,56),0)!=0xc34c418bu) return;
        int target=value();
        if(!region_.active) {
            // The native player may have sought since the last score event.
            // Restore its latest normal score once, even if it is zero.
            const auto scorer=field<Ptr>(player,72);
            if(!scorer) return;
            const auto history=field<Notes>(scorer,16);
            if(!history.begin || history.end<=history.begin || history.end>history.capacity ||
               (history.end-history.begin)%52) return;
            target=field<int>(history.end-52,24);
            if(target<0 || target>max_score) return;
        }
        // HudScore animates the displayed value at +72 toward this target.
        field<int>(display,76)=target;
        applied_=region_.active;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return; }
}
}
