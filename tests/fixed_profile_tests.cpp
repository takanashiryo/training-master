#include "native/profile.hpp"
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
using namespace training::native;
void check(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
void result_layout_tests() {
    using R=ResultLayout;
    for(auto member:{&R::stride,&R::options_size,&R::tag,&R::excluded,&R::challenge_present,
                     &R::tail_shift,&R::difficulty,&R::hash_base,&R::gauge_base,&R::gauge_stride}) {
        R layout;
        layout.*member=static_cast<std::size_t>(-1);
        check(!layout.valid(),"overflowing result field accepted");
    }
    R layout;
    layout.options_size=R::options_capacity+1;
    check(!layout.valid(),"oversized track options accepted");
    layout={};
    layout.tag=layout.field(1708);
    check(!layout.valid(),"tag overlaps music ID");
    layout={};
    layout.gauge_stride+=4;
    check(!layout.valid(),"gauge overlaps result tail");
    layout={};
    layout.hash_base=0;
    check(layout.valid(),"hash-free result prefix rejected");
    layout.gauge_base=layout.difficulty;
    check(!layout.valid(),"gauge overlaps difficulty in a hash-free result");
}
void catalog_tests() {
    check(!profiles().empty(),"no compiled profiles");
    for(const auto& build:profiles()) {
        check(lookup_profile(build.pe)==&build,"wrong build selected");
        auto identity=build.pe;
        identity.timestamp^=1;
        check(!lookup_profile(identity),"timestamp ignored");
        identity=build.pe;
        identity.entry^=1;
        check(!lookup_profile(identity),"entry point ignored");
        identity=build.pe;
        identity.size+=0x1000;
        check(!lookup_profile(identity),"image size ignored");

        visit_points(build,[&](const char* name,PointKind kind,Point p) {
            check(absent(build,name)==(p.rva==0),name);
            check(p.rva<build.pe.size,name);
            check((p.rva && kind==PointKind::Code)==(p.entry!=0),name);
        });
        std::set<std::uint32_t> hooks;
#define TM_HOOK(name, point, policy) check(build.points.point.entry && hooks.insert(build.points.point.rva).second,#name);
#include "native/game_hooks.inc"
#undef TM_HOOK
        check(build.result.valid(),"invalid result layout");
        check(build.camera && build.world.gauge_types==build.points.s_critical_flag+4,"incomplete object layouts");
    }
}
}
int main() {
    try {
        catalog_tests();
        result_layout_tests();
        std::string reason;
        check(!validate(nullptr,reason) && profile().version.empty() && !profile().points.world_update.rva &&
            !profile().points.input_device_slot.rva && !profile().points.present.rva,
            "failed validation published game addresses");
        std::cout<<profiles().size()<<" independent fixed profiles checked\n";
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
