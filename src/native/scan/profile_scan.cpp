#include "native/scan/profile_scan.hpp"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>

namespace training::native {
namespace {
enum class Kind { Code, Vtable, Vtable2, Writable };
constexpr std::size_t symbol_count=static_cast<std::size_t>(Symbol::Count);
constexpr Kind kinds[]={
#define TM_SYMBOL(name, kind) Kind::kind,
#include "native/profile_symbols.inc"
#undef TM_SYMBOL
};
constexpr std::string_view names[]={
#define TM_SYMBOL(name, kind) #name,
#include "native/profile_symbols.inc"
#undef TM_SYMBOL
};
#include "native/scan/catalog.inc"
#include "native/scan/knob_draw_patterns.inc"

struct Pattern {
    struct Variant {
        std::size_t offset;
        std::vector<std::byte> original,replacement;
        std::string name;
    };
    std::vector<std::byte> bytes;
    std::vector<bool> fixed;
    std::vector<Variant> variants;
    std::vector<SelectorBounds> selectors;
    std::size_t key_start{},key_length{};
    explicit Pattern(const Anchor& anchor) {
        const std::string_view text=anchor.pattern;
        auto hex=[](char ch)->int {
            if (ch>='0' && ch<='9') return ch-'0';
            if (ch>='a' && ch<='f') return ch-'a'+10;
            if (ch>='A' && ch<='F') return ch-'A'+10;
            throw std::runtime_error("Invalid catalog hex digit");
        };
        if (text.empty() || text.size()%2 || text.size()>262144) throw std::runtime_error("Invalid catalog pattern size");
        for (std::size_t i=0;i<text.size();i+=2) {
            const bool wildcard=text.substr(i,2)=="??";
            bytes.push_back(wildcard?std::byte{}:static_cast<std::byte>((hex(text[i])<<4)|hex(text[i+1])));
            fixed.push_back(!wildcard);
        }
        auto decode=[&](std::string_view value) {
            if (value.empty() || value.size()%2 || value.size()>64) throw std::runtime_error("Invalid patch alternative size");
            std::vector<std::byte> decoded;
            for (std::size_t i=0;i<value.size();i+=2) decoded.push_back(static_cast<std::byte>((hex(value[i])<<4)|hex(value[i+1])));
            return decoded;
        };
        for (const auto& patch:anchor.patches) {
            Variant variant{patch.offset,decode(patch.original),decode(patch.replacement),std::string(patch.name)};
            const auto size=variant.original.size();
            if (patch.offset<32 || size!=variant.replacement.size() || patch.offset>bytes.size() || size>bytes.size()-patch.offset)
                throw std::runtime_error("Patch alternative overlaps entry or exceeds function bounds");
            for (std::size_t i=0;i<size;++i) {
                if (!fixed[patch.offset+i] || bytes[patch.offset+i]!=variant.original[i])
                    throw std::runtime_error("Patch alternative does not match fixed ABI bytes");
                fixed[patch.offset+i]=false;
            }
            variants.push_back(std::move(variant));
        }
        if(!anchor.selectors.empty() && (anchor.symbol!=Symbol::track_options || anchor.selectors.size()!=1))
            throw std::runtime_error("Unreviewed content-selector normalization");
        for(const auto& selector:anchor.selectors) {
            for(const auto offset:{selector.maximum,selector.exclusive,selector.fallback}) {
                if(offset<32 || offset>bytes.size() || bytes.size()-offset<4) throw std::runtime_error("Selector operand outside function");
                for(std::size_t j=0;j<4;++j) {
                    if(!fixed[offset+j]) throw std::runtime_error("Selector operand overlaps address or patch");
                    fixed[offset+j]=false;
                }
            }
            const auto maximum=read<std::uint32_t>(bytes,selector.maximum);
            if(maximum>255 || read<std::uint32_t>(bytes,selector.exclusive)!=maximum+1 ||
               read<std::uint32_t>(bytes,selector.fallback)>maximum) throw std::runtime_error("Invalid reviewed selector bounds");
            selectors.push_back(selector);
        }
        std::size_t run{};
        for (std::size_t i=0;i<bytes.size();++i) {
            run=fixed[i]?run+1:0;
            if (run>key_length && key_length<32) { key_length=run; key_start=i+1-run; }
        }
        if (key_length<8) throw std::runtime_error("Catalog anchor has insufficient fixed bytes");
    }
    bool matches(std::span<const std::byte> image,std::size_t at) const {
        if (at>image.size() || bytes.size()>image.size()-at) return false;
        for (std::size_t i=0;i<bytes.size();++i) if (fixed[i] && bytes[i]!=image[at+i]) return false;
        for (const auto& variant:variants) {
            const auto begin=image.begin()+at+variant.offset;
            if (!std::equal(variant.original.begin(),variant.original.end(),begin) &&
                !std::equal(variant.replacement.begin(),variant.replacement.end(),begin)) return false;
        }
        for(const auto& selector:selectors) {
            const auto maximum=read<std::uint32_t>(image,at+selector.maximum);
            if(maximum>255 || read<std::uint32_t>(image,at+selector.exclusive)!=maximum+1 ||
               read<std::uint32_t>(image,at+selector.fallback)>maximum) return false;
        }
        return true;
    }
};
// Audited virtual interface contracts shared by every supplied NABLA sample.
struct RttiMethod { Symbol symbol; unsigned slot; };
struct RttiInterface {
    const char* type; unsigned subobject;
    std::span<const RttiMethod> methods; Symbol table{Symbol::None}; bool alternative{};
};
constexpr RttiMethod world_methods[]={{Symbol::world_update,3},{Symbol::collect_result,7}};
constexpr RttiMethod timer_methods[]={{Symbol::timer_update,7}};
constexpr RttiMethod scene_methods[]={{Symbol::request_next,11}};
constexpr RttiMethod result_methods[]={{Symbol::serialize_result,14}};
constexpr RttiMethod camera_methods[]={{Symbol::camera_update,1}};
constexpr RttiMethod posteffect_methods[]={{Symbol::posteffect_event,1}};
constexpr RttiMethod shake_methods[]={{Symbol::posteffect_shake,2}};
constexpr RttiMethod hisp_methods[]={{Symbol::hisp_update,1}};
constexpr RttiMethod hisp_events[]={{Symbol::hisp_event,1}};
constexpr RttiMethod hud_events[]={{Symbol::gauge_hud_event,1}};
constexpr RttiMethod audio_methods[]={{Symbol::audio_feed,1}};
constexpr RttiInterface knob_note={".?AVTumamiNote@Game@@",0,{}};
constexpr RttiInterface interfaces[]={
    {".?AVGameWorldKFC@Game@@",0,world_methods,Symbol::world_vtable},
    {".?AVGameTimer@Game@@",0,timer_methods,Symbol::game_timer_vtable},
    {".?AVCBaseScene@@",0,scene_methods},
    {".?AVCStageResultGameData@@",0,result_methods,Symbol::stage_result_vtable},
    {".?AVCPlayerSettingGameData@@",0,{},Symbol::player_settings_vtable},
    {".?AVCameraUpdater@Game@@",8,camera_methods},
    {".?AVGamePostEffectView@Game@@",8,posteffect_methods},
    {".?AV?$_Func_impl_no_alloc@V<lambda_ab441f34bf477c931a8250d5bfec0a5a>@@_NM@std@@",0,shake_methods},
    {".?AVHispUpdater@Game@@",0,hisp_methods},
    {".?AVHispUpdater@Game@@",8,hisp_events},
    {".?AVGameHudView@Game@@",8,hud_events},
    {".?AV?$TimeStretchAudioFeeder@M$01@BMSoundLib2017@@",0,audio_methods,Symbol::None,true},
    {".?AV?$TimeStretchAudioFeeder@UF32Stereo@BMSoundLib2017@@M$01@BMSoundLib2017@@",0,audio_methods,Symbol::None,true},
};
struct RttiBindings {
    std::array<std::vector<std::size_t>,symbol_count> methods;
    std::array<std::size_t,symbol_count> tables{};
    KnobDrawLayout knob_draw;
    unsigned count{};
};
RttiBindings bind_interfaces(const Image& image) {
    // Cache the TypeDescriptor for primary and secondary interfaces of a class.
    std::map<std::string_view,std::vector<std::size_t>> descriptors;
    auto table=[&](const RttiInterface& contract)->std::size_t {
        const std::string_view type=contract.type;
        auto [entry,added]=descriptors.try_emplace(type);
        auto& type_descriptors=entry->second;
        if(added) for(const auto& s:image.sections)
            if((s.flags&IMAGE_SCN_MEM_READ) && !(s.flags&IMAGE_SCN_MEM_EXECUTE) && s.size>=type.size()+17) {
                const auto bytes=image.bytes.subspan(s.start,s.size);
                for(std::size_t i=16;i<=s.size-type.size()-1;++i)
                    if(bytes[i]==std::byte{'.'} && std::memcmp(bytes.data()+i,type.data(),type.size()+1)==0) type_descriptors.push_back(s.start+i-16);
            }
        if(type_descriptors.empty()) return 0;
        if(type_descriptors.size()!=1) throw std::runtime_error(std::string(type)+": RTTI descriptor ambiguous");
        std::vector<std::size_t> tables;
        for(const auto& s:image.sections) if(image.has(s.start,s.size,Access::ReadOnly) && s.size>=24)
            for(std::size_t at=s.start;at<=s.start+s.size-24;at+=4) {
                if(read<std::uint32_t>(image.bytes,at)!=1 || read<std::uint32_t>(image.bytes,at+4)!=contract.subobject ||
                   read<std::uint32_t>(image.bytes,at+8)!=0 || read<std::uint32_t>(image.bytes,at+12)!=type_descriptors[0] ||
                   read<std::uint32_t>(image.bytes,at+20)!=at ||
                   !image.has(read<std::uint32_t>(image.bytes,at+16),16,Access::ReadOnly)) continue;
                for(const auto& t:image.sections) if(image.has(t.start,t.size,Access::ReadOnly) && t.size>=16)
                    for(std::size_t p=t.start;p<=t.start+t.size-16;p+=8)
                        if(read<std::uintptr_t>(image.bytes,p)==image.base+at) tables.push_back(p+8);
            }
        if(tables.size()>1) throw std::runtime_error(std::string(type)+": RTTI vtable ambiguous");
        return tables.empty()?0:tables[0];
    };
    RttiBindings result;
    for(const auto& contract:interfaces) {
        const auto at=table(contract);
        if(!at) {
            if(contract.alternative) continue;
            throw std::runtime_error(std::string(contract.type)+": RTTI interface missing");
        }
        if(contract.table!=Symbol::None) result.tables[static_cast<std::size_t>(contract.table)]=at;
        for(const auto& method:contract.methods) {
            const auto slot=at+method.slot*8;
            if(!image.has(slot,8,Access::ReadOnly)) throw std::runtime_error("RTTI method outside vtable image");
            const auto target=read<std::uintptr_t>(image.bytes,slot);
            if(target<image.base || !image.has(target-image.base,1,Access::Code)) throw std::runtime_error("RTTI method outside executable image");
            auto& targets=result.methods[static_cast<std::size_t>(method.symbol)];
            if(std::find(targets.begin(),targets.end(),target-image.base)==targets.end()) targets.push_back(target-image.base);
        }
    }
    if(result.methods[static_cast<std::size_t>(Symbol::audio_feed)].empty()) throw std::runtime_error("TimeStretchAudioFeeder RTTI interface missing");
    result.count=static_cast<unsigned>(std::count_if(result.methods.begin(),result.methods.end(),[](const auto& x) { return !x.empty(); }));
    try {
        const auto note=table(knob_note);
        constexpr std::size_t draw_slot=5*sizeof(std::uintptr_t);
        if(note && image.has(note,draw_slot+sizeof(std::uintptr_t),Access::ReadOnly)) {
            const auto target=read<std::uintptr_t>(image.bytes,note+draw_slot);
            static const Pattern draws[]={
                Pattern({"TumamiNote::Draw",Symbol::None,pattern_knob_draw,{}}),
                Pattern({"TumamiNote::Draw",Symbol::None,pattern_knob_draw_exceed_gear,{}})
            };
            if(target>=image.base) {
                const auto rva=target-image.base;
                for(const auto& draw:draws)
                    if(image.has(rva,draw.bytes.size(),Access::Code) && draw.matches(image.bytes,rva)) {
                        result.knob_draw={note,rva};
                        break;
                    }
            }
        }
    } catch(const std::runtime_error&) {
        // Keep the reviewed base family available if a visual renderer changed.
    }
    return result;
}
std::vector<std::size_t> locate(const Image& image,const Anchor& anchor,const Pattern& pattern,std::span<const std::size_t> seeds={}) {
    std::vector<std::size_t> found;
    if(!seeds.empty()) {
        for(const auto seed:seeds) if(image.has(seed,pattern.bytes.size(),Access::Code) && pattern.matches(image.bytes,seed)) found.push_back(seed);
        if(found.empty()) throw std::runtime_error(std::string(anchor.name)+": RTTI method failed function/ABI verification");
        return found;
    }
    for (const auto& section:image.sections) {
        if (!(section.flags&IMAGE_SCN_MEM_EXECUTE) || !(section.flags&IMAGE_SCN_MEM_READ) ||
            section.flags&IMAGE_SCN_MEM_WRITE || section.size<pattern.bytes.size()) continue;
        const auto data=image.bytes.subspan(section.start,section.size);
        auto begin=data.begin(),end=data.end();
        const auto key=std::span(pattern.bytes).subspan(pattern.key_start,pattern.key_length);
        while (begin!=end) {
            const auto hit=std::search(begin,end,key.begin(),key.end());
            if (hit==end) break;
            const auto index=static_cast<std::size_t>(hit-data.begin());
            if (index>=pattern.key_start) {
                const auto candidate=section.start+index-pattern.key_start;
                if (image.has(candidate,pattern.bytes.size(),Access::Code) && pattern.matches(image.bytes,candidate)) {
                    found.push_back(candidate);
                    if (found.size()>256) throw std::runtime_error(std::string(anchor.name)+": excessive ambiguous candidates");
                }
            }
            begin=hit+1;
        }
    }
    if (found.empty()) throw std::runtime_error(std::string(anchor.name)+": function/ABI signature not found (layout changed or entry patched)");
    return found;
}
CameraDefaults camera_defaults(const Image& image,const Family& family,
                              const std::vector<std::vector<std::size_t>>& candidates) {
    auto index=[&](std::string_view name) {
        for(std::size_t i=0;i<family.anchors.size();++i) if(family.anchors[i].name==name) {
            if(candidates[i].size()!=1) throw std::runtime_error("Camera defaults: unresolved constructor");
            return i;
        }
        throw std::runtime_error("Camera defaults: verified constructor missing");
    };
    CameraDefaults result;
    const auto world=index("camera_world_constructor"),at=candidates[world].front();
    // Constructor MOVSS -> UCOMISS pairs identify each component by its
    // destination member. Read their already-validated RIP-relative targets;
    // do not assume global addresses, adjacency, or reference-table indices.
    for(unsigned group=0;group<2;++group) for(unsigned axis=0;axis<3;++axis) {
        unsigned found=0;
        for(const auto& ref:family.anchors[world].references) {
            if(ref.access!=Access::Writable || ref.kind!=ReferenceKind::Relative32 || ref.operand<4) continue;
            const auto load=read<std::uint32_t>(image.bytes,at+ref.operand-4);
            const auto compare=read<std::uint16_t>(image.bytes,at+ref.next);
            const auto modrm=read<unsigned char>(image.bytes,at+ref.next+2);
            if((load!=0x0d100ff3 && load!=0x05100ff3) || compare!=0x2e0f ||
                modrm!=(load==0x0d100ff3?0x89:0x81) ||
                read<std::uint32_t>(image.bytes,at+ref.next+3)!=(group?240u:216u)+axis*4) continue;
            const auto target=static_cast<std::int64_t>(at+ref.next)+read<std::int32_t>(image.bytes,at+ref.operand);
            if(target<0 || !image.has(static_cast<std::size_t>(target),sizeof(float),Access::Writable))
                throw std::runtime_error("Camera defaults: vector outside native data");
            (group?result.rotation:result.position)[axis]=read<float>(image.bytes,static_cast<std::size_t>(target));
            ++found;
        }
        if(found!=1) throw std::runtime_error("Camera defaults: missing or ambiguous native vector");
    }
    const auto engine=index("camera_engine_constructor"),entry=candidates[engine].front();
    const auto size=std::strlen(family.anchors[engine].pattern)/2;
    constexpr unsigned char prefix[]{0x89,0xbe,0xa8,1,0,0,0xc7,0x86,0xac,1,0,0};
    constexpr unsigned char second[]{0xc7,0x86,0xb0,1,0,0};
    unsigned centers=0;
    for(std::size_t offset=0;offset+26<=size;++offset) {
        const auto p=image.bytes.data()+entry+offset;
        if(std::memcmp(p,prefix,sizeof(prefix)) || std::memcmp(p+16,second,sizeof(second))) continue;
        // The full constructor guard verifies EDI was cleared before the
        // angle store. The two integer center coordinates are immediates.
        result.angle=0.f;
        result.center={read<std::int32_t>(image.bytes,entry+offset+12),read<std::int32_t>(image.bytes,entry+offset+22)};
        ++centers;
    }
    if(centers!=1) throw std::runtime_error("Camera defaults: missing or ambiguous native center");
    result.verified=true;
    if(!result) throw std::runtime_error("Camera defaults: invalid native values");
    return result;
}
bool resolve_family(const Image& image,const RttiBindings& bindings,
                    const Family& family,Resolution& result,std::string& reason) {
    result={};
    try {
        const auto base=image.base;
        if (family.anchors.empty()) throw std::runtime_error("Empty ABI family");
        std::array<std::size_t,symbol_count> symbols{};
        std::vector<std::vector<std::size_t>> candidates;
        std::vector<Pattern> patterns;
        auto assign=[&](Symbol symbol,std::size_t rva) {
            const auto i=static_cast<std::size_t>(symbol);
            if (i>=symbol_count) throw std::runtime_error("Invalid catalog symbol");
            if (symbols[i] && symbols[i]!=rva) throw std::runtime_error(std::string(names[i])+": conflicting references");
            symbols[i]=rva;
        };
        for(std::size_t i=0;i<symbol_count;++i) {
            if(bindings.tables[i]) assign(static_cast<Symbol>(i),bindings.tables[i]);
            if(bindings.methods[i].size()==1) assign(static_cast<Symbol>(i),bindings.methods[i].front());
        }
        for (const auto& anchor:family.anchors) {
            patterns.emplace_back(anchor);
            const auto seeds=anchor.symbol==Symbol::None?std::span<const std::size_t>{}:
                std::span<const std::size_t>(bindings.methods[static_cast<std::size_t>(anchor.symbol)]);
            candidates.push_back(locate(image,anchor,patterns.back(),seeds));
        }
        std::map<unsigned,std::size_t> identities;
        auto inspect=[&](std::size_t i,std::size_t at,bool commit) {
            const auto& anchor=family.anchors[i];
            if (anchor.symbol!=Symbol::None) {
                const auto previous=symbols[static_cast<std::size_t>(anchor.symbol)];
                if (previous && previous!=at) throw std::runtime_error("caller points to a different function");
            }
            std::map<unsigned,std::size_t> local;
            for (const auto& ref:anchor.references) {
                const auto& pattern=patterns[i];
                if (ref.operand>pattern.bytes.size() || pattern.bytes.size()-ref.operand<4 ||
                    ref.next>pattern.bytes.size() || !ref.identity)
                    throw std::runtime_error("Invalid catalog reference");
                for (std::size_t j=0;j<4;++j) if (pattern.fixed[ref.operand+j])
                    throw std::runtime_error("Catalog address operand is not wildcarded");
                const std::int64_t target=ref.kind==ReferenceKind::Relative32?
                    static_cast<std::int64_t>(at+ref.next)+read<std::int32_t>(image.bytes,at+ref.operand):
                    read<std::uint32_t>(image.bytes,at+ref.operand);
                if (target<0 || static_cast<std::uint64_t>(target)>=image.bytes.size())
                    throw std::runtime_error(std::string(anchor.name)+": reference outside module");
                const auto rva=static_cast<std::size_t>(target);
                if (ref.access==Access::Internal) {
                    if (ref.internal>=pattern.bytes.size() || rva!=at+ref.internal)
                        throw std::runtime_error(std::string(anchor.name)+": changed internal dispatch table");
                } else if (!image.has(rva,1,ref.access))
                    throw std::runtime_error(std::string(anchor.name)+": reference section mismatch");
                const auto known=identities.find(ref.identity);
                const auto [entry,inserted]=local.emplace(ref.identity,rva);
                if ((!inserted && entry->second!=rva) || (known!=identities.end() && known->second!=rva))
                    throw std::runtime_error(std::string(anchor.name)+": inconsistent native reference graph");
                if (ref.target!=Symbol::None) {
                    const auto previous=symbols[static_cast<std::size_t>(ref.target)];
                    if (previous && previous!=rva) throw std::runtime_error("native symbol reference mismatch");
                    if (commit) assign(ref.target,rva);
                }
            }
            if (commit) {
                identities.insert(local.begin(),local.end());
                if (anchor.symbol!=Symbol::None) assign(anchor.symbol,at);
            }
        };
        std::vector<bool> committed(family.anchors.size());
        bool changed=true;
        while (changed) {
            changed=false;
            for (std::size_t i=0;i<family.anchors.size();++i) {
                auto& matches=candidates[i];
                std::string rejected;
                std::erase_if(matches,[&](std::size_t at) {
                    try { inspect(i,at,false); return false; }
                    catch (const std::exception& error) { rejected=error.what(); return true; }
                });
                if (matches.empty()) throw std::runtime_error(std::string(family.anchors[i].name)+": "+rejected);
                if (matches.size()==1 && !committed[i]) {
                    inspect(i,matches.front(),true); committed[i]=true; changed=true;
                }
            }
        }
        for (std::size_t i=0;i<candidates.size();++i) if (candidates[i].size()!=1)
            throw std::runtime_error(std::string(family.anchors[i].name)+": ambiguous signature after reference-graph checks");
        Resolution resolved; resolved.family=family.name; resolved.world=family.world;
        resolved.knob_draw=bindings.knob_draw;
        resolved.camera=camera_defaults(image,family,candidates);
        resolved.result=family.result; resolved.chart_gauge_gain=family.chart_gauge_gain; resolved.interface_methods=bindings.count;
        resolved.direct_stage_data=family.direct_stage_data;
        for (std::size_t i=0;i<patterns.size();++i) for (const auto& variant:patterns[i].variants) {
            const auto begin=image.bytes.begin()+candidates[i].front()+variant.offset;
            if (std::equal(variant.replacement.begin(),variant.replacement.end(),begin))
                resolved.details.push_back("Compatible runtime patch: "+variant.name);
        }
        for(std::size_t i=0;i<patterns.size();++i) for(const auto& selector:patterns[i].selectors) {
            const auto maximum=read<std::uint32_t>(image.bytes,candidates[i].front()+selector.maximum);
            const auto fallback=read<std::uint32_t>(image.bytes,candidates[i].front()+selector.fallback);
            if(maximum!=read<std::uint32_t>(patterns[i].bytes,selector.maximum) || fallback!=read<std::uint32_t>(patterns[i].bytes,selector.fallback))
                resolved.details.push_back("Compatible content selector: maximum="+std::to_string(maximum)+", fallback="+std::to_string(fallback));
        }
        std::size_t verified{};
        for (std::size_t i=0;i<symbol_count;++i) {
            const auto rva=symbols[i];
            const auto symbol=static_cast<Symbol>(i);
            const bool absent=(symbol==Symbol::gauge_chart_options && !family.chart_gauge_gain) ||
                (symbol==Symbol::timed_stage_limit && family.result.fixed_timed_limit!=0) ||
                (symbol==Symbol::stage_data && family.direct_stage_data) ||
                (symbol==Symbol::stage_data_slot && !family.direct_stage_data);
            if(absent) {
                if(rva) throw std::runtime_error("Unexpected interface in legacy ABI family");
                continue;
            }
            const auto access=kinds[i]==Kind::Code?Access::Code:kinds[i]==Kind::Writable?Access::Writable:Access::ReadOnly;
            const auto slots=kinds[i]==Kind::Vtable?3u:kinds[i]==Kind::Vtable2?2u:0u;
            const bool wide=symbol==Symbol::matching || symbol==Symbol::player_settings ||
                symbol==Symbol::stage_data_slot || symbol==Symbol::draw_frame_period;
            const auto size=slots?slots*8u:wide?8u:4u;
            if (!rva || !image.has(rva,size,access)) throw std::runtime_error(std::string(names[i])+": unresolved or invalid symbol");
            if (slots) {
                if (rva%8) throw std::runtime_error(std::string(names[i])+": unaligned vtable");
                for (unsigned j=0;j<slots;++j) {
                    const auto function=read<std::uintptr_t>(image.bytes,rva+j*8);
                    if (function<base || !image.has(function-base,1,Access::Code))
                        throw std::runtime_error(std::string(names[i])+": invalid vtable slot");
                }
            }
            ++verified;
        }
        std::size_t index{};
#define TM_SYMBOL(name, kind) resolved.addresses.name=symbols[index++];
#include "native/profile_symbols.inc"
#undef TM_SYMBOL
        reason=resolved.family+": "+std::to_string(family.anchors.size())+" function/ABI guards and "+
            std::to_string(verified)+" dynamic symbols verified";
        result=std::move(resolved); return true;
    } catch (const std::exception& error) { reason=error.what(); return false; }
}
}
std::span<const Family> families() { return catalog; }
bool resolve_image(std::span<const std::byte> bytes,std::uintptr_t base,const Family& family,Resolution& result,std::string& reason) {
    result={};
    try { const Image image(bytes,base); const auto bindings=bind_interfaces(image); return resolve_family(image,bindings,family,result,reason); }
    catch(const std::exception& error) { reason=error.what(); return false; }
}
bool resolve_image(std::span<const std::byte> bytes,std::uintptr_t base,Resolution& result,std::string& reason) {
    result={};
    try {
        const Image image(bytes,base); const auto bindings=bind_interfaces(image);
        Resolution resolved; std::string failures,success;
        for(const auto& family:catalog) {
            Resolution candidate; std::string detail;
            if(resolve_family(image,bindings,family,candidate,detail)) {
                if(!resolved.family.empty()) throw std::runtime_error("Ambiguous native ABI families; no game hooks installed");
                resolved=std::move(candidate); success=std::move(detail);
            } else failures+=std::string(family.name)+": "+detail+"; ";
        }
        if(resolved.family.empty()) throw std::runtime_error("No compatible native ABI. No game hooks installed. "+failures);
        result=std::move(resolved); reason=std::move(success); return true;
    } catch(const std::exception& error) { reason=error.what(); return false; }
}
Resolution draft_image(std::span<const std::byte> bytes,std::uintptr_t base) {
    const Image image(bytes,base);
    RttiBindings bindings;
    std::string rtti_error;
    try { bindings=bind_interfaces(image); }
    catch(const std::runtime_error& e) { rtti_error=e.what(); }
    Resolution best;
    std::size_t best_score{};
    for(const auto& family:catalog) {
        Resolution draft;
        draft.family=family.name;
        draft.world=family.world;
        draft.result=family.result;
        draft.chart_gauge_gain=family.chart_gauge_gain;
        draft.direct_stage_data=family.direct_stage_data;
        draft.knob_draw=bindings.knob_draw;
        if(!rtti_error.empty()) draft.details.push_back(rtti_error);
        std::array<std::vector<std::size_t>,symbol_count> evidence=bindings.methods;
        for(std::size_t i=0;i<symbol_count;++i)
            if(bindings.tables[i]) evidence[i].push_back(bindings.tables[i]);
        std::vector<std::vector<std::size_t>> hits(family.anchors.size());
        std::size_t score{};
        for(std::size_t i=0;i<hits.size();++i) {
            const auto& anchor=family.anchors[i];
            try {
                const Pattern pattern(anchor);
                const auto seeds=anchor.symbol==Symbol::None?std::span<const std::size_t>{}:
                    std::span<const std::size_t>(bindings.methods[static_cast<std::size_t>(anchor.symbol)]);
                hits[i]=locate(image,anchor,pattern,seeds);
                if(hits[i].size()!=1) {
                    draft.details.push_back(std::string(anchor.name)+": multiple candidates");
                    continue;
                }
                ++score;
                const auto at=hits[i].front();
                if(anchor.symbol!=Symbol::None) evidence[static_cast<std::size_t>(anchor.symbol)].push_back(at);
                for(const auto& ref:anchor.references) if(ref.target!=Symbol::None) {
                    const std::int64_t target=ref.kind==ReferenceKind::Relative32?
                        static_cast<std::int64_t>(at+ref.next)+read<std::int32_t>(image.bytes,at+ref.operand):
                        read<std::uint32_t>(image.bytes,at+ref.operand);
                    if(target>0 && image.has(static_cast<std::size_t>(target),1,ref.access))
                        evidence[static_cast<std::size_t>(ref.target)].push_back(static_cast<std::size_t>(target));
                }
            } catch(const std::runtime_error& e) { draft.details.push_back(e.what()); }
        }
        if(!best.family.empty() && score<=best_score) continue;
        try { draft.camera=camera_defaults(image,family,hits); }
        catch(const std::runtime_error& e) { draft.details.push_back(e.what()); }
        std::size_t index{};
        auto candidate=[&]() -> std::uintptr_t {
            const auto i=index++;
            auto& values=evidence[i];
            if(values.empty()) return 0;
            std::sort(values.begin(),values.end());
            if(values.front()==values.back()) return values.front();
            draft.details.push_back(std::string(names[i])+": conflicting RVAs");
            return 0;
        };
#define TM_SYMBOL(name, kind) draft.addresses.name=candidate();
#include "native/profile_symbols.inc"
#undef TM_SYMBOL
        best_score=score;
        best=std::move(draft);
    }
    best.details.insert(best.details.begin(),best.family+": "+std::to_string(best_score)+
        " unique anchors. Check all inferred layouts and the reference graph.");
    return best;
}
}
