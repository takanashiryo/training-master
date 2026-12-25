#pragma once
#include "game/song_visuals.hpp"
#include "native/native_layout.hpp"
#include "native/pe_image.hpp"
#include <string>
#include <string_view>

namespace training::native {
// A code entry records the first eight bytes at this exact RVA, little endian.
// The guard detects a modified entry. It is never used to search for another.
enum class PointKind { Code, Writable, Vtable, Vtable2, Table };
struct Point {
    std::uint32_t rva{};
    std::uint64_t entry{};
};
struct Points {
#define TM_SYMBOL(name, kind) Point name{};
#include "native/profile_symbols.inc"
    Point knob_note_vtable{},knob_render{};
#define TM_FEATURE(name, kind, member) TM_SYMBOL(name, kind)
#define TM_OFFSET(name, member) std::uint32_t name{};
#include "native/feature_symbols.inc"
#undef TM_OFFSET
#undef TM_FEATURE
#undef TM_SYMBOL
};
struct FixedProfile {
    std::string_view version;
    PeIdentity pe;
    Points points;
    WorldLayout world;
    ResultLayout result;
    GaugeLayout gauge{};
    bool chart_gauge_gain{},direct_stage_data{};
    CameraDefaults camera;
    song_visuals::Layout visuals(std::uintptr_t base) const;
};
// Enumerate all fixed locations in declaration order for diagnostics and export.
template<class Profile,class Visitor> void visit_points(Profile& profile,Visitor visit) {
#define TM_SYMBOL(name, kind) visit(#name,PointKind::kind,profile.points.name);
#include "native/profile_symbols.inc"
    TM_SYMBOL(knob_note_vtable, Table)
    TM_SYMBOL(knob_render, Code)
#define TM_FEATURE(name, kind, member) TM_SYMBOL(name, kind)
#define TM_OFFSET(name, member)
#include "native/feature_symbols.inc"
#undef TM_OFFSET
#undef TM_FEATURE
#undef TM_SYMBOL
}
bool absent(const FixedProfile& profile,std::string_view name);
void check_profile(const Image& image,const FixedProfile& profile);
std::span<const FixedProfile> profiles();
const FixedProfile* lookup_profile(PeIdentity pe);

// The selected table is immutable and is published only after all checks pass.
const FixedProfile& profile();
std::uintptr_t stage_result(std::uintptr_t image);
bool validate(HMODULE module,std::string& reason);
}
