#include "native/profile.hpp"
#include <sstream>

namespace training::native {
namespace {
constexpr FixedProfile catalog[]={
#include "native/profile_catalog.inc"
};
static_assert([] {
    for(const auto& p:catalog) {
        if(p.version.empty() || !p.pe.timestamp || !p.pe.entry || !p.pe.size) return false;
        for(const auto& other:catalog)
            if(&p!=&other && (p.pe==other.pe || p.version==other.version)) return false;
    }
    return true;
}(),"Invalid or duplicate version/PE identity in fixed profile catalog");

constexpr FixedProfile empty{};
const FixedProfile* active=&empty;
bool validate_module(HMODULE module,std::string& reason) {
    try {
        const Image image(module_bytes(module),reinterpret_cast<std::uintptr_t>(module));
        const auto* profile=lookup_profile(image.identity);
        std::ostringstream id;
        id<<std::hex<<"TimeDateStamp=0x"<<image.identity.timestamp<<" AddressOfEntryPoint=0x"
          <<image.identity.entry<<" SizeOfImage=0x"<<image.identity.size;
        if(!profile) {
            reason="Unsupported game DLL. No fixed profile for "+id.str();
            return false;
        }
        reason="Fixed profile "+std::string(profile->version)+" "+id.str();
        check_profile(image,*profile);
        active=profile;
        return true;
    } catch(const std::exception& e) {
        if(!reason.empty()) reason+=": ";
        reason+=e.what();
        return false;
    }
}
}
std::span<const FixedProfile> profiles() { return catalog; }
const FixedProfile* lookup_profile(PeIdentity pe) {
    for(const auto& profile:catalog)
        if(profile.pe==pe) return &profile;
    return nullptr;
}
const FixedProfile& profile() { return *active; }
std::uintptr_t stage_result(std::uintptr_t image) {
    __try {
        const auto& a=profile().points;
        if(!image || !a.stage_result_vtable.rva) return 0;
        const auto object=a.stage_data_slot.rva?*reinterpret_cast<const std::uintptr_t*>(image+a.stage_data_slot.rva):
            a.stage_data.rva?reinterpret_cast<std::uintptr_t(__fastcall*)()>(image+a.stage_data.rva)():0;
        return object && *reinterpret_cast<const std::uintptr_t*>(object)==image+a.stage_result_vtable.rva?object:0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
bool validate(HMODULE module,std::string& reason) {
    active=&empty;
    reason.clear();
    __try { return validate_module(module,reason); }
    __except(EXCEPTION_EXECUTE_HANDLER) {
        reason="Cannot read fixed game profile locations";
        return false;
    }
}
}
