#pragma once
#include <cstddef>
#include <array>
#include <cmath>
#include <cstdint>

namespace training::native {
// Values read from verified native constructors and their referenced data.
// This is independent of any song's initial camera events.
struct CameraDefaults {
    float angle{};
    std::array<std::int32_t,2> center{};
    std::array<float,3> position{},rotation{};
    bool verified{};
    explicit operator bool() const {
        if(!verified || !std::isfinite(angle) || std::fabs(angle)>=1e6f) return false;
        for(auto value:center) if(value<=-1000000 || value>=1000000) return false;
        for(const auto& vector:{position,rotation})
            for(float value:vector) if(!std::isfinite(value) || std::fabs(value)>=1e6f) return false;
        return true;
    }
};
// Version-specific fields. Unchanged object prefixes stay in their owner.
struct WorldLayout {
    std::size_t renderer{584}, input{568}, converter{552};
    std::size_t forced_end{601}, music{624}, chart_path{1040}, audio_path{1008};
    std::size_t gauge_types{1184};
    std::size_t demo{1536}, special{1544}, no_fail{1550}, battle{1560};
    bool operator==(const WorldLayout&) const = default;
};
struct GaugeLayout {
    unsigned failed_slot{17};
    // Older 12-byte history entries store clear and failed at bytes 8 and 9.
    // The new entry stores only failed at byte 8.
    bool has_clear_flag{true};
};
struct ResultLayout {
    static constexpr std::size_t record_capacity=1728, options_capacity=236;
    std::size_t stride{record_capacity}, tag{1716}, excluded{1726}, challenge_present{1720};
    // Zero means the native getter exists. EG and initial NABLA inline a limit of 3.
    unsigned fixed_timed_limit{};
    std::size_t tail_shift{};
    // A zero hash_base means the prefix contains no inline hash table.
    std::size_t options_size{options_capacity}, difficulty{244}, hash_base{808}, gauge_base{872}, gauge_stride{276};
    // Translate the fields used by practice records. EG has smaller options,
    // prefix and gauge entries; these regions do not share one tail delta.
    std::size_t field(std::size_t offset) const {
        if(offset>=1700) return offset-tail_shift;
        if(offset>=872) return gauge_base+(offset-872)/276*gauge_stride+(offset-872)%276;
        if(offset>=808) return hash_base+offset-808;
        if(offset>=244) return difficulty+offset-244;
        return offset;
    }
    // Check the full regions written by PracticeStageRecord. Bound each
    // operand before adding or multiplying offsets from a manually edited table.
    constexpr bool valid() const {
        if(stride>record_capacity || stride<16 || stride%8 || tail_shift>1700) return false;
        const auto tail=1700-tail_shift;
        return options_size>=94 && options_size<=options_capacity &&
            4+options_size<=difficulty && difficulty<=stride-4 && difficulty%4==0 &&
            difficulty+4<=gauge_base && gauge_base<=stride && gauge_base%4==0 &&
            (!hash_base || (difficulty+4<=hash_base && hash_base<=stride && hash_base%8==0 &&
                            hash_base+64<=gauge_base)) &&
            gauge_stride>=4 && gauge_stride<=stride && gauge_stride%4==0 &&
            gauge_base+3*gauge_stride<=tail && tail%4==0 && tail+12<=tag &&
            tag<=stride-4 && tag%4==0 && tag+4<=excluded && excluded<stride &&
            (!challenge_present || (tag+4<=challenge_present && challenge_present<excluded));
    }
    bool operator==(const ResultLayout&) const = default;
};
}
