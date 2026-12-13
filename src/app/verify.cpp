#include "native/profile.hpp"
#include <MinHook.h>
#include <iostream>
#include <string_view>
// Inspect a mapped image without resolving imports, executing game code or DllMain.
void dummy() {}
int wmain(int argc,wchar_t** argv) {
    // Accept the legacy flag for existing scripts. Every profile includes autoplay.
    const bool legacy_flag=argc==3 && std::wstring_view(argv[2])==L"--require-autoplay";
    if(argc!=2 && !legacy_flag) { std::wcerr<<L"Usage: training_verify.exe <soundvoltex.dll>\n"; return 1; }
    auto module=LoadLibraryExW(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES);
    if(!module) { std::cerr<<"Map failed: "<<GetLastError()<<'\n'; return 2; }
    std::string reason;
    if(!training::native::validate(module,reason)) { std::cerr<<reason<<'\n'; FreeLibrary(module); return 3; }
    std::cout<<reason<<'\n';
    if(MH_Initialize()!=MH_OK) { FreeLibrary(module); return 4; }
    using namespace training::native;
    const auto& build=profile();
    const auto& w=build.world;
    std::cout<<"World layout: music="<<w.music<<", renderer="<<w.renderer
        <<", forced_end="<<w.forced_end<<", gauge_types="<<w.gauge_types
        <<", no_fail="<<w.no_fail<<", battle="<<w.battle<<'\n';
    const auto& r=build.result;
    const auto& camera=build.camera;
    std::cout<<"Native camera defaults: position="<<camera.position[0]<<','<<camera.position[1]<<','<<camera.position[2]
        <<" rotation="<<camera.rotation[0]<<','<<camera.rotation[1]<<','<<camera.rotation[2]
        <<" angle="<<camera.angle<<" center="<<camera.center[0]<<','<<camera.center[1]<<'\n';
    std::cout<<"Result layout: stride="<<r.stride<<", excluded="<<r.excluded
        <<", tail_shift="<<r.tail_shift<<", fixed_timed_limit="<<r.fixed_timed_limit
        <<", chart_gauge_gain="<<build.chart_gauge_gain<<'\n';
    const auto& points=build.points;
    const auto base=reinterpret_cast<std::uintptr_t>(module);
    struct Target { const char* name; std::uint32_t rva; };
    const Target targets[]={
#define TM_HOOK(name, point, policy) {#name,points.point.rva},
#include "native/game_hooks.inc"
#undef TM_HOOK
    };
    bool ok=true;
    for(const auto& target:targets) {
        auto* address=reinterpret_cast<void*>(base+target.rva);
        void* original{};
        const auto status=MH_CreateHook(address,reinterpret_cast<void*>(dummy),&original);
        std::cout<<target.name<<" RVA 0x"<<std::hex<<target.rva<<": "<<MH_StatusToString(status)<<'\n';
        if(status!=MH_OK) ok=false;
    }
    MH_Uninitialize(); FreeLibrary(module);
    std::cout<<"No hooks enabled; no game code executed.\n";
    return ok?0:5;
}
