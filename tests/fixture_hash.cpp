#include "native_fixture.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <array>
#include <fstream>
#include <filesystem>
#include <vector>
namespace native_fixture {
std::string hash_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    BCRYPT_ALG_HANDLE alg{}; BCRYPT_HASH_HANDLE hash{};
    if (BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return {};
    DWORD n{}, got{};
    if (BCryptGetProperty(alg,BCRYPT_OBJECT_LENGTH,reinterpret_cast<PUCHAR>(&n),sizeof(n),&got,0)<0) {
        BCryptCloseAlgorithmProvider(alg,0); return {};
    }
    std::vector<UCHAR> object(n);
    if (BCryptCreateHash(alg,&hash,object.data(),n,nullptr,0,0)<0) {
        BCryptCloseAlgorithmProvider(alg,0); return {};
    }
    bool ok=true;
    std::array<char,65536> block{};
    while (in) {
        in.read(block.data(),block.size());
        if (in.gcount() && BCryptHashData(hash,reinterpret_cast<PUCHAR>(block.data()),static_cast<ULONG>(in.gcount()),0)<0) { ok=false; break; }
    }
    if (in.bad()) ok=false;
    std::array<UCHAR,32> digest{};
    ok=ok && BCryptFinishHash(hash,digest.data(),static_cast<ULONG>(digest.size()),0)>=0;
    BCryptDestroyHash(hash); BCryptCloseAlgorithmProvider(alg,0);
    if (!ok) return {};
    std::string result;
    for (auto b:digest) { result += "0123456789abcdef"[b>>4]; result += "0123456789abcdef"[b&15]; }
    return result;
}
}
