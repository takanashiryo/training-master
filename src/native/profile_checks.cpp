#include "native/profile.hpp"

namespace training::native {
bool absent(const FixedProfile& p,std::string_view name) {
    return (name=="stage_data" && p.direct_stage_data) ||
           (name=="stage_data_slot" && !p.direct_stage_data) ||
           (name=="timed_stage_limit" && p.result.fixed_timed_limit!=0) ||
           (name=="gauge_chart_options" && !p.chart_gauge_gain);
}
namespace {
void check_point(const Image& image,const FixedProfile& profile,std::string_view name,PointKind kind,Point point) {
    auto fail=[&](const char* message) { throw std::runtime_error(std::string(name)+": "+message); };
    const auto rva=point.rva;
    if(absent(profile,name)) {
        if(rva || point.entry) fail("unexpected point for this ABI");
        return;
    }
    if(!rva) fail("missing RVA");
    if(kind==PointKind::Code) {
        if(!image.has(rva,8,Access::Code)) fail("outside executable section");
        if(!point.entry || read<std::uint64_t>(image.bytes,rva)!=point.entry) fail("entry bytes changed");
    } else if(kind==PointKind::Writable) {
        const auto size=name=="play_id" || name=="game_mode"?4u:8u;
        if(!image.has(rva,size,Access::Writable)) fail("outside writable section");
    } else {
        const auto slots=kind==PointKind::Vtable?3u:kind==PointKind::Vtable2?2u:1u;
        if(rva%8 || !image.has(rva,8*slots,Access::ReadOnly)) fail("invalid vtable address");
        for(unsigned i=0;i<slots;++i) {
            const auto target=read<std::uintptr_t>(image.bytes,rva+8*i);
            if(target<image.base || !image.has(target-image.base,1,Access::Code)) fail("invalid vtable method");
        }
    }
}
}
// Convert only the callbacks and vtables consumed by the presentation controller.
song_visuals::Layout FixedProfile::visuals(std::uintptr_t base) const {
    using namespace song_visuals;
    const auto& t=points;
    return {
        .ex_bg=base+t.ex_bg.rva, .autopara=base+t.autopara.rva, .post=base+t.post.rva,
        .layer=base+t.layer.rva, .priority=base+t.priority.rva, .ex_draw=base+t.ex_draw.rva,
        .post_render=base+t.post_render.rva, .target=base+t.target.rva,
        .visible=reinterpret_cast<Visible>(base+t.visible.rva),
        .set_visible=reinterpret_cast<SetVisible>(base+t.set_visible.rva),
        .live2d=base+t.live2d.rva,
        .set_live2d_visible=reinterpret_cast<SetVisible>(base+t.set_live2d_visible.rva),
        .present=reinterpret_cast<PostRender>(base+t.present.rva),
        .post_events=base+t.post_events.rva, .post_event=reinterpret_cast<Event>(base+t.posteffect_event.rva),
        .sprites={t.sprite_array,t.sprite_stride,t.sprite_layer},
        .world_view_lists={t.first_view_list,t.second_view_list},
    };
}
void check_profile(const Image& image,const FixedProfile& p) {
    if(image.identity!=p.pe) throw std::runtime_error("PE identity mismatch");
    visit_points(p,[&](const char* name,PointKind kind,Point value) { check_point(image,p,name,kind,value); });
    // An accidental duplicate could otherwise make two detours compete for
    // one target, or let an optional hook mask a required hook failure.
    const std::uint32_t hooks[]={
#define TM_HOOK(name, point, policy) p.points.point.rva,
#include "native/game_hooks.inc"
#undef TM_HOOK
    };
    for(std::size_t i=0;i<std::size(hooks);++i) for(std::size_t j=0;j<i;++j)
        if(hooks[i]==hooks[j]) throw std::runtime_error("Duplicate game hook RVA");
    auto method=[&](Point table,unsigned slot,Point expected,const char* name) {
        const auto at=static_cast<std::size_t>(table.rva)+slot*8;
        if(!image.has(at,8,Access::ReadOnly) || read<std::uintptr_t>(image.bytes,at)!=image.base+expected.rva)
            throw std::runtime_error(std::string(name)+": fixed vtable method mismatch");
    };
    const auto& t=p.points;
    method(t.world_vtable,3,t.world_update,"world_update");
    method(t.world_vtable,4,t.draw,"draw");
    method(t.world_vtable,7,t.collect_result,"collect_result");
    method(t.game_timer_vtable,7,t.timer_update,"timer_update");
    method(t.stage_result_vtable,14,t.serialize_result,"serialize_result");
    method(t.post_events,1,t.posteffect_event,"posteffect_event");
    method(t.knob_note_vtable,5,t.knob_render,"knob_render");
    method(t.input_check_vtable,1,t.input_check_update,"input_check_update");
    method(t.judgment_gauge_vtable,p.gauge.failed_slot,t.gauge_failed,"gauge_failed");
    const auto operand=static_cast<std::size_t>(t.judgment_event.rva)+t.judgment_gauge_operand;
    if(t.judgment_gauge_operand<10 || !image.has(operand-10,14,Access::Code) ||
       std::memcmp(image.bytes.data()+operand-10,"\x48\x8b\x90",3) ||
       read<std::uint32_t>(image.bytes,operand-7)!=p.gauge.failed_slot*sizeof(std::uintptr_t) ||
       std::memcmp(image.bytes.data()+operand-3,"\x4c\x8d\x05",3) ||
       static_cast<std::int64_t>(operand)+4+read<std::int32_t>(image.bytes,operand)!=t.judgment_gauge_vtable.rva)
        throw std::runtime_error("judgment_gauge_operand: secondary gauge interface mismatch");
    method(t.ex_bg,2,t.ex_draw,"ex_draw");
    method(t.live2d,8,t.set_live2d_visible,"set_live2d_visible");
    method(t.layer,5,t.set_visible,"set_visible");
    method(t.layer,47,t.visible,"visible");
    method(t.nemsys_vtable,1,t.nemsys_update,"nemsys_update");
    method(t.judge_line_vtable,1,t.judge_line_update,"judge_line_update");
    method(t.cursor_vtable,1,t.cursor_event,"cursor_event");
    method(t.button_bomb_vtable,1,t.button_bomb_update,"button_bomb_update");
    method(t.knob_bomb_primary_vtable,1,t.knob_bomb_update,"knob_bomb_update");
    method(t.knob_bomb_vtable,1,t.knob_bomb_event,"knob_bomb_event");
    auto field=[](std::size_t offset) { return offset>=8 && offset<0x4000 && offset%8==0; };
    if(!p.camera) throw std::runtime_error("Invalid camera defaults");
    const auto visuals=p.visuals(image.base);
    if(!visuals || !visuals.can_reset() || !field(t.first_view_list) || t.second_view_list!=t.first_view_list+24)
        throw std::runtime_error("Invalid song presentation layout");
    if(!field(t.context) || !field(t.timer) || t.context==t.timer || !field(t.flags) || t.flags>=128 ||
       !field(p.world.gauge_types) || t.s_critical_flag!=p.world.gauge_types-4)
        throw std::runtime_error("Invalid gameplay offsets");
    auto clock_field=[&](unsigned offset) {
        return offset>=8 && offset<128 && offset%4==0 && (t.time_enabled<offset || t.time_enabled>=offset+4);
    };
    if(!clock_field(t.time_base) || !clock_field(t.time_offset) || t.time_base==t.time_offset ||
       t.time_enabled<8 || t.time_enabled>=128) throw std::runtime_error("Invalid timer offsets");
    if(!p.result.valid()) throw std::runtime_error("Invalid result record layout");
}
}
