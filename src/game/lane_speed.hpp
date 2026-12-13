#pragma once
#include <cstdint>
#include "core/lane_speed_scope.hpp"
#include "native/native_layout.hpp"

namespace training::lane_speed {
using Ptr=std::uintptr_t;
using Build=Ptr(__fastcall*)(Ptr,Ptr,Ptr,Ptr,float);
using Load=Ptr(__fastcall*)(Ptr,Ptr);
using Destroy=void(__fastcall*)(Ptr);
using Construct=Ptr(__fastcall*)(Ptr,Ptr,bool);
using KnobDraw=char(__fastcall*)(Ptr,const float*);
struct Layout {
    Ptr world_vtable{},context_vtable{},player_vtable{},draw_timer_vtable{},fumen_vtable{},range_vtable{};
    Build build{}; Load load{}; Destroy destroy{};
    native::WorldLayout world{};
    Ptr knob_vtable{};
    std::uint32_t context_offset{168};
};
// Game-thread owner. The chart's raw timing/notes are never modified. A native
// rebuild owns its new display objects, including the uniform timing calculator.
// Lock fixes the chart timing while manual HiSpeed changes remain live. The
// All scope also compensates for changes to the transport rate.
class Controller {
public:
    void configure(Layout);
    bool available(Ptr world,const char** reason=nullptr) const;
    bool locked() const { return active_; }
    bool set_locked(Ptr world,bool locked,LaneSpeedScope scope=LaneSpeedScope::ChartOnly,float rate=1.f);
    bool set_playback_rate(Ptr world,float rate);
    bool before_update(Ptr world);
    bool after_update(Ptr world);
    bool matches_updater(Ptr updater,bool event_interface) const;
    Ptr construct_timing(Construct original,Ptr output,Ptr input,bool fixed);
    char draw_knob(Ptr world,KnobDraw original,Ptr note,const float* range) const;
    void release(Ptr world); // World teardown: restore params without rebuilding dying notes.
private:
    struct Binding {
        Ptr world{},context{},params{},player{},objects{},draw{},calculator{},chart{},input{},converter{};
        bool operator==(const Binding&) const=default;
    };
    bool bind(Ptr world,Binding&,const char** reason=nullptr) const;
    bool read_params(const Binding&,float*) const;
    bool write_params(const Binding&,const float*) const;
    bool apply_display(Ptr world,float scale);
    bool rebuild(const Binding&);
    Layout layout_{};
    Binding binding_{};
    float native_[3]{},bpm_{},reference_rate_{},playback_scale_{1.f};
    bool active_{},borrowed_{};
};
}
