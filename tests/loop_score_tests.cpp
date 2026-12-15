#include "game/loop_score.hpp"
#include "native/profile.hpp"
#include "native_fixture.hpp"
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace training;
using Ptr=std::uintptr_t;
template<class T> Ptr ptr(T& t) { return reinterpret_cast<Ptr>(&t); }
void check(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }

// The native shared_ptr array contains one hold crossing IN and one chip.
struct Point { float time; unsigned char other[44]{}; };
struct Vector { Ptr begin,end,capacity; };
struct Note { Ptr primary,secondary; Vector points; };
Ptr __fastcall points(Ptr self) { return self+8; }
struct Chart {
    std::array<Point,4> hold{{{9.f},{10.f},{12.f},{21.f}}};
    Point chip{20.f};
    Ptr vtable[3]{0,0,reinterpret_cast<Ptr>(points)};
    Note a{0,ptr(vtable),{ptr(hold),ptr(hold)+sizeof(hold),ptr(hold)+sizeof(hold)}};
    Note b{0,ptr(vtable),{ptr(chip),ptr(chip)+sizeof(chip),ptr(chip)+sizeof(chip)}};
    Ptr notes[4]{ptr(a),0,ptr(b),0};
    struct Objects { Ptr padding[10]; Vector notes; } objects{{},{ptr(notes),ptr(notes)+sizeof(notes),ptr(notes)+sizeof(notes)}};
    Ptr primary[3]{};
    Ptr player[10]{ptr(primary),0,0,ptr(objects)};
};
void region_score() {
    Chart chart;
    loop_score::Controller score;
    check(score.update(ptr(chart.player),ptr(chart.primary),{true,10,20}),"bind native note list");
    score.observe({ptr(chart.hold[0]),5,9});
    score.observe({ptr(chart.hold[3]),5,21});
    check(score.value()==0,"exclude lead-in and tail points");
    score.observe({ptr(chart.hold[1]),5,10});
    score.observe({ptr(chart.hold[1]),5,10});
    check(score.value()==3'333'333,"IN counts once, with all three points in the denominator");
    score.observe({ptr(chart.hold[2]),5,12});
    check(score.value()==6'666'666,"integer division truncates only the final score");
    score.observe({ptr(chart.chip),3,20});
    check(score.value()==10'000'000,"OUT completes a perfect region with an ordinary critical");
}
void navigation() {
    Chart chart;
    loop_score::Controller score;
    const judgment_filter::Region region{true,10,20};
    score.update(ptr(chart.player),ptr(chart.primary),region);
    score.observe({ptr(chart.hold[1]),6,10});
    score.observe({ptr(chart.hold[2]),8,12.1f});
    score.observe({ptr(chart.chip),10,20});
    score.observe({ptr(chart.chip),6,20});
    check(score.value()==5'000'000,"one critical, one near and one miss");
    score.seek(12.05f);
    check(score.value()==3'333'333,"rewind rolls back late judgments past the cursor");
    score.observe({ptr(chart.hold[2]),4,11.99f});
    score.seek(12.f);
    check(score.value()==3'333'333,"replaying a point at the cursor drops an early hit");
    score.seek(19.f);
    score.observe({ptr(chart.chip),7,20});
    check(score.value()==6'666'666,"a skipped point cannot give full marks");
    score.seek(10.f);
    check(score.value()==0,"restart with no lead-in starts a fresh pass");
    score.observe({ptr(chart.hold[1]),5,10});
    score.seek(9.f);
    check(score.value()==0,"repeat with lead-in clears the previous pass");
    score.update(ptr(chart.player),ptr(chart.primary),{true,11,13});
    score.observe({ptr(chart.hold[2]),2,12});
    check(score.value()==5'000'000,"moving marks recalculates the denominator");
    score.update(ptr(chart.player),ptr(chart.primary),{true,13,14});
    check(score.value()==0,"no points gives zero");
}
void single_pass() {
    Chart chart;
    loop_score::Controller score;
    const judgment_filter::Region region{true,11,13};
    score.update(ptr(chart.player),ptr(chart.primary),region);
    score.observe({ptr(chart.hold[2]),5,12});
    score.seek(10.f,true);
    score.update(ptr(chart.player),ptr(chart.primary),region,true);
    check(score.value()==10'000'000,"single loop retains the finished total while paused at the start");
    score.update(ptr(chart.player),ptr(chart.primary),region,false);
    check(score.value()==0,"resuming starts a new pass before any judgments");
}
void hud_score(Ptr image=0,int fixture=-1) {
    Chart chart;
    loop_score::Controller score;
    // Plain setter and getter for the normal score target (HudScore +76).
    unsigned setter=0xc34c5189,getter=0xc34c418b;
    Ptr methods[8]{0,0,0,ptr(setter),0,0,0,ptr(getter)};
    struct Display { Ptr table; Ptr unused[8]; int current,target,ex_current,ex_target,ex_raw; };
    Display display{ptr(methods),{},456789,456789,123,234,345};
    Ptr music{},hud[256]{0,ptr(music),0,0,0,0,0,0,ptr(display)};
    if(image) {
        display.table=image+native_fixture::rva(fixture,0x91fe60);
        // Real event 10 writes the normal target, EX and raw EX separately.
        std::array<unsigned,68> event{10,0,543210,8765432,234,345};
        event[66]=9;
        Vector events{ptr(event),ptr(event)+272,ptr(event)+272};
        using Handler=void(__fastcall*)(Ptr,Ptr);
        reinterpret_cast<Handler>(image+training::native::profile().points.gauge_hud_event.rva)(ptr(hud),ptr(events));
        check(display.target==543210 && display.ex_target==234 && display.ex_raw==345,"native HUD score event layout");
    }
    int history[13]{};
    int& native=history[6];
    native=display.target;
    Ptr scorer[5]{0,0,ptr(history),ptr(history)+52,ptr(history)+52};
    chart.player[9]=ptr(scorer);
    auto refresh=[&] { score.after_events(ptr(hud),ptr(music),ptr(chart.player)); };
    score.update(ptr(chart.player),ptr(chart.primary),{true,10,20});
    score.after_events(ptr(hud),ptr(chart.chip),ptr(chart.player));
    check(display.target==native,"leave other worlds alone");
    refresh();
    check(display.target==0 && display.current==456789,"entering loop changes only the animation target");
    display.current=0;
    score.observe({ptr(chart.hold[1]),5,10});
    refresh();
    check(display.target==3'333'333 && display.current==0,"the native counter starts from the displayed score");
    // The game has advanced partway when another judgment arrives.
    display.current=1'200'000;
    score.observe({ptr(chart.hold[2]),5,12});
    refresh();
    check(display.target==6'666'666 && display.current==1'200'000,"another hit preserves the ongoing count-up");
    display.current=2'345'678;
    score.observe({ptr(chart.chip),3,20});
    refresh();
    check(display.target==10'000'000 && display.current==2'345'678,"perfect score still animates");
    display.current=3'500'000;
    refresh();
    check(display.current==3'500'000,"repeated HUD updates preserve native animation progress");
    check(display.ex_current==123 && display.ex_target==234 && display.ex_raw==345 && native==(image?543210:456789),
          "EX and native history remain untouched");
    score.seek(10.f);
    refresh();
    check(display.target==0 && display.current==3'500'000,"returning to IN leaves the displayed score to the game");
    score.update(ptr(chart.player),ptr(chart.primary),{});
    native=7654321;
    refresh();
    check(display.target==7654321 && display.current==3'500'000,"restoring the whole-song score preserves animation");
    display.target=1234;
    refresh();
    check(display.target==1234,"disabled loop relinquishes the HUD after one restoration");
    score.update(ptr(chart.player),ptr(chart.primary),{true,10,20});
    chart.player[0]=0;
    refresh();
    check(display.target==1234,"a detached player cannot override the HUD");
    chart.player[0]=ptr(chart.primary);
    display.table=ptr(methods);
    setter=0xc3485189;
    refresh();
    check(display.target==1234,"EX-only HUD is left alone");
}
void native_grades(Ptr image,int fixture) {
    using Update=void(__fastcall*)(Ptr,Ptr,unsigned,float);
    const auto update=reinterpret_cast<Update>(image+native_fixture::rva(fixture,0x49cba0));
    // Preallocate the seed and one result so the offline scorer never allocates.
    // Empty grade set for the auxiliary EX calculation.
    Ptr sentinel[4]{ptr(sentinel),ptr(sentinel),ptr(sentinel),0x101};
    Ptr point[6]{0,ptr(sentinel)};
    Chart chart;
    loop_score::Controller score;
    for(unsigned kind=1;kind<=10;++kind) {
        int history[26]{};
        Ptr scorer[6]{10ull+(5ull<<32),1,ptr(history),ptr(history)+52,ptr(history)+104,0};
        update(ptr(scorer),ptr(point),kind,12.f);
        check(scorer[3]==ptr(history)+104,"native history stride");
        score.update(ptr(chart.player),ptr(chart.primary),{true,11,13});
        score.seek(11.f);
        score.observe({ptr(chart.hold[2]),kind,12});
        check(score.value()==history[13+6],"loop total matches the native score for each grade");
    }
}
}
int wmain(int argc,wchar_t** argv) {
    try {
        region_score();
        navigation();
        single_pass();
        hud_score();
        if(argc==2) {
            const int fixture=native_fixture::select(argv[1]);
            if(fixture<0) return 77;
            const auto module=LoadLibraryExW(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES);
            check(module!=nullptr,"map reference binary");
            std::string reason;
            if(!native::validate(module,reason)) throw std::runtime_error(reason);
            const auto image=reinterpret_cast<Ptr>(module);
            hud_score(image,fixture);
            native_grades(image,fixture);
            FreeLibrary(module);
        }
        std::cout<<"Loop score scenarios passed\n";
        return 0;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
