#include "native/profile.hpp"
#include "native/scan/profile_scan.hpp"
#include "native/scan/autoplay_resolver.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <limits>
#include <type_traits>

using namespace training::native;
namespace {
bool copy_readable(void* target,const void* source,std::size_t size) {
    __try { std::memcpy(target,source,size); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool snapshot(HMODULE module,std::vector<std::byte>& image,std::string& reason) {
    image.resize(module_bytes(module).size());
    const auto base=reinterpret_cast<std::uintptr_t>(module);
    std::size_t offset{};
    while (offset<image.size()) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<void*>(base+offset),&region,sizeof(region)) ||
            region.AllocationBase!=module) { reason="Game image mapping changed"; return false; }
        const auto end=reinterpret_cast<std::uintptr_t>(region.BaseAddress)+region.RegionSize;
        if (end<=base+offset) { reason="Invalid game image region"; return false; }
        const auto count=std::min(image.size()-offset,static_cast<std::size_t>(end-base-offset));
        const auto access=region.Protect&0xff;
        if (region.State==MEM_COMMIT && !(region.Protect&PAGE_GUARD) &&
            (access==PAGE_READONLY || access==PAGE_READWRITE || access==PAGE_WRITECOPY ||
             access==PAGE_EXECUTE_READ || access==PAGE_EXECUTE_READWRITE || access==PAGE_EXECUTE_WRITECOPY)) {
            if (!copy_readable(image.data()+offset,reinterpret_cast<void*>(base+offset),count)) {
                reason="Cannot snapshot readable game image"; return false;
            }
        }
        offset+=count;
    }
    return true;
}

template<class T> std::uint32_t relative(T address,std::uintptr_t base) {
    std::uintptr_t value{};
    if constexpr(std::is_pointer_v<T>) value=reinterpret_cast<std::uintptr_t>(address);
    else value=address;
    return value>base && value-base<=UINT32_MAX?static_cast<std::uint32_t>(value-base):0;
}
std::string ascii(std::wstring_view argument) {
    std::string text;
    for(const auto ch:argument) {
        if(ch>127) throw std::runtime_error("Expected an ASCII field name or version");
        text+=static_cast<char>(ch);
    }
    return text;
}
using Overrides=std::map<std::string,std::uint32_t>;
using Issues=std::vector<std::string>;
FixedProfile scan(HMODULE module,const Image& image,std::string_view version,Overrides overrides,Issues& issues) {
    Resolution found;
    std::string reason;
    if(!resolve_image(image.bytes,image.base,found,reason)) {
        std::cerr<<reason<<'\n';
        found=draft_image(image.bytes,image.base);
        issues=found.details;
    } else std::cout<<reason<<'\n';
    FixedProfile p{};
    p.version=version;
    p.pe=image.identity;
    p.world=found.world;
    p.result=found.result;
    p.chart_gauge_gain=found.chart_gauge_gain;
    p.camera=found.camera;
    p.direct_stage_data=found.direct_stage_data;
    auto& t=p.points;
#define TM_SYMBOL(name, kind) t.name.rva=static_cast<std::uint32_t>(found.addresses.name);
#include "native/profile_symbols.inc"
#undef TM_SYMBOL
    t.knob_note_vtable.rva=static_cast<std::uint32_t>(found.knob_draw.note_vtable);
    t.knob_render.rva=static_cast<std::uint32_t>(found.knob_draw.render);
    const auto automatic=training::autoplay_discovery::resolve(module);
    if(!automatic) issues.push_back(automatic.error);
    const auto& layout=automatic.layout;
    p.gauge=layout.gauge;
#define TM_FEATURE(name, kind, member) t.name.rva=relative(layout.member,image.base);
#define TM_OFFSET(name, member) t.name=layout.member;
#include "native/feature_symbols.inc"
#undef TM_OFFSET
#undef TM_FEATURE
    auto apply=[&](const char* name,std::uint32_t& value) {
        const auto it=overrides.find(name);
        if(it==overrides.end()) return;
        value=it->second;
        std::cout<<"Override "<<name<<" = 0x"<<std::hex<<value<<std::dec<<'\n';
        overrides.erase(it);
    };
    visit_points(p,[&](const char* name,PointKind kind,Point& point) {
        apply(name,point.rva);
        if(!point.rva && !absent(p,name)) issues.push_back(std::string(name)+": missing RVA");
        if(kind==PointKind::Code && image.has(point.rva,8,Access::Code))
            point.entry=read<std::uint64_t>(image.bytes,point.rva);
    });
#define TM_FEATURE(name, kind, member)
#define TM_OFFSET(name, member) apply(#name,t.name); if(!t.name) issues.push_back(#name ": missing offset");
#include "native/feature_symbols.inc"
#undef TM_OFFSET
#undef TM_FEATURE
    if(!overrides.empty()) throw std::runtime_error("Unknown override: "+overrides.begin()->first);
    auto compare=[&](const char* name,Point point,auto address) {
        const auto rva=relative(address,image.base);
        if(rva!=point.rva) issues.push_back(std::string(name)+": gameplay and native scans disagree");
    };
    if(automatic) {
        compare("world_update",t.world_update,layout.update);
        compare("world_vtable",t.world_vtable,layout.world_vtable);
        compare("game_timer_vtable",t.game_timer_vtable,layout.timer_vtable);
        compare("game_context_vtable",t.game_context_vtable,layout.context_vtable);
        compare("gauge_update",t.gauge_update,layout.judgment_gauge);
        compare("posteffect_event",t.posteffect_event,layout.song_visuals.post_event);
    }
    try { check_profile(image,p); }
    catch(const std::exception& error) { issues.push_back(error.what()); }
    return p;
}
void write_profile(std::ostream& out,const FixedProfile& p,const Issues& issues) {
    if(!issues.empty()) {
        out<<"#error Incomplete draft. Review the following points before registering this profile.\n";
        for(const auto& issue:issues) out<<"// REVIEW "<<issue<<'\n';
    }
    out<<"// RVAs relative to soundvoltex.dll. Code entries include an eight-byte guard.\n"
       <<"{\n    .version=\""<<p.version<<"\",\n"<<std::hex
       <<"    .pe={0x"<<p.pe.timestamp<<",0x"<<p.pe.entry<<",0x"<<p.pe.size<<"},\n"
       <<"    .points={\n";
    visit_points(p,[&](const char* name,PointKind kind,Point point) {
        out<<"        ."<<name<<"={0x"<<point.rva;
        if(kind==PointKind::Code && point.rva) out<<",0x"<<std::setfill('0')<<std::setw(16)<<point.entry<<"ULL";
        out<<"},";
        if(absent(p,name)) out<<" // Not present in this ABI";
        out<<'\n';
    });
    out<<std::dec;
#define TM_FEATURE(name, kind, member)
#define TM_OFFSET(name, member) out<<"        ." #name "="<<p.points.name<<",\n";
#include "native/feature_symbols.inc"
#undef TM_OFFSET
#undef TM_FEATURE
    const auto& w=p.world;
    const auto& r=p.result;
    const auto& c=p.camera;
    out<<"    },\n    .world={\n"
       <<"        .renderer="<<w.renderer<<", .input="<<w.input<<", .converter="<<w.converter<<", .forced_end="<<w.forced_end<<",\n"
       <<"        .music="<<w.music<<", .chart_path="<<w.chart_path<<", .audio_path="<<w.audio_path<<", .gauge_types="<<w.gauge_types<<",\n"
       <<"        .demo="<<w.demo<<", .special="<<w.special<<", .no_fail="<<w.no_fail<<", .battle="<<w.battle<<",\n    },\n"
       <<"    .result={\n"
       <<"        .stride="<<r.stride<<", .tag="<<r.tag<<", .excluded="<<r.excluded<<", .challenge_present="<<r.challenge_present<<",\n"
       <<"        .fixed_timed_limit="<<r.fixed_timed_limit<<", .tail_shift="<<r.tail_shift<<", .options_size="<<r.options_size<<",\n"
       <<"        .difficulty="<<r.difficulty<<", .hash_base="<<r.hash_base<<", .gauge_base="<<r.gauge_base<<", .gauge_stride="<<r.gauge_stride<<",\n    },\n"<<std::boolalpha
       <<"    .gauge={.failed_slot="<<p.gauge.failed_slot<<", .has_clear_flag="<<p.gauge.has_clear_flag<<"},\n"
       <<"    .chart_gauge_gain="<<p.chart_gauge_gain<<",\n    .direct_stage_data="<<p.direct_stage_data<<",\n"
       <<std::showpoint<<std::setprecision(std::numeric_limits<float>::max_digits10)
       <<"    .camera={"<<c.angle<<"f,{"<<c.center[0]<<','<<c.center[1]<<"},{"
       <<c.position[0]<<"f,"<<c.position[1]<<"f,"<<c.position[2]<<"f},{"
       <<c.rotation[0]<<"f,"<<c.rotation[1]<<"f,"<<c.rotation[2]<<"f},"<<c.verified<<"},\n},\n";
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc<4) {
        std::cerr<<"Usage: training_profile_gen <soundvoltex.dll> <10-digit version> <output-directory|new.inc> [name=0xRVA ...]\n";
        return 1;
    }
    try {
        const std::wstring_view id=argv[2];
        if(id.size()!=10 || id.find_first_not_of(L"0123456789")!=id.npos) throw std::runtime_error("Invalid version");
        const auto version=ascii(id);
        Overrides overrides;
        for(int i=4;i<argc;++i) {
            const std::wstring arg=argv[i];
            const auto split=arg.find(L'=');
            if(split==arg.npos || !split) throw std::runtime_error("Expected name=0xRVA or name=offset");
            const auto number=arg.substr(split+1);
            std::size_t end{};
            const auto value=std::stoull(number,&end,0);
            if(end!=number.size() || value>UINT32_MAX ||
               !overrides.emplace(ascii(arg.substr(0,split)),static_cast<std::uint32_t>(value)).second)
                throw std::runtime_error("Invalid or repeated override");
        }
        const auto path=std::filesystem::absolute(argv[1]);
        const auto module=LoadLibraryExW(path.c_str(),nullptr,DONT_RESOLVE_DLL_REFERENCES);
        if(!module) throw std::runtime_error("Cannot map input DLL, Windows error "+std::to_string(GetLastError()));
        struct Unload { HMODULE module; ~Unload() { FreeLibrary(module); } } unload{module};
        std::vector<std::byte> bytes;
        std::string reason;
        if(!snapshot(module,bytes,reason)) throw std::runtime_error(reason);
        const Image image(bytes,reinterpret_cast<std::uintptr_t>(module));
        std::filesystem::path output=argv[3];
        if(std::filesystem::is_directory(output)) {
            std::ostringstream name;
            name<<"profile_"<<std::hex<<std::setfill('0')<<std::setw(8)<<image.identity.timestamp
                <<'_'<<std::setw(8)<<image.identity.entry<<".inc";
            output/=name.str();
            std::cout<<name.str()<<'\n';
        }
        if(std::filesystem::exists(output)) throw std::runtime_error("Output already exists. Choose a new draft path.");
        Issues issues;
        const auto profile=scan(module,image,version,overrides,issues);
        std::ofstream out(output,std::ios::binary);
        write_profile(out,profile,issues);
        out.close();
        if(!out) throw std::runtime_error("Could not write profile");
        for(const auto& issue:issues) std::cerr<<"REVIEW "<<issue<<'\n';
        std::cout<<version<<(issues.empty()?": generated, review before registration\n":": incomplete draft\n");
        return issues.empty()?0:2;
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
