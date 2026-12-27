#include "shader_extract.hpp"
#include <pe-parse/parse.h>
#include <android/log.h>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sys/stat.h>
#include <unordered_map>
#include <exception>
#include <dxbc_modinfo.h>
#include <dxbc_module.h>
#include <dxbc_reader.h>
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "hp-lsfg", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "hp-lsfg", __VA_ARGS__)
namespace {
// Base shader resource ids in Lossless.dll. FP16 SPIR-V lives at id+49,
// FP32 SPIR-V at id+98.
constexpr uint32_t kBaseIds[] = {
  255,256,257,258,259,260,261,262,263,264,265,266,267,268,269,270,
  271,272,273,274,275,276,277,278,279,280,281,282,283,284,285,286,
  287,288,289,290,291,292,293,294,295,296,297,298,299,300,301,302};
constexpr uint32_t kOffset(hp_lsfg::Cache c) { return c == hp_lsfg::Cache::Fp16 ? 49u : 98u; }
const char *kSubdir(hp_lsfg::Cache c) { return c == hp_lsfg::Cache::Fp16 ? "fp16" : "fp32"; }

// The DLL's SPIR-V uses HLSL register slots as Binding decorations.
// Framegen expects dense bindings grouped by descriptor kind:
// uniform buffer, sampler, sampled image, storage image.
bool renumber_bindings(std::vector<uint8_t> &blob) {
  if (blob.size() < 20 || blob.size() % 4) return false;
  auto *w = reinterpret_cast<uint32_t *>(blob.data());
  size_t n = blob.size() / 4;
  if (w[0] != 0x07230203u) return false;
  if (w[1] > 0x00010300u) w[1] = 0x00010300u; // cap SPIR-V version at 1.3
  std::unordered_map<uint32_t,int> type_kind;      // 0 ubo 1 sampler 2 sampled 3 storage
  std::unordered_map<uint32_t,uint32_t> ptr_to;    // pointer type -> pointee
  std::unordered_map<uint32_t,uint32_t> var_ptr;   // variable -> pointer type
  struct Site { size_t word; uint32_t var; uint32_t orig; int kind; };
  std::vector<Site> sites;
  for (size_t i = 5; i < n; ) {
    uint32_t wc = w[i] >> 16, op = w[i] & 0xFFFF;
    if (!wc || i + wc > n) return false;
    if (op == 54) break;                            // OpFunction: declarations done
    if (op == 26 && wc >= 2) type_kind[w[i+1]] = 1; // OpTypeSampler
    else if (op == 27 && wc >= 2) type_kind[w[i+1]] = 2; // OpTypeSampledImage
    else if (op == 25 && wc >= 8) type_kind[w[i+1]] = (w[i+7] == 2) ? 3 : 2; // OpTypeImage
    else if (op == 30 && wc >= 2) type_kind[w[i+1]] = 0; // OpTypeStruct -> uniform buffer
    else if (op == 32 && wc == 4) ptr_to[w[i+1]] = w[i+3]; // OpTypePointer
    else if (op == 59 && wc >= 4) var_ptr[w[i+2]] = w[i+1]; // OpVariable
    else if (op == 71 && wc == 4 && w[i+2] == 33)   // OpDecorate Binding
      sites.push_back({i + 3, w[i+1], w[i+3], -1});
    i += wc;
  }
  for (auto &s : sites) {
    auto v = var_ptr.find(s.var); if (v == var_ptr.end()) return false;
    auto p = ptr_to.find(v->second); if (p == ptr_to.end()) return false;
    auto t = type_kind.find(p->second); if (t == type_kind.end()) return false;
    s.kind = t->second;
  }
  std::stable_sort(sites.begin(), sites.end(), [](const Site &a, const Site &b){
    return a.kind != b.kind ? a.kind < b.kind : a.orig < b.orig; });
  for (size_t k = 0; k < sites.size(); ++k) w[sites[k].word] = static_cast<uint32_t>(k);
  return true;
}

using Blobs = std::unordered_map<uint32_t, std::vector<uint8_t>>;
int on_resource(void *user, const peparse::resource &res) {
  if (res.type == peparse::RT_RCDATA && res.buf && res.buf->bufLen > 0)
    (*static_cast<Blobs *>(user))[res.name].assign(res.buf->buf, res.buf->buf + res.buf->bufLen);
  return 0;
}
bool write_file(const std::string &path, const std::vector<uint8_t> &data) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(reinterpret_cast<const char *>(data.data()), data.size());
  return f.good();
}
// Translate one DXBC compute shader to SPIR-V (DXVK's translator,
// third_party/dxbc). Bindings come out in DXVK slot ranges (UBO, sampler,
// SRV, UAV), which renumber_bindings then densifies in that order.
bool translate_dxbc(const std::vector<uint8_t> &dxbc, std::vector<uint8_t> *spirv) {
  if (dxbc.size() < 32 || std::memcmp(dxbc.data(), "DXBC", 4) != 0) return false;
  try {
    dxvk::DxbcReader reader(reinterpret_cast<const char *>(dxbc.data()), dxbc.size());
    dxvk::DxbcModule module(reader);
    const dxvk::DxbcModuleInfo info{}; // compute: no tessellation / xfb
    dxvk::SpirvCodeBuffer code = module.compile(info, "lsfg");
    if (code.size() < 20 || code.size() % 4) return false;
    spirv->assign(code.data(), code.data() + code.size());
    return true;
  } catch (const std::exception &e) {
    LOGE("dxbc translate failed: %s", e.what());
  } catch (...) {
    LOGE("dxbc translate failed");
  }
  return false;
}

// The regular Lossless.dll has no precompiled SPIR-V, only DXBC at the base
// ids. Translate those into the FP32 set. Returns count written, -1 on
// write failure.
int write_translated_set(const Blobs &blobs, const std::string &dir) {
  std::string sub = dir + "/" + kSubdir(hp_lsfg::Cache::Fp32);
  if (mkdir(sub.c_str(), 0700) != 0 && errno != EEXIST) return -1;
  int done = 0;
  for (uint32_t base : kBaseIds) {
    auto it = blobs.find(base);
    if (it == blobs.end()) continue;
    std::vector<uint8_t> blob;
    if (!translate_dxbc(it->second, &blob) || !renumber_bindings(blob)) {
      LOGE("cannot translate DXBC resource %u", base);
      continue;
    }
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%u.spv", sub.c_str(), base + kOffset(hp_lsfg::Cache::Fp32));
    if (!write_file(path, blob)) return -1;
    ++done;
  }
  return done;
}

// Returns count written, or -1 on write failure.
int write_set(const Blobs &blobs, const std::string &dir, hp_lsfg::Cache c) {
  std::string sub = dir + "/" + kSubdir(c);
  if (mkdir(sub.c_str(), 0700) != 0 && errno != EEXIST) return -1;
  int done = 0;
  for (uint32_t base : kBaseIds) {
    uint32_t id = base + kOffset(c);
    auto it = blobs.find(id);
    if (it == blobs.end()) continue;
    std::vector<uint8_t> blob = it->second;
    if (!renumber_bindings(blob)) { LOGE("bad SPIR-V resource %u", id); continue; }
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%u.spv", sub.c_str(), id);
    if (!write_file(path, blob)) return -1;
    ++done;
  }
  return done;
}
} // namespace

namespace hp_lsfg {
int extract(const std::string &dll_path, const std::string &cache_dir) {
  peparse::parsed_pe *pe = peparse::ParsePEFromFile(dll_path.c_str());
  if (!pe) { LOGE("cannot parse %s", dll_path.c_str()); return -1; }
  Blobs blobs;
  peparse::IterRsrc(pe, on_resource, &blobs);
  peparse::DestructParsedPE(pe);
  int fp32 = write_set(blobs, cache_dir, Cache::Fp32);
  if (fp32 < 0) return -4;
  if (fp32 != static_cast<int>(sizeof(kBaseIds) / sizeof(kBaseIds[0]))) {
    // No (complete) precompiled SPIR-V: the regular DLL. Translate its DXBC.
    LOGI("FP32 SPIR-V set incomplete (%d), translating DXBC", fp32);
    fp32 = write_translated_set(blobs, cache_dir);
    if (fp32 < 0) return -4;
    if (fp32 != static_cast<int>(sizeof(kBaseIds) / sizeof(kBaseIds[0]))) {
      LOGE("DXBC set incomplete (%d), DLL too old?", fp32);
      return -2;
    }
    LOGI("translated fp32=%d", fp32);
    return 0;
  }
  int fp16 = write_set(blobs, cache_dir, Cache::Fp16);
  LOGI("extracted fp32=%d fp16=%d", fp32, fp16);
  return 0;
}
std::vector<uint8_t> load(const std::string &cache_dir, uint32_t id, Cache c) {
  char path[512];
  std::snprintf(path, sizeof(path), "%s/%s/%u.spv", cache_dir.c_str(), kSubdir(c), id);
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f) return {};
  std::vector<uint8_t> out(static_cast<size_t>(f.tellg()));
  f.seekg(0);
  f.read(reinterpret_cast<char *>(out.data()), out.size());
  return out;
}
bool available(const std::string &cache_dir, Cache c) {
  for (uint32_t base : kBaseIds) {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%s/%u.spv", cache_dir.c_str(), kSubdir(c), base + kOffset(c));
    struct stat st{};
    if (stat(path, &st) != 0 || st.st_size < 20) return false;
  }
  return true;
}
uint32_t name_to_id(const std::string &name) {
  static const std::unordered_map<std::string,uint32_t> kTable = {
    {"mipmaps",255},{"generate",256},{"gamma[0]",257},{"delta[0]",257},{"delta[5]",258},
    {"gamma[1]",259},{"gamma[2]",260},{"gamma[3]",261},{"gamma[4]",262},
    {"delta[1]",263},{"delta[2]",264},{"delta[3]",265},{"delta[4]",266},
    {"alpha[0]",267},{"alpha[1]",268},{"alpha[2]",269},{"alpha[3]",270},
    {"delta[6]",271},{"delta[7]",272},{"delta[8]",273},{"delta[9]",274},
    {"beta[0]",275},{"beta[1]",276},{"beta[2]",277},{"beta[3]",278},{"beta[4]",279},
    {"p_mipmaps",255},{"p_generate",256},{"p_gamma[0]",280},{"p_delta[0]",280},{"p_delta[5]",281},
    {"p_gamma[1]",282},{"p_gamma[2]",283},{"p_gamma[3]",284},{"p_gamma[4]",285},
    {"p_delta[1]",286},{"p_delta[2]",287},{"p_delta[3]",288},{"p_delta[4]",289},
    {"p_alpha[0]",290},{"p_alpha[1]",291},{"p_alpha[2]",292},{"p_alpha[3]",293},
    {"p_delta[6]",294},{"p_delta[7]",295},{"p_delta[8]",296},{"p_delta[9]",297},
    {"p_beta[0]",298},{"p_beta[1]",299},{"p_beta[2]",300},{"p_beta[3]",301},{"p_beta[4]",302}};
  auto it = kTable.find(name);
  return it == kTable.end() ? 0u : it->second;
}
uint32_t name_to_id(const std::string &name, Cache c) {
  uint32_t base = name_to_id(name);
  return base ? base + kOffset(c) : 0u;
}
} // namespace hp_lsfg
