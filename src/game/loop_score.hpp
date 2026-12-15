#pragma once
#include "game/judgment_filter.hpp"
#include <optional>
#include <vector>

namespace training::loop_score {
using Ptr=std::uintptr_t;
// One game-thread pass over the selected native judgment points.
class Controller {
public:
    bool update(Ptr player,Ptr player_vtable,judgment_filter::Region region,bool paused=false);
    void observe(judgment_filter::Hit hit);
    void seek(float target,bool hold_result=false);
    int value() const;
    void after_events(Ptr hud_interface,Ptr music,Ptr player);
private:
    struct Point { Ptr address; float time; float judged_at{}; int credit{-1}; };
    std::vector<Point> points_;
    judgment_filter::Region region_{};
    Ptr player_{},player_vtable_{},begin_{},end_{};
    int earned_{};
    std::optional<int> completed_;
    bool applied_{};
};
}
