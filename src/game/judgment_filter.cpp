#include "game/judgment_filter.hpp"
#include <windows.h>
#include <cmath>
namespace training::judgment_filter {
namespace {
template<class T> T read(Ptr p,std::size_t offset) { return *reinterpret_cast<const T*>(p+offset); }
}
bool note_points(Ptr object,Points& points) {
    __try {
        if(!object) return false;
        const auto secondary=read<Ptr>(object,8);
        if(!secondary) return false;
        const auto method=read<Ptr>(secondary,16);
        if(!method) return false;
        const auto address=reinterpret_cast<Ptr(__fastcall*)(Ptr)>(method)(object+8);
        if(!address) return false;
        points=read<Points>(address,0);
        return points.end>=points.begin && (points.begin || !points.end) &&
            (points.end-points.begin)%point_stride==0 && (points.end-points.begin)/point_stride<=1000000;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
namespace {
struct Times { float note{},press{}; bool has_note{},has_press{}; Hit hit{}; };
Times event_times(Ptr note,Ptr result,float judge_time,float song_time) {
    Times times{};
    __try {
        if(!note || !result) return times;
        Points bounds;
        if(!note_points(read<Ptr>(note,0),bounds)) return times;
        const int index=read<int>(result,16);
        if(index<0 || static_cast<Ptr>(index)>=(bounds.end-bounds.begin)/point_stride) return times;
        const Ptr point=bounds.begin+static_cast<Ptr>(index)*point_stride;
        times.note=read<float>(point,0);
        times.has_note=std::isfinite(times.note);
        const auto kind=read<unsigned>(result,0);
        if(times.has_note) times.hit={point,kind,song_time};
        const bool button_press=kind>=1 && kind<=9 && read<unsigned char>(result,24)==1 &&
            read<unsigned char>(result,32)==1 && read<unsigned>(result,28)==1;
        const auto delta=read<float>(result,8);
        if(times.has_note && button_press && std::isfinite(delta) && std::fabs(delta)<1.f &&
           std::isfinite(judge_time) && std::isfinite(song_time)) {
            // JudgeTimer includes the player's timing offset. Compare the input
            // on the same song clock as the IN/OUT marks, not JudgeTimer's clock.
            times.press=times.note+delta-(judge_time-song_time);
            times.has_press=std::isfinite(times.press);
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { return {}; }
    return times;
}
bool owns(Ptr context,Ptr player,Ptr vtable) {
    __try {
        return context && player && vtable && read<Ptr>(context,0)==player && read<Ptr>(player,0)==vtable;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool skip(Ptr context,Ptr output,Ptr player,Ptr vtable,Failed failed) {
    __try {
        if(!output || !failed || !owns(context,player,vtable)) return false;
        const auto secondary=read<Ptr>(player,8);
        if(!secondary || read<Ptr>(secondary,136)!=reinterpret_cast<Ptr>(failed)) return false;
        *reinterpret_cast<unsigned char*>(output)=failed(player+8)?1:0;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}
bool allowed(Region region,float song_time,float note_time,bool have_note,float press_time,bool have_press) {
    if(!region.active || !std::isfinite(region.in) || !std::isfinite(region.out) || region.in>region.out) return true;
    auto inside=[&](float time) { return std::isfinite(time) && time>=region.in && time<=region.out; };
    return inside(song_time) && (!have_note || inside(note_time)) && (!have_press || inside(press_time));
}
Ptr dispatch(Event original,Ptr context,Ptr output,Ptr note,Ptr result,float judge_time,
             float song_time,Region region,Ptr player,Ptr vtable,Failed failed,bool* suppressed,Hit* accepted) {
    if(suppressed) *suppressed=false;
    if(accepted) *accepted={};
    if(region.active) {
        const auto times=event_times(note,result,judge_time,song_time);
        if(allowed(region,song_time,times.note,times.has_note,times.press,times.has_press)) {
            if(accepted && owns(context,player,vtable)) *accepted=times.hit;
        } else if(skip(context,output,player,vtable,failed)) {
            if(suppressed) *suppressed=true;
            return output;
        }
    }
    return original(context,output,note,result,judge_time);
}
}
