#pragma once
#include <windows.h>
#include <cstdint>
#include "game/song_visuals.hpp"
#include "native/native_layout.hpp"

namespace training::autoplay_discovery {
struct Layout {
    song_visuals::Layout song_visuals;
    std::uintptr_t update{}, draw{}, judge{};
    std::uintptr_t note_gate{};
    std::uintptr_t judgment_event{}, judgment_gauge{}, judgment_color_option{};
    std::uintptr_t judgment_gauge_vtable{};
    std::uint32_t judgment_gauge_operand{};
    native::GaugeLayout gauge{};
    std::uintptr_t nemsys_vtable{}, nemsys_transform{}, nemsys_update{};
    std::uintptr_t button_bomb_vtable{}, button_bomb_update{};
    std::uintptr_t knob_bomb_vtable{}, knob_bomb_event{}, knob_bomb_primary_vtable{}, knob_bomb_update{};
    std::uintptr_t judge_line_vtable{}, judge_line_update{}, cursor_vtable{}, cursor_event{};
    std::uintptr_t world_vtable{}, context_vtable{}, timer_vtable{};
    std::uintptr_t input_device_slot{},input_check_vtable{},input_check_update{};
    std::uint32_t context{}, flags{}, timer{}, time_base{}, time_offset{}, time_enabled{}, s_critical_flag{};
};
struct Result {
    Layout layout{};
    const char* error{};
    explicit operator bool() const { return error == nullptr; }
};
// Offline only. On failure, layout may retain independent draft candidates.
Result resolve(HMODULE module);
}
