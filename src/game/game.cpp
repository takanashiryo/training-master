#include "game/game.hpp"
#include "core/audio_envelope.hpp"
#include "core/pitch_shift.hpp"
#include "ui/judgement_monitor.hpp"
#include "native/profile.hpp"
#include "game/scene_transition.hpp"
#include "game/practice_stage.hpp"
#include "game/game_policy.hpp"
#include "platform/log.hpp"
#include "game/autoplay.hpp"
#include "game/camera.hpp"
#include "game/post_effect.hpp"
#include "game/song_visuals.hpp"
#include "game/lane_speed.hpp"
#include "game/draw_clock.hpp"
#include "game/gauge.hpp"
#include "game/judgment_filter.hpp"
#include "game/loop_score.hpp"
#include "game/game_input.hpp"
#include <MinHook.h>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace training {
namespace {
using Ptr=std::uintptr_t;
template<class T> T& field(Ptr p, std::size_t offset) { return *reinterpret_cast<T*>(p+offset); }
template<class T> T fn(Ptr rva);
Ptr image{}, current_world{};
SongCatalog song_catalog;
std::filesystem::path contents_root;
ReversePlayer reverse_player;
std::shared_ptr<ReverseAsset> reverse_asset;
bool reverse_reported{};
camera::Controller camera_control;
song_visuals::Controller song_visual_control;
bool song_visuals_ready{};
bool song_animation_ready{};
Ptr(__fastcall* original_song_background_draw)(Ptr){};
bool(__fastcall* original_song_post_render)(Ptr){};
thread_local bool suppress_song_visuals{};
camera::NemsysController nemsys_control;
camera::JudgeLineController judge_line_control;
camera::CursorController cursor_control;
camera::VisualController visual_control;
using VisualUpdate=Ptr(__fastcall*)(Ptr);
using VisualEvent=Ptr(__fastcall*)(Ptr,Ptr);
void(__fastcall* original_nemsys_update)(Ptr){};
VisualUpdate original_button_bomb_update{},original_knob_bomb_update{};
VisualEvent original_knob_bomb_event{};
camera::CursorEvent original_cursor_event{};
camera::JudgeLineUpdate original_judge_line_update{};
camera::NemsysTransform original_nemsys_transform{};
Ptr nemsys_vtable{};
lane_speed::Controller lane_control;
gauge::Controller gauge_control;
loop_score::Controller loop_score_control;
bool loop_score_fault{};
bool lane_fault{},lane_reported{};
lane_speed::Construct original_timing_constructor{};
lane_speed::KnobDraw original_lane_knob_draw{};
using LaneUpdate=Ptr(__fastcall*)(Ptr);
using LaneEvent=Ptr(__fastcall*)(Ptr,Ptr);
LaneUpdate original_hisp_update{};
LaneEvent original_hisp_event{};
using PlayState=char(__fastcall*)(Ptr);
PlayState original_play_state{};
using HudEvent=void(__fastcall*)(Ptr,Ptr);
HudEvent original_hud_event{};
bool camera_reported{};
bool camera_updated{};
MusicSelectRoute music_select_route;
thread_local Ptr updating_world{}, drawing_world{};
thread_local float draw_update_rate=1.f;
thread_local bool suppress_posteffects{};
thread_local bool monitor_recording{};
thread_local judgment_filter::Region judgment_region{};
std::atomic<float> requested_rate{1.f};
std::atomic<int> requested_pitch{};
std::atomic<bool> feeder_seen{};
std::atomic<bool> music_muted{};
std::atomic<float> music_envelope_gain{1.f};
std::atomic<std::uint64_t> flush_generation{};
Session session;
GameShortcuts game_shortcuts;
Ptr input_device_slot{};
GameInputCheckUpdate original_input_check_update{};
bool input_check_fault_reported{};
std::mutex taint_mutex;
std::unordered_map<Ptr,PracticeSelection> tainted_worlds;
std::unordered_set<Ptr> consumed_worlds; // game-thread only; cleared on world destruction
LARGE_INTEGER frequency{}, last_qpc{};
using Update=void(__fastcall*)(Ptr);
using Collect=bool(__fastcall*)(Ptr);
using Feed=std::uint32_t(__fastcall*)(Ptr,void*,std::uint32_t);
using RequestNext=bool(__fastcall*)(Ptr,Ptr);
Update original_world_update{}, original_destroy{}, original_timer_update{}, original_camera_update{};
draw_clock::Update original_draw_timer_update{};
VisualUpdate original_world_draw{};
post_effect::EventHandler original_posteffect_event{};
post_effect::ShakeUpdate original_posteffect_shake{};
Collect original_collect{};
Feed original_feed{};
RequestNext original_request_next{};
NativeSerialize original_serialize{};
NativeContinue original_continue{};
NativeFlow original_flow{};
autoplay::Judge original_judge{};
autoplay::NoteGate original_note_gate{};
using JudgmentEvent=Ptr(__fastcall*)(Ptr,Ptr,Ptr,Ptr,float);
JudgmentEvent original_judgment_event{};
int last_s_critical=-1;
ULONGLONG judgment_color_last_poll{};
bool read_judgment_colors(Ptr option,bool& swapped) {
    __try {
        if(!option) return false;
        const auto value=reinterpret_cast<unsigned(__fastcall*)(int)>(option)(0);
        if(value!=1 && value!=2) return false;
        swapped=value==1; return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template<class T> T fn(Ptr rva) { return reinterpret_cast<T>(image+rva); }
Ptr world_timer(Ptr world) { return field<Ptr>(world,native::profile().points.timer); }
float position(Ptr timer) {
    const auto& f=native::profile().points;
    return field<float>(timer,f.time_base)+(field<std::uint8_t>(timer,f.time_enabled)?field<float>(timer,f.time_offset):0.f);
}
void mark_tainted(Ptr world,const Track& track) {
    // Keep the chart captured at entry through Session::end and native cleanup.
    std::lock_guard lock(taint_mutex);
    tainted_worlds.try_emplace(world,PracticeSelection{track.music_id,track.difficulty});
}
std::optional<PracticeSelection> practice_selection(Ptr world) {
    std::lock_guard lock(taint_mutex);
    const auto it=tainted_worlds.find(world);
    if(it==tainted_worlds.end()) return std::nullopt;
    return it->second;
}
bool is_tainted(Ptr world) { return practice_selection(world).has_value(); }
void reset_taint(Ptr world) { std::lock_guard lock(taint_mutex); tainted_worlds.erase(world); }
bool supported(Ptr world) {
    return supports_training_world(image,world);
}
bool transport_pause(Ptr world, bool paused) {
    const auto& points=native::profile().points;
    __try {
        const auto timer=world_timer(world);
        if (!timer) return false;
        const bool was_paused=field<std::uint8_t>(timer,16)==0;
        if (was_paused==paused) return true;
        fn<Update>(paused?points.timer_pause.rva:points.timer_resume.rva)(timer);
        if (paused && field<Ptr>(world,184))
            fn<void(__fastcall*)(Ptr,Ptr)>(points.audio_stop.rva)(field<Ptr>(world,184),0);
        QueryPerformanceCounter(&last_qpc);
        ++flush_generation;
        log(LogLevel::Debug,paused?"Transport paused":"Transport resumed");
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool transport_seek(Ptr world, float target,bool seek_audio=true) {
    const auto& points=native::profile().points;
    __try {
        const auto timer=world_timer(world);
        if (!timer || !std::isfinite(target)) {
            debug_log("Native seek rejected; timer=%p target=%.3f audio=%d",reinterpret_cast<void*>(timer),target,seek_audio);
            return false;
        }
        if(updating_world==world && current_world==world) suppress_posteffects=true;
        float delta=target-position(timer);
        if(current_world==world && song_animation_ready && std::fabs(delta)>.000001f &&
           !song_visual_control.transport(world,true,original_posteffect_event,GetTickCount64())) {
            log(LogLevel::Warn,"Post-effect cleanup before seek failed");
            log(LogLevel::Warn,song_visual_control.error());
            return false;
        }
        fn<void(__fastcall*)(Ptr,const float*)>(points.timer_seek.rva)(timer,&delta);
        // The native seek notification invalidates DrawTimer. Commit before resetting notes.
        const auto draw=field<Ptr>(world,248);
        if (draw) field<std::uint8_t>(draw,40)=1;
        original_timer_update(timer);
        for (const auto offset:{280u,296u}) {
            const auto pool=field<Ptr>(world,offset);
            if (pool) reinterpret_cast<Update>(field<Ptr>(field<Ptr>(pool,0),24))(pool);
        }
        const auto player=field<Ptr>(world,200);
        if (player) fn<Update>(points.player_reset.rva)(player);
        if (seek_audio && field<Ptr>(world,184))
            fn<void(__fastcall*)(Ptr,int)>(points.audio_seek.rva)(field<Ptr>(world,184),static_cast<int>(target*1000.f));
        QueryPerformanceCounter(&last_qpc);
        if (seek_audio) ++flush_generation;
        if(current_world==world) judgement_monitor::restore(target);
        if (seek_audio) debug_log("Native seek completed; target=%.3f delta=%.3f",target,delta);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        debug_log("Native seek raised Windows exception 0x%08lX; target=%.3f audio=%d",GetExceptionCode(),target,seek_audio);
        return false;
    }
}
class GameBackend final : public Backend {
public:
    Ptr world;
    std::optional<float> score_seek;
    explicit GameBackend(Ptr p):world(p){}
    bool gauge(const GaugeConfig& config) override {
        if(!gauge_control.set(world,config)) return false;
        if(!config.enabled) return transport_seek(world,position(world_timer(world)),false);
        return true;
    }
    bool gauge_failed(bool& failed) override { return gauge_control.failed(world,failed); }
    bool track_complete(bool& complete) override { return native_track_complete(image,world,complete); }
    bool reset_gauge() override { return gauge_control.reset(world); }
    void release_gauge() override { if(!gauge_control.release(world)) log(LogLevel::Warn,"Gauge restoration failed"); }
    bool lane_speed(bool locked,LaneSpeedScope scope) override {
        const bool rebuild=lane_control.locked()!=locked;
        if(!lane_control.set_locked(world,locked,scope,requested_rate.load())) return false;
        if(!rebuild) return true;
        const bool ok=transport_seek(world,position(world_timer(world)),false);
        if (ok) log(LogLevel::Debug,locked?"Lane Speed fixed":"Lane Speed restored");
        else log(LogLevel::Warn,"Lane Speed display refresh failed");
        return ok;
    }
    void release_lane_speed() override { lane_control.release(world); }
    bool pause(bool value) override {
        if (reverse_player.owns_bus()) { reverse_player.pause(value); return transport_pause(world,true); }
        return transport_pause(world,value);
    }
    bool seek(float seconds) override {
        const bool reverse=reverse_player.owns_bus();
        const bool ok=transport_seek(world,seconds,!reverse);
        if(ok) score_seek=seconds;
        if (ok && reverse) reverse_player.seek(seconds);
        debug_log("Native transport seek; target=%.3f reverse=%d backend_ok=%d",seconds,reverse,ok);
        return ok;
    }
    bool rate(float value) override {
        if (!feeder_seen.load() && value!=1.f) {
            debug_log("Native playback rate rejected; rate=%.2f audio feeder unavailable",value);
            return false;
        }
        if(!lane_control.set_playback_rate(world,value)) { lane_fault=true; return false; }
        requested_rate=value; QueryPerformanceCounter(&last_qpc);
        if (reverse_player.owns_bus()) reverse_player.rate(value);
        debug_log("Synchronized chart/music rate: %.2f",value); return true;
    }
    void pitch(int semitones) override { requested_pitch=semitones; }
    bool finish() override {
        // Native cleanup is also the recovery path after a failed seek.
        return prepare_training_finish(image,world);
    }
    bool reverse(bool enabled) override {
        if (!enabled) {
            if (!reverse_player.owns_bus()) return true;
            const float cursor=static_cast<float>(reverse_player.position());
            reverse_player.stop();
            return transport_seek(world,cursor);
        }
        const auto clip=reverse_asset?reverse_asset->clip.load():nullptr;
        if (!clip || !transport_pause(world,true)) return false;
        const auto audio=field<Ptr>(world,184);
        const float gain=audio?std::clamp(field<unsigned>(audio,56)/127.f,0.f,1.f):1.f;
        reverse_player.start(clip,position(world_timer(world)),requested_rate.load(),gain);
        log(LogLevel::Debug,"Reverse playback started; native music paused, decoded PCM drives chart clock");
        return true;
    }
    bool sync_reverse_chart(float seconds) override {
        if (std::fabs(position(world_timer(world))-seconds)<.000001f) return true;
        return seek_chart(seconds);
    }
    bool seek_chart(float seconds) override {
        if(!transport_seek(world,seconds,false)) return false;
        score_seek=seconds;
        return true;
    }
    bool mute(bool value) override {
        if (music_muted.exchange(value)!=value) {
            ++flush_generation;
            log(LogLevel::Debug,value?"Music bus muted for training rewind":"Music bus restored after training rewind");
        }
        return true;
    }
    void music_gain(float gain) override { music_envelope_gain=gain; }
};
// Copy the native MSVC string; never pass its storage across the CRT boundary.
std::string read_world_string(Ptr world,std::size_t offset) {
    const auto length=field<std::size_t>(world,offset+16);
    const char* data=field<std::size_t>(world,offset+24)>=16?
        field<const char*>(world,offset):reinterpret_cast<const char*>(world+offset);
    return data && length<4096?std::string(data,length):std::string{};
}
Track read_track(Ptr world) {
    const auto& build=native::profile();
    Track t;
    t.autoplay_ready=true;
    t.song_visuals_ready=song_visuals_ready;
    t.camera_ready=camera_control.available(world);
    const char* lane_reason{};
    t.lane_speed_ready=lane_control.available(world,&lane_reason);
    t.gauge_ready=gauge_control.available(world);
    debug_log("Lane Speed context: %s",lane_reason?lane_reason:"no diagnostic");
    t.native_quick_finish=field<int>(image,build.points.game_mode.rva)==6;
    t.music_id=field<std::uint32_t>(world,build.world.music);
    t.difficulty=field<std::uint32_t>(world,build.world.music+4);
    const auto data=field<Ptr>(world,152);
    if (data) {
        t.duration=field<float>(data,152);
        t.preview=read_native_chart(field<Ptr>(data,0)==image+build.points.fumen_data_vtable.rva?data:0,[](Ptr source,void* target,std::size_t size)->bool {
            __try { std::memcpy(target,reinterpret_cast<const void*>(source),size); return true; }
            __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
        });
        debug_log("Chart preview loaded; music=%u notes=%zu lasers=%zu error=%s",
            t.music_id,t.preview->notes.size(),t.preview->lasers.size(),t.preview->error.c_str());
    }
    t.chart=read_world_string(world,build.world.chart_path);
    t.info=song_catalog.lookup(t.music_id,t.difficulty,t.chart);
    // Native ThreadLoad selects the actual BGM path (including variants).
    const auto audio_path=read_world_string(world,build.world.audio_path);
    if (!audio_path.empty()) {
        const auto path_on_disk=reverse_audio_path(contents_root,audio_path);
        if (!path_on_disk.empty()) t.reverse_audio=std::make_shared<ReverseAsset>(path_on_disk);
    }
    debug_log("Track resources; music=%u chart=%s preview=%d metadata=%d native_bgm=%d reverse_decode_requested=%d",
        t.music_id,t.chart.c_str(),static_cast<bool>(t.preview),static_cast<bool>(t.info),!audio_path.empty(),static_cast<bool>(t.reverse_audio));
    reverse_asset=t.reverse_audio;
    reverse_reported=false;
    return t;
}
void stop_for_native_finish(Ptr world) {
    if(suppress_native_finish(image,world,session.native_exit_locked())) return;
    if (!field<std::uint8_t>(world,native::profile().world.forced_end)) return;
    const auto state=session.snapshot();
    if (state.playing && state.track.native_quick_finish) {
        // Release pause/rate and queued loop commands before native teardown.
        // Session::end retains taint for the score and scene hooks that follow.
        GameBackend backend(world);
        session.end(backend);
        log(LogLevel::Debug,"Premium Time native quick finish: training transport stopped; result guard retained");
    }
}
void publish_training_access(TrainingAccess access,Ptr world) {
    // Do not let a second preview/demo world displace an active player world.
    // A disallowed global game mode, however, always revokes training access.
    if(access==TrainingAccess::UnsupportedMode || !current_world || current_world==world) {
        if(access!=TrainingAccess::Allowed && current_world) {
            song_visual_control.restore();
            camera_control.before_update(current_world); camera_control.reset();
        }
        GameBackend backend(current_world?current_world:world);
        session.set_access(access,backend);
        if(access!=TrainingAccess::Allowed && current_world) {
            current_world=0; requested_rate=1.f; game_shortcuts.reset();
        }
    }
}
void __fastcall world_update_hook(Ptr world) {
    const auto& points=native::profile().points;
    const auto access=training_world_access(image,world);
    publish_training_access(access,world);
    const bool active=access==TrainingAccess::Allowed && field<Ptr>(world,24)==image+points.play_state.rva;
    if(current_world==world || (active && current_world!=world)) song_visual_control.restore();
    if (active && current_world!=world) {
        if (current_world) {
            camera_control.before_update(current_world);
            GameBackend old(current_world); session.end(old);
        }
        camera_control.reset(); nemsys_control.reset(); judge_line_control.reset(); cursor_control.reset(); visual_control.reset(); camera_reported=false;
        lane_fault=lane_reported=false;
        current_world=world;
        loop_score_control={};
        loop_score_fault=false;
        autoplay::begin_track();
        judgement_monitor::set_colors_swapped(false); judgement_monitor::set_s_critical_enabled(true); judgement_monitor::reset();
        last_s_critical=-1;
        judgment_color_last_poll=0;
        requested_rate=1.f;
        const auto timer=world_timer(world);
        const bool world_supported=supported(world);
        const bool route_ready=music_select_route.valid();
        const bool audio_ready=feeder_seen.load();
        const bool check_timer=world_supported && route_ready && audio_ready;
        const bool ready=check_timer && timer && field<Ptr>(timer,0)==image+points.game_timer_vtable.rva;
        session.begin(read_track(world),ready,is_tainted(world));
        QueryPerformanceCounter(&last_qpc);
        if (debug_enabled()) {
            const auto metadata=session.snapshot();
            debug_log("Gameplay entered; music=%u session=%llu mode=%d difficulty=%u duration=%.3f supported=%d "
                "music_select_id=%d route_ready=%d audio_ready=%d timer_present=%d timer_valid=%s ready=%d",
                metadata.track.music_id,static_cast<unsigned long long>(metadata.generation),field<int>(image,points.game_mode.rva),
                metadata.track.difficulty,metadata.track.duration,world_supported,music_select_route.process_id,route_ready,
                audio_ready,timer!=0,check_timer?(ready?"yes":"no"):"unchecked",metadata.ready);
        }
    }
    if (active && current_world==world) {
        const auto now=GetTickCount64();
        if(!judgment_color_last_poll || now-judgment_color_last_poll>=500) {
            bool swapped{};
            if(read_judgment_colors(image+points.judgment_color_option.rva,swapped)) judgement_monitor::set_colors_swapped(swapped);
            judgment_color_last_poll=now;
        }
    }
    if (current_world==world) {
        // Settle navigation before native event delivery, not after it has
        // restored the current stage. This also covers a paused slider release.
        if(song_animation_ready && !session.navigation_active() &&
           !song_visual_control.transport(world,false,original_posteffect_event,GetTickCount64())) {
            song_animation_ready=false;
            GameBackend backend(world); backend.reverse(false); backend.pause(true);
            const auto state=session.snapshot(); session.submit({state.generation,Action::Pause});
            log(LogLevel::Warn,"Post-effect cleanup after navigation failed");
            log(LogLevel::Warn,song_visual_control.error());
        }
        if(!session.camera_requested()) { cursor_control.reset(); visual_control.reset(); }
        if(!lane_control.before_update(world)) lane_fault=true;
        if (!camera_control.before_update(world) && !camera_reported) {
            camera_reported=true; session.camera_unavailable();
            log(LogLevel::Warn,"Camera pose restore failed; camera control disabled for this track");
        }
        stop_for_native_finish(world);
    }
    const auto previous=updating_world;
    const bool previous_suppression=suppress_posteffects;
    const bool previous_recording=monitor_recording;
    const auto previous_region=judgment_region;
    suppress_posteffects=false;
    updating_world=world;
    camera_updated=false;
    const auto control=session.snapshot();
    const bool previous_song_suppression=suppress_song_visuals;
    suppress_song_visuals=control.playing && control.enabled && control.hide_song_visuals;
    monitor_recording=active && world==current_world && control.playing && !control.paused && !control.rewinding && !control.reversing;
    judgment_region={active && world==current_world && control.enabled && control.loop,control.in,control.out};
    const bool automatic=active && world==current_world && control.playing && control.enabled && control.autoplay &&
        !control.reversing && !control.rewinding && supported(world);
    if (automatic) mark_tainted(world,control.track);
    if (active && world==current_world) autoplay::update(world,automatic,original_world_update,control.autoplay_mode);
    else original_world_update(world);
    if(active && current_world==world) {
        const auto value=field<std::uint8_t>(world,points.s_critical_flag);
        if(value<=1 && value!=last_s_critical) {
            judgement_monitor::set_s_critical_enabled(value!=0);
            last_s_critical=value;
        }
    }
    updating_world=previous;
    suppress_posteffects=previous_suppression;
    suppress_song_visuals=previous_song_suppression;
    monitor_recording=previous_recording;
    judgment_region=previous_region;
    if (current_world==world) {
        if(lane_fault && !lane_reported) {
            lane_reported=true;
            GameBackend backend(world); backend.reverse(false); backend.pause(true); backend.release_lane_speed();
            session.lane_speed_unavailable();
            log(LogLevel::Warn,"Lane Speed context failed; paused with results blocked");
        }
        if (session.camera_requested() && !camera_updated && !camera_reported) {
            camera_reported=true; session.camera_unavailable();
            log(LogLevel::Warn,"Camera updater did not run; camera control disabled for this track");
        }
    }
    if (current_world==world && field<Ptr>(world,24)!=image+points.play_state.rva) {
        // Stop transporting once the native state machine leaves active play.
        GameBackend backend(world); session.end(backend);
        requested_rate=1.f;
        current_world=0;
    }
    if(current_world==world) {
        const auto state=session.snapshot();
        if(!song_visual_control.apply(world,state.playing && state.enabled && state.ready && state.hide_song_visuals)) {
            session.song_visuals_unavailable();
            log(LogLevel::Warn,"Song visual control failed; native presentation restored");
            log(LogLevel::Debug,song_visual_control.error());
        }
    }
}
void __fastcall input_check_update_hook(Ptr checker) {
    const auto world=updating_world;
    // +312 is the world's shared force-crash checker, in the stable world
    // prefix. Match the exact object so other scenes keep their native input.
    const bool owned=input_device_slot && world && world==current_world &&
        field<Ptr>(world,312)==checker && session.native_exit_locked();
    if(!update_game_input_check(original_input_check_update,checker,image+native::profile().points.input_check_vtable.rva,owned)) {
        if(!input_check_fault_reported) {
            input_check_fault_reported=true;
            log(LogLevel::Warn,"Native shortcut conflict guard failed; holding playback paused");
        }
        const auto state=session.snapshot(); session.submit({state.generation,Action::Pause});
    }
}
char __fastcall play_state_hook(Ptr world) {
    // The timer already ran this frame. Intercept here before native play state
    // checks all-failed, adds clear time or queues its failure/auto-retry scenes.
    if(world==current_world) suppress_native_finish(image,world,session.native_exit_locked());
    if(world==current_world && !field<std::uint8_t>(world,native::profile().world.forced_end) && supported(world)) {
        GameBackend backend(world);
        const bool was_gauge_returning=session.snapshot().gauge_returning;
        if(session.intercept_gauge_failure(position(world_timer(world)),backend)) {
            if (!was_gauge_returning && debug_enabled())
                debug_log("Gauge failure intercepted; position=%.3f",position(world_timer(world)));
            return 0;
        }
        if(session.intercept_track_end(position(world_timer(world)),backend)) return 0;
        if(session.native_exit_locked() && !session.snapshot().ready) return 0;
    }
    return original_play_state(world);
}
void __fastcall hud_event_hook(Ptr hud,Ptr events) {
    original_hud_event(hud,events);
    if(!gauge_control.after_events(hud,events)) log(LogLevel::Warn,"Gauge HUD refresh failed");
    if(updating_world && updating_world==current_world)
        loop_score_control.after_events(hud,updating_world+native::profile().world.music,field<Ptr>(updating_world,200));
}
bool suppress_posteffect_update(Ptr world) {
    if (!world || world!=current_world) return false;
    if (suppress_posteffects) return true;
    if (!is_tainted(world)) return false;
    const auto timer=world_timer(world);
    return timer && field<std::uint8_t>(timer,16)==0;
}
Ptr __fastcall posteffect_event_hook(Ptr effect,Ptr events) {
    const auto world=camera::visual_world(updating_world,drawing_world);
    if(song_animation_ready && world && world==current_world) {
        song_visual_control.post_events(events);
        return original_posteffect_event(effect,events);
    }
    return post_effect::dispatch(original_posteffect_event,effect,events,
        suppress_posteffect_update(camera::visual_world(updating_world,drawing_world)));
}
bool __fastcall posteffect_shake_hook(Ptr effect,const float* time) {
    const auto world=updating_world;
    if (!world || world!=current_world || (!suppress_posteffects && !is_tainted(world)))
        return original_posteffect_shake(effect,time);
    return post_effect::update_shake(original_posteffect_shake,effect,time,suppress_song_visuals ||
        (song_animation_ready?suppress_posteffects:suppress_posteffect_update(world)));
}
Ptr __fastcall song_background_draw_hook(Ptr view) {
    return song_visual_control.hides_view(view)?0:original_song_background_draw(view);
}
bool __fastcall song_post_render_hook(Ptr effect) {
    return song_visual_control.render(original_song_post_render,effect);
}
void __fastcall camera_update_hook(Ptr updater) {
    original_camera_update(updater);
    const auto world=updating_world;
    // The same updater is also used by previews/other worlds. Match its renderer.
    if (!world || world!=current_world || field<Ptr>(updater,24)!=field<Ptr>(world,native::profile().world.renderer)) return;
    camera_updated=true;
    const bool locked=field<Ptr>(world,24)==image+native::profile().points.play_state.rva &&
        session.camera_requested() && supported(world);
    // Native initialization registers AngleUpdater, then CameraUpdater, then the
    // lane/cursor/bomb views. Lock here before those views generate vertices.
    if (!camera_control.after_update(world,locked) && !camera_reported) {
        camera_reported=true; session.camera_unavailable();
        log(LogLevel::Warn,"Camera pose capture failed; camera control disabled for this track");
    }
}
Ptr __fastcall world_draw_hook(Ptr world) {
    camera::WorldScope scope(drawing_world,world);
    return original_world_draw(world);
}
bool visual_camera_locked(Ptr world) {
    return world && world==current_world && field<Ptr>(world,24)==image+native::profile().points.play_state.rva &&
        session.camera_requested() && supported(world);
}
Ptr __fastcall nemsys_transform_hook(Ptr args,Ptr output) {
    const auto world=camera::visual_world(updating_world,drawing_world);
    const bool locked=visual_camera_locked(world);
    return nemsys_control.transform(original_nemsys_transform,args,output,locked,nemsys_vtable);
}
double __fastcall judge_line_update_hook(Ptr view) {
    const auto world=camera::visual_world(updating_world,drawing_world);
    const bool locked=visual_camera_locked(world);
    return judge_line_control.update(original_judge_line_update,view,locked,image+native::profile().points.judge_line_vtable.rva);
}
Ptr __fastcall cursor_event_hook(Ptr view,Ptr events) {
    const auto world=camera::visual_world(updating_world,drawing_world);
    const bool locked=visual_camera_locked(world);
    const bool borrowed=locked && camera_control.before_cursor_event(world);
    try {
        const auto result=cursor_control.dispatch(original_cursor_event,view,events,locked,image+native::profile().points.cursor_vtable.rva);
        if(borrowed && !camera_control.after_cursor_event(world) && !camera_reported) {
            camera_reported=true; session.camera_unavailable();
            log(LogLevel::Warn,"Camera pose restore after cursor event failed; camera control disabled");
        }
        return result;
    } catch(...) {
        if(borrowed) camera_control.after_cursor_event(world);
        throw;
    }
}
struct VisualScope {
    camera::VisualLease lease{};
    bool borrowed{};
    VisualScope(Ptr view,Ptr vtable,camera::VisualView kind) {
        const auto world=camera::visual_world(updating_world,drawing_world);
        const bool locked=visual_camera_locked(world);
        borrowed=locked && visual_control.begin(view,vtable,kind,lease);
    }
    ~VisualScope() {
        if(borrowed && !visual_control.end(lease)) {
            log(LogLevel::Warn,"Visual camera input restore failed");
        }
    }
};
void __fastcall nemsys_update_hook(Ptr view) {
    VisualScope scope(view,nemsys_vtable,camera::VisualView::Nemsys);
    original_nemsys_update(view);
}
Ptr __fastcall button_bomb_update_hook(Ptr view) {
    VisualScope scope(view,image+native::profile().points.button_bomb_vtable.rva,camera::VisualView::ButtonBomb);
    return original_button_bomb_update(view);
}
Ptr __fastcall knob_bomb_update_hook(Ptr view) {
    VisualScope scope(view,image+native::profile().points.knob_bomb_primary_vtable.rva,camera::VisualView::KnobBombUpdate);
    return original_knob_bomb_update(view);
}
Ptr __fastcall knob_bomb_event_hook(Ptr view,Ptr events) {
    VisualScope scope(view,image+native::profile().points.knob_bomb_vtable.rva,camera::VisualView::KnobBomb);
    return original_knob_bomb_event(view,events);
}
Ptr __fastcall timing_constructor_hook(Ptr output,Ptr input,bool fixed) {
    return lane_control.construct_timing(original_timing_constructor,output,input,fixed);
}
char __fastcall lane_knob_draw_hook(Ptr note,const float* range) {
    return lane_control.draw_knob(camera::visual_world(updating_world,drawing_world),original_lane_knob_draw,note,range);
}
Ptr __fastcall hisp_update_hook(Ptr updater) {
    const bool owned=lane_control.matches_updater(updater,false);
    if(owned && !lane_control.before_update(current_world)) lane_fault=true;
    const Ptr result=original_hisp_update(updater);
    if(owned && !lane_control.after_update(current_world)) lane_fault=true;
    return result;
}
Ptr __fastcall hisp_event_hook(Ptr updater,Ptr events) {
    const bool owned=lane_control.matches_updater(updater,true);
    if(owned && !lane_control.before_update(current_world)) lane_fault=true;
    const Ptr result=original_hisp_event(updater,events);
    if(owned && !lane_control.after_update(current_world)) lane_fault=true;
    return result;
}
Ptr __fastcall judge_hook(Ptr referee,Ptr output,Ptr note,float time) {
    return autoplay::judge(original_judge,referee,output,note,time);
}
bool __fastcall note_gate_hook(Ptr referee,Ptr note) {
    return autoplay::note_gate(original_note_gate,referee,note);
}
// The game's score callback receives the same 40-byte JudgeResult for manual
// and automatic play. Never alter the record or the callback's return value.
Ptr __fastcall judgment_event_hook(Ptr context,Ptr output,Ptr note,Ptr result,float time) {
    const bool owned=updating_world && updating_world==current_world;
    bool suppressed=false;
    Ptr returned{};
    if(owned && judgment_region.active) {
        const auto timer=world_timer(updating_world);
        const auto player=field<Ptr>(updating_world,200);
        judgment_filter::Hit hit;
        returned=judgment_filter::dispatch(original_judgment_event,context,output,note,result,time,
            timer?position(timer):time,judgment_region,player,image+native::profile().points.fumen_player_vtable.rva,
            fn<judgment_filter::Failed>(native::profile().points.gauge_failed.rva),&suppressed,&hit);
        if(monitor_recording && hit.point) loop_score_control.observe(hit);
    } else returned=original_judgment_event(context,output,note,result,time);
    if(!suppressed && monitor_recording && !suppress_posteffects && owned)
        judgement_monitor::observe_native(result,position(world_timer(updating_world)),note,autoplay::buttons_automatic());
    return returned;
}
void __fastcall draw_timer_update_hook(Ptr draw,float song_seconds) {
    const auto world=updating_world;
    const auto& a=native::profile().points;
    if(draw_update_rate!=1.f && draw && world && world==current_world &&
       draw==field<Ptr>(world,248) && field<Ptr>(draw,0)==image+a.draw_timer_vtable.rva) {
        draw_clock::update(original_draw_timer_update,draw,song_seconds,draw_update_rate,
            field<std::int64_t>(image,a.draw_frame_period.rva));
        return;
    }
    original_draw_timer_update(draw,song_seconds);
}
void commit_timer(Ptr timer,float draw_rate) {
    struct RestoreRate {
        float previous=draw_update_rate;
        ~RestoreRate() { draw_update_rate=previous; }
    } restore;
    draw_update_rate=draw_rate;
    original_timer_update(timer);
}
void __fastcall timer_update_hook(Ptr timer) {
    const auto world=updating_world;
    if (!world || world!=current_world || world_timer(world)!=timer) {
        original_timer_update(timer); return;
    }
    stop_for_native_finish(world);
    if (reverse_asset && !reverse_reported && reverse_asset->finished.load(std::memory_order_acquire)) {
        const auto clip=reverse_asset->clip.load();
        if (clip) debug_log("Reverse audio decoded; duration=%.3f seconds",clip->duration());
        else debug_log("Reverse audio decode failed; error=%s",reverse_asset->error.c_str());
        reverse_reported=true;
    }
    const auto state=session.snapshot();
    LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
    const double elapsed=last_qpc.QuadPart?static_cast<double>(now.QuadPart-last_qpc.QuadPart)/static_cast<double>(frequency.QuadPart):0.;
    const bool advancing=state.enabled && field<std::uint8_t>(timer,16) && last_qpc.QuadPart;
    if (advancing) {
        // Original code samples QPC itself. Correct its accumulated duration before
        // it updates the public float clock and invokes all five listener groups.
        field<std::int64_t>(timer,24)+=static_cast<std::int64_t>(elapsed*(state.rate-1.f)*1e9);
    }
    last_qpc=now;
    commit_timer(timer,advancing?state.rate:1.f);
    GameBackend backend(world);
    const float cursor=state.reversing && reverse_player.owns_bus()?static_cast<float>(reverse_player.position()):position(timer);
    GameInput input;
    if(read_game_input(input_device_slot,input)) {
        const auto event=game_shortcuts.poll(session,input,GetTickCount64());
        if(event==GameShortcutEvent::TogglePlayback)
            debug_log("Game shortcut: toggle playback at %.3f seconds",cursor);
        else if(event==GameShortcutEvent::ReturnToStart)
            debug_log("Game shortcut: held combination, animated return to start at %.3f seconds",cursor);
    } else game_shortcuts.reset();
    session.tick(cursor,field<std::uint8_t>(timer,16)==0,backend,static_cast<float>(elapsed));
    const auto after=session.snapshot();
    suppress_song_visuals=after.playing && after.enabled && after.hide_song_visuals;
    judgment_region={after.playing && after.enabled && after.loop,after.in,after.out};
    if(original_judgment_event) {
        const bool ok=loop_score_control.update(field<Ptr>(world,200),image+native::profile().points.fumen_player_vtable.rva,
                                               judgment_region,after.paused);
        if(!ok && !loop_score_fault) log(LogLevel::Warn,"Loop score unavailable for this chart, keeping native score");
        loop_score_fault=!ok;
        // Hold the result during the return and the pause after a single pass.
        if(backend.score_seek && !after.rewinding)
            loop_score_control.seek(*backend.score_seek,after.paused && after.loops!=state.loops);
    }
    monitor_recording=after.playing && !after.paused && !after.rewinding && !after.reversing;
    if (after.tainted) mark_tainted(world,after.track);
}
void __fastcall destroy_hook(Ptr world) {
    if (current_world==world) {
        song_visual_control.restore();
        camera_control.before_update(world); camera_control.reset();
        GameBackend backend(world); session.end(backend);
        current_world=0; requested_rate=1.f;
    }
    original_destroy(world);
    reset_taint(world);
    consumed_worlds.erase(world);
}
bool __fastcall request_next_hook(Ptr scene,Ptr argument) {
    const auto& points=native::profile().points;
    // Refresh selection/scene warnings before a GameWorld exists. Active
    // worlds publish from their update instead, avoiding reentrant session
    // changes if native transport callbacks request another scene.
    if(!updating_world && !current_world)
        publish_training_access(training_mode_allowed(field<int>(image,points.game_mode.rva))?
            TrainingAccess::Allowed:TrainingAccess::UnsupportedMode,0);
    const auto table=field<Ptr>(scene,0);
    if (table==image+points.music_select_vtable.rva) {
        music_select_route=capture_music_select_route(scene);
        debug_log("Captured music-select route; scene=%d next=%d parent=%d layer=%d valid=%d",
            music_select_route.process_id,music_select_route.next_id,music_select_route.parent_id,music_select_route.layer,music_select_route.valid());
    }
    if (table==image+points.alternative_scene_vtable.rva) {
        const auto selection=practice_selection(field<Ptr>(scene,416));
        if(selection && session.native_exit_locked()) return false;
        if (selection && music_select_route.valid()) {
            const bool accepted=request_music_select(scene,music_select_route,original_request_next,image,*selection);
            if (accepted) log(LogLevel::Debug,"Practice exit: native parent-flow request accepted; result scene skipped");
            else log(LogLevel::Warn,"Could not return to song selection; practice results remain blocked");
            return accepted;
        }
    }
    return original_request_next(scene,argument);
}
bool __fastcall collect_hook(Ptr world) {
    if (is_tainted(world)) {
        if(session.native_exit_locked()) { session.result_blocked(); return false; }
        if (!consumed_worlds.contains(world)) {
            const auto data=native::stage_result(image);
            if (!data) { log(LogLevel::Warn,"Practice result object unavailable; score collection remains blocked"); return false; }
            const auto& build=native::profile();
            const auto music=world+build.world.music;
            alignas(16) TrackOptions options{};
            fn<Ptr(__fastcall*)(Ptr,Ptr)>(build.points.track_options.rva)(reinterpret_cast<Ptr>(options.data()),music);
            PracticeStageRecord record(static_cast<unsigned>(field<int>(data,32)),
                                       field<unsigned>(music,0),field<unsigned>(music,4),options);
            if (!append_practice_stage(image,data,record)) {
                log(LogLevel::Warn,"Practice stage bookkeeping failed; score collection remains blocked");
                return false;
            }
            consumed_worlds.insert(world);
            if (debug_enabled()) debug_log("Practice consumed stage %d; no scored result collected",field<int>(data,32));
        }
        session.result_blocked();
        log(LogLevel::Debug,"Practice score/stat/reward collection blocked; bookkeeping excluded from upload");
        return false;
    }
    return original_collect(world);
}
std::int64_t __fastcall serialize_hook(Ptr data,Ptr xml) {
    return serialize_practice_safe(image,data,xml,original_serialize);
}
bool __fastcall continue_hook(Ptr data) { return can_continue_practice_safe(image,data,original_continue); }
unsigned __fastcall flow_hook(Ptr flow,int state,Ptr argument) {
    return decide_practice_flow(image,flow,state,argument,original_continue,original_flow);
}
// Runs on the native audio thread, immediately before the vocoder reads its state.
void flush_vocoder(Ptr feeder) {
    const auto begin=field<Ptr>(feeder,32800), end=field<Ptr>(feeder,32808);
    if (end<begin || end-begin>32) return;
    for (auto i=begin;i!=end;i+=16) {
        const auto p=field<Ptr>(i,0);
        field<Ptr>(p,248)=field<Ptr>(p,240);
        field<std::uint64_t>(p,24)=field<std::uint64_t>(p,32)=0;
        field<int>(p,232)=0;
        field<Ptr>(p,152)=field<Ptr>(p,144);
        field<Ptr>(p,200)=field<Ptr>(p,192);
        field<Ptr>(p,176)=field<Ptr>(p,168);
    }
}
std::uint32_t __fastcall feed_hook(Ptr feeder,void* out,std::uint32_t size) {
    // This build constructs one TimeStretchAudioFeeder for the music bus.
    thread_local Ptr seen_feeder{};
    thread_local float applied=1.f;
    thread_local std::uint64_t flushed{};
    thread_local AudioEnvelope envelope;
    thread_local PitchShifter pitch;
    feeder_seen=true;
    if (music_muted.load() && out) {
        std::memset(out,0,size);
        envelope.reset(0.f);
        return size;
    }
    const int semitones=requested_pitch.load();
    if (out && size%8==0 && reverse_player.render({static_cast<float*>(out),size/sizeof(float)},semitones)) {
        envelope.apply({static_cast<float*>(out),size/sizeof(float)},music_envelope_gain.load());
        return size;
    }
    if (seen_feeder!=feeder) { seen_feeder=feeder; applied=1.f; flushed=flush_generation.load(); pitch.reset(); }
    const auto generation=flush_generation.load();
    if (flushed!=generation) { flush_vocoder(feeder); flushed=generation; pitch.reset(); }
    const float desired=requested_rate.load();
    if (desired!=applied) {
        fn<void(__fastcall*)(Ptr,float)>(native::profile().points.audio_rate.rva)(feeder,desired);
        applied=desired;
    }
    const auto written=original_feed(feeder,out,size);
    if(out && written<=size && written%8==0) {
        std::span<float> stereo{static_cast<float*>(out),written/sizeof(float)};
        pitch.process(stereo,semitones);
        envelope.apply(stereo,music_envelope_gain.load());
    }
    return written;
}
void load_song_catalog(HMODULE module) {
    wchar_t module_path[32768]{};
    if (const auto length=GetModuleFileNameW(module,module_path,static_cast<DWORD>(std::size(module_path)));
        length && length<std::size(module_path)) {
        std::string catalog_error;
        contents_root=std::filesystem::path(module_path).parent_path().parent_path();
        if (song_catalog.load(contents_root,catalog_error))
            debug_log("Song catalog loaded; songs=%zu",song_catalog.size());
        else debug_log("Song information unavailable; error=%s",catalog_error.c_str());
    } else debug_log("Could not resolve the game module path; Windows error=%lu",GetLastError());
}
void configure_game(const native::FixedProfile& build) {
    const auto& a=build.points;
    const auto visuals=build.visuals(image);
    song_visuals_ready=song_animation_ready=true;
    song_visual_control.configure(visuals);
    const auto& lists=visuals.world_view_lists;
    debug_log("Song visual view lists; first=%u second=%u",lists[0],lists[1]);
    camera_control.configure({image+a.world_vtable.rva,image+a.renderer_vtable.rva,image+a.camera_engine_vtable.rva,
        image+a.camera_world_vtable.rva,image+a.camera_space_vtable.rva,
        fn<camera::Rebuild>(a.camera_rebuild_space.rva),fn<camera::SetView>(a.camera_set_view.rva),build.world,build.camera});
    log(LogLevel::Debug,"Camera pose control located; native animations continue behind the locked view");
    lane_control.configure({image+a.world_vtable.rva,image+a.game_context_vtable.rva,image+a.fumen_player_vtable.rva,
        image+a.draw_timer_vtable.rva,image+a.fumen_data_vtable.rva,image+a.lane_range_vtable.rva,
        fn<lane_speed::Build>(a.lane_build_notes.rva),fn<lane_speed::Load>(a.lane_load_notes.rva),fn<lane_speed::Destroy>(a.lane_destroy_notes.rva),
        build.world,image+a.knob_note_vtable.rva,a.context});
    log(LogLevel::Debug,"Lane Speed display timing and native note rebuild located");
    gauge_control.configure({image+a.world_vtable.rva,image+a.fumen_player_vtable.rva,image+a.fumen_data_vtable.rva,image+a.gauge_ref_vtable.rva,
        fn<gauge::Allocate>(a.gauge_allocate.rva),fn<gauge::Push>(a.gauge_type_push.rva),fn<gauge::Build>(a.gauge_build_stack.rva),
        fn<gauge::Destroy>(a.gauge_destroy_player.rva),fn<gauge::Destroy>(a.gauge_destroy_types.rva),
        a.gauge_chart_options.rva?fn<gauge::Options>(a.gauge_chart_options.rva):nullptr,
        fn<gauge::Refresh>(a.gauge_hud_refresh.rva),fn<gauge::Failed>(a.gauge_failed.rva),
        build.world,build.chart_gauge_gain});
    log(LogLevel::Debug,"Native Gauge switching and ARS stacks located");
    autoplay::configure({image+a.world_vtable.rva,image+a.game_context_vtable.rva,a.context,a.flags});
    input_device_slot=image+a.input_device_slot.rva;
    nemsys_vtable=image+a.nemsys_vtable.rva;
    judgement_monitor::set_available(true);
    QueryPerformanceFrequency(&frequency);
}

enum class Failure { Required, Optional, Shortcuts, SongVisuals, Nemsys, JudgementMonitor };
struct Hook { const char* name; Ptr rva; void* detour; void** original; Failure failure; };
bool enable_hooks(const native::Points& points,std::string& reason) {
    const Hook hooks[]={
#define TM_HOOK(name, point, policy) \
    {#name,points.point.rva,reinterpret_cast<void*>(name##_hook),reinterpret_cast<void**>(&original_##name),Failure::policy},
#include "native/game_hooks.inc"
#undef TM_HOOK
    };
    std::vector<const Hook*> created;
    created.reserve(std::size(hooks));
    const auto rollback=[&] {
        for(const auto* hook:created) MH_RemoveHook(reinterpret_cast<void*>(image+hook->rva));
    };
    for(const auto& h:hooks) {
        auto* address=reinterpret_cast<void*>(image+h.rva);
        const auto status=MH_CreateHook(address,h.detour,h.original);
        debug_log("Game hook %s; RVA=0x%llX create=%s",h.name,static_cast<unsigned long long>(h.rva),MH_StatusToString(status));
        if(status==MH_OK) {
            created.push_back(&h);
            continue;
        }
        switch(h.failure) {
        case Failure::Required:
            rollback();
            reason=std::string("Hook creation failed for ")+h.name+": "+MH_StatusToString(status);
            return false;
        case Failure::Shortcuts: input_device_slot=0; break;
        case Failure::SongVisuals: song_visuals_ready=false; break;
        case Failure::Nemsys: nemsys_vtable=0; break;
        case Failure::JudgementMonitor: judgement_monitor::set_available(false); break;
        case Failure::Optional: break;
        }
        log(LogLevel::Warn,std::string("Optional hook unavailable: ")+h.name+" ("+MH_StatusToString(status)+")");
    }
    for (const auto* hook:created) {
        const auto queued=MH_QueueEnableHook(reinterpret_cast<void*>(image+hook->rva));
        debug_log("Game hook %s; queue enable=%s",hook->name,MH_StatusToString(queued));
        if(queued!=MH_OK) {
            rollback();
            reason=std::string("Hook queue failed for ")+hook->name+": "+MH_StatusToString(queued);
            return false;
        }
    }
    const auto status=MH_ApplyQueued();
    debug_log("Game hook activation; hooks=%zu apply=%s",created.size(),MH_StatusToString(status));
    if (status!=MH_OK) {
        for (const auto* hook:created) {
            auto* address=reinterpret_cast<void*>(image+hook->rva);
            MH_DisableHook(address); MH_RemoveHook(address);
        }
        reason=std::string("Hook activation failed: ")+MH_StatusToString(status); return false;
    }
    return true;
}
}
Session& game_session() { return session; }
bool install_game_hooks(HMODULE module,std::string& reason) {
    if (!native::validate(module,reason)) return false;
    log(LogLevel::Debug,reason);
    image=reinterpret_cast<Ptr>(module);
    const auto& build=native::profile();
    load_song_catalog(module);
    configure_game(build);
    if(!enable_hooks(build.points,reason)) return false;
    if(input_device_slot) log(LogLevel::Debug,"Game shortcuts ready");
    reason="Game hooks ready for "+std::string(build.version);
    return true;
}
}
