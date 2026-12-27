#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace hp_lsfg {
enum class Cache { Fp16, Fp32 };
// Extract precompiled SPIR-V sets from a user-supplied Lossless.dll.
// FP32 set (ids 353..400) is required; FP16 set (304..351) is best-effort.
// Returns 0 ok, -1 unreadable DLL, -2 FP32 set incomplete, -4 write failed.
int extract(const std::string &dll_path, const std::string &cache_dir);
std::vector<uint8_t> load(const std::string &cache_dir, uint32_t id, Cache c);
uint32_t name_to_id(const std::string &name);            // base id 255..302, 0 unknown
uint32_t name_to_id(const std::string &name, Cache c);   // offset id, 0 unknown
bool available(const std::string &cache_dir, Cache c);
} // namespace hp_lsfg
