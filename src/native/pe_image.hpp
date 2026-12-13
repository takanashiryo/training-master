#pragma once
#include <windows.h>
#include <psapi.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

namespace training::native {
inline std::span<const std::byte> module_bytes(HMODULE module) {
    MODULEINFO info{};
    if (!module || !K32GetModuleInformation(GetCurrentProcess(),module,&info,sizeof(info)) ||
        !info.SizeOfImage || info.SizeOfImage>512u*1024u*1024u)
        throw std::runtime_error("Cannot inspect mapped game module");
    return {reinterpret_cast<const std::byte*>(module),info.SizeOfImage};
}
struct PeIdentity {
    std::uint32_t timestamp{},entry{},size{};
    bool operator==(const PeIdentity&) const = default;
};
enum class Access { Code, ReadOnly, Writable, Internal, ImageBase };
template<class T> T read(std::span<const std::byte> image,std::size_t offset) {
    if (offset>image.size() || sizeof(T)>image.size()-offset) throw std::runtime_error("Truncated PE/reference");
    T value; std::memcpy(&value,image.data()+offset,sizeof(value)); return value;
}
struct Section { std::size_t start,size; DWORD flags; };
struct Image {
    std::span<const std::byte> bytes;
    std::uintptr_t base;
    std::vector<Section> sections;
    PeIdentity identity{};
    explicit Image(std::span<const std::byte> data,std::uintptr_t address):bytes(data),base(address) {
        const auto dos=read<IMAGE_DOS_HEADER>(bytes,0);
        if (dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<0) throw std::runtime_error("Invalid DOS header");
        const auto offset=static_cast<std::size_t>(dos.e_lfanew);
        const auto nt=read<IMAGE_NT_HEADERS64>(bytes,offset);
        if (nt.Signature!=IMAGE_NT_SIGNATURE || nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 ||
            nt.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt.FileHeader.SizeOfOptionalHeader<sizeof(IMAGE_OPTIONAL_HEADER64) ||
            !nt.FileHeader.NumberOfSections || nt.FileHeader.NumberOfSections>96 ||
            nt.OptionalHeader.SizeOfImage>bytes.size() || nt.OptionalHeader.SizeOfImage<sizeof(nt) ||
            bytes.size()>std::numeric_limits<std::uintptr_t>::max()-base)
            throw std::runtime_error("Unsupported or truncated x64 PE layout");
        identity={nt.FileHeader.TimeDateStamp,nt.OptionalHeader.AddressOfEntryPoint,nt.OptionalHeader.SizeOfImage};
        bytes=bytes.first(nt.OptionalHeader.SizeOfImage);
        const auto table=offset+sizeof(DWORD)+sizeof(IMAGE_FILE_HEADER)+nt.FileHeader.SizeOfOptionalHeader;
        for (unsigned i=0;i<nt.FileHeader.NumberOfSections;++i) {
            const auto section=read<IMAGE_SECTION_HEADER>(bytes,table+i*sizeof(IMAGE_SECTION_HEADER));
            const auto start=section.VirtualAddress,size=section.Misc.VirtualSize;
            if (!size || start>bytes.size() || size>bytes.size()-start) throw std::runtime_error("Invalid section bounds");
            for (const auto& other:sections)
                if (start<other.start+other.size && other.start<static_cast<std::size_t>(start)+size)
                    throw std::runtime_error("Overlapping PE sections");
            sections.push_back({start,size,section.Characteristics});
        }
    }
    bool has(std::size_t rva,std::size_t size,Access access) const {
        if (access==Access::ImageBase) return rva==0;
        for (const auto& s:sections) if (rva>=s.start && size<=s.size && rva-s.start<=s.size-size) {
            if (!(s.flags&IMAGE_SCN_MEM_READ)) return false;
            const bool exec=(s.flags&IMAGE_SCN_MEM_EXECUTE)!=0,write=(s.flags&IMAGE_SCN_MEM_WRITE)!=0;
            return access==Access::Code?exec&&!write:access==Access::Writable?write&&!exec:!exec&&!write;
        }
        return false;
    }
};
}
