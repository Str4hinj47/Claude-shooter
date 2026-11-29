#include "westgate/CharacterTailor.hpp"

#include <stb_image.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace westgate {

namespace {

std::string toLowerCopy(const std::string& s) {
  std::string out = s;
  for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return out;
}

bool containsAny(const std::string& hayLower, std::initializer_list<const char*> needles) {
  for (const char* n : needles) {
    if (hayLower.find(n) != std::string::npos) return true;
  }
  return false;
}

struct RgbByte {
  int r = 24;
  int g = 24;
  int b = 28;
};

RgbByte parseHexRgb(const char* hex) {
  if (!hex) return {};
  std::string s = hex;
  if (!s.empty() && s[0] == '#') s.erase(0, 1);
  if (s.size() != 6) return {};
  char* endPtr = nullptr;
  const long v = std::strtol(s.c_str(), &endPtr, 16);
  if (!endPtr || *endPtr != '\0') return {};
  return {
    static_cast<int>((v >> 16) & 0xFF),
    static_cast<int>((v >> 8) & 0xFF),
    static_cast<int>(v & 0xFF)
  };
}

int clampByte(float v) {
  return std::clamp(static_cast<int>(std::lround(v)), 0, 255);
}

void resizeRgbaBilinear(
  const uint8_t* src,
  uint32_t sw,
  uint32_t sh,
  uint32_t dw,
  uint32_t dh,
  std::vector<uint8_t>& dst
) {
  dst.resize(static_cast<size_t>(dw) * dh * 4u, 255u);
  if (!src || sw == 0 || sh == 0 || dw == 0 || dh == 0) return;
  for (uint32_t y = 0; y < dh; ++y) {
    const float fy = ((static_cast<float>(y) + 0.5f) * static_cast<float>(sh) / static_cast<float>(dh)) - 0.5f;
    const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, static_cast<int>(sh) - 1);
    const int y1 = std::min(y0 + 1, static_cast<int>(sh) - 1);
    const float ty = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
    for (uint32_t x = 0; x < dw; ++x) {
      const float fx = ((static_cast<float>(x) + 0.5f) * static_cast<float>(sw) / static_cast<float>(dw)) - 0.5f;
      const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, static_cast<int>(sw) - 1);
      const int x1 = std::min(x0 + 1, static_cast<int>(sw) - 1);
      const float tx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

      const uint8_t* p00 = src + (static_cast<size_t>(y0) * sw + x0) * 4u;
      const uint8_t* p10 = src + (static_cast<size_t>(y0) * sw + x1) * 4u;
      const uint8_t* p01 = src + (static_cast<size_t>(y1) * sw + x0) * 4u;
      const uint8_t* p11 = src + (static_cast<size_t>(y1) * sw + x1) * 4u;
      uint8_t* out = dst.data() + (static_cast<size_t>(y) * dw + x) * 4u;
      for (int c = 0; c < 4; ++c) {
        const float top = p00[c] * (1.0f - tx) + p10[c] * tx;
        const float bot = p01[c] * (1.0f - tx) + p11[c] * tx;
        out[c] = static_cast<uint8_t>(clampByte(top * (1.0f - ty) + bot * ty));
      }
    }
  }
}

struct ClothPack {
  static constexpr uint32_t kSize = 512;
  bool valid = false;
  float meanLuma = 0.5f;
  std::vector<uint8_t> color;
  std::vector<uint8_t> rough;
  std::vector<uint8_t> normal;
  std::vector<uint8_t> ao;
};

bool loadResizedImage(const std::filesystem::path& p, uint32_t targetSz, std::vector<uint8_t>& outRgba) {
  int w = 0, h = 0, comp = 0;
  uint8_t* raw = stbi_load(p.string().c_str(), &w, &h, &comp, 4);
  if (!raw || w <= 0 || h <= 0) {
    if (raw) stbi_image_free(raw);
    return false;
  }
  resizeRgbaBilinear(raw, static_cast<uint32_t>(w), static_cast<uint32_t>(h), targetSz, targetSz, outRgba);
  stbi_image_free(raw);
  return true;
}

const ClothPack& getCachedClothPack(const std::filesystem::path& publicDir, const std::string& packId) {
  static std::mutex sMutex;
  static std::unordered_map<std::string, ClothPack> sCache;
  std::lock_guard<std::mutex> lock(sMutex);
  auto it = sCache.find(packId);
  if (it != sCache.end()) return it->second;

  ClothPack pack;
  const std::filesystem::path folder = publicDir / "textures" / "clothes" / packId;
  if (loadResizedImage(folder / "color.jpg", ClothPack::kSize, pack.color) &&
      loadResizedImage(folder / "rough.jpg", ClothPack::kSize, pack.rough) &&
      loadResizedImage(folder / "normal.jpg", ClothPack::kSize, pack.normal)) {
    loadResizedImage(folder / "ao.jpg", ClothPack::kSize, pack.ao);
    double sumL = 0.0;
    const size_t pxCount = static_cast<size_t>(ClothPack::kSize) * ClothPack::kSize;
    for (size_t pi = 0; pi < pxCount; ++pi) {
      sumL += (pack.color[pi * 4u] + pack.color[pi * 4u + 1] + pack.color[pi * 4u + 2]) / (3.0 * 255.0);
    }
    pack.meanLuma = static_cast<float>(sumL / std::max<size_t>(1, pxCount));
    pack.valid = true;
  }
  return sCache.emplace(packId, std::move(pack)).first->second;
}

} // namespace

const std::vector<VossSuitPresetDef>& CharacterTailor::suitPresets() {
  static const std::vector<VossSuitPresetDef> kPresets = {
    {"noir",          "Signature Noir",       "Jet Black Suit · White Shirt · Crimson Tie",     "#1e212a", "#f0f2f5", "#a41a24", "#1b1d24", "Black Calfskin Gloves",    "#14161b"},
    {"charcoal",      "Continental Charcoal", "Charcoal Wool · Crisp White · Onyx Silk Tie",    "#363c48", "#edf1f5", "#1f232c", "#1b1d24", "Obsidian Leather Gloves",  "#15171d"},
    {"midnight_navy", "Savile Midnight",      "Midnight Navy · White Shirt · Silver Silk Tie",  "#1f3152", "#f3f5f8", "#8f99aa", "#2c1e17", "Espresso Leather Gloves",  "#1e1510"},
    {"all_black",     "Shadow Tuxedo",        "Triple-Black Wool · Onyx Shirt · Satin Tie",     "#181a22", "#232630", "#13151b", "#181a20", "Matte Black Gloves",       "#121318"},
    {"burgundy",      "Imperial Burgundy",    "Oxblood Suit · Warm Ivory Shirt · Black Tie",    "#521924", "#f2ede3", "#15161b", "#2c1117", "Oxblood Calfskin Gloves",  "#181214"},
    {"ivory",         "Riviera Ivory",        "Cream Linen Suit · White Shirt · Espresso Tie",  "#dcd4c4", "#f7f6f2", "#3c261b", "#4a2c19", "Cognac Leather Gloves",    "#2b1b12"},
    {"slate",         "Steel Graphite",       "Steel Grey Suit · Ice Blue Shirt · Navy Tie",    "#5b6472", "#dce8f4", "#18243a", "#17181c", "Black Calfskin Gloves",    "#141518"},
    {"emerald",       "Forest Syndicate",     "Deep Emerald Suit · Cream Shirt · Gold Tie",     "#1c382c", "#f0ece1", "#9a7a3e", "#261a14", "Dark Walnut Gloves",       "#1b130f"},
    {"espresso",      "Espresso Tailored",    "Dark Chocolate Suit · Ivory Shirt · Rust Tie",   "#38271f", "#f2ece0", "#8a3c20", "#362014", "Saddle Brown Gloves",      "#241610"},
    {"cobalt",        "Cobalt Executive",     "Royal Slate-Blue · White Shirt · Crimson Tie",   "#243f66", "#f3f5fa", "#941c24", "#17181c", "Obsidian Leather Gloves",  "#141519"},
  };
  return kPresets;
}

const VossSuitPresetDef& CharacterTailor::findSuitPreset(const std::string& id) {
  const auto& list = suitPresets();
  for (const auto& p : list) {
    if (id == p.id) return p;
  }
  return list[0];
}

void CharacterTailor::upgradeCharacterNormals(GltfModel& model, float creaseDeg) {
  const float cosThresh = std::cos(creaseDeg * 3.14159265f / 180.0f);
  for (auto& prim : model.primitives) {
    const size_t vCount = prim.vertices.size();
    const size_t triCount = prim.indices.size() / 3u;
    if (vCount == 0 || triCount == 0) continue;

    glm::vec3 minP(1e30f), maxP(-1e30f);
    for (const auto& v : prim.vertices) {
      minP = glm::min(minP, v.position);
      maxP = glm::max(maxP, v.position);
    }
    const float diag = std::max(1e-3f, glm::length(maxP - minP));
    const float weldScale = 12000.0f / diag;

    std::vector<glm::vec3> vertFaceN(vCount, glm::vec3(0.0f));
    for (size_t t = 0; t < triCount; ++t) {
      const uint32_t i0 = prim.indices[t * 3u + 0u];
      const uint32_t i1 = prim.indices[t * 3u + 1u];
      const uint32_t i2 = prim.indices[t * 3u + 2u];
      if (i0 >= vCount || i1 >= vCount || i2 >= vCount) continue;
      const glm::vec3& pA = prim.vertices[i0].position;
      const glm::vec3& pB = prim.vertices[i1].position;
      const glm::vec3& pC = prim.vertices[i2].position;
      const glm::vec3 fn = glm::cross(pB - pA, pC - pA);
      vertFaceN[i0] += fn;
      vertFaceN[i1] += fn;
      vertFaceN[i2] += fn;
    }

    struct GridKey {
      int32_t x, y, z;
      bool operator==(const GridKey& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct GridHash {
      size_t operator()(const GridKey& k) const {
        size_t h = static_cast<size_t>(k.x) * 73856093u;
        h ^= static_cast<size_t>(k.y) * 19349663u;
        h ^= static_cast<size_t>(k.z) * 83492791u;
        return h;
      }
    };

    std::unordered_map<GridKey, std::vector<size_t>, GridHash> posGroups;
    posGroups.reserve(vCount);
    for (size_t i = 0; i < vCount; ++i) {
      const glm::vec3& p = prim.vertices[i].position;
      GridKey k{
        static_cast<int32_t>(std::lround((p.x - minP.x) * weldScale)),
        static_cast<int32_t>(std::lround((p.y - minP.y) * weldScale)),
        static_cast<int32_t>(std::lround((p.z - minP.z) * weldScale))
      };
      posGroups[k].push_back(i);
    }

    for (const auto& kv : posGroups) {
      const auto& group = kv.second;
      for (size_t vi : group) {
        const glm::vec3 base = vertFaceN[vi];
        const float bLen = glm::length(base);
        if (bLen <= 1e-12f) continue;
        const glm::vec3 nBase = base / bLen;

        glm::vec3 sum(0.0f);
        for (size_t vj : group) {
          const glm::vec3 cand = vertFaceN[vj];
          const float jLen = glm::length(cand);
          if (jLen <= 1e-12f) continue;
          if (glm::dot(cand / jLen, nBase) >= cosThresh) {
            sum += cand;
          }
        }
        const float sLen = glm::length(sum);
        prim.vertices[vi].normal = (sLen > 1e-12f) ? (sum / sLen) : nBase;
      }
    }
  }
}

void CharacterTailor::smoothSuitShoulderWeights(GltfModel& model) {
  if (!model.skin.valid || model.skin.jointNodeIndices.empty()) return;
  const uint32_t boneCount = static_cast<uint32_t>(model.skin.jointNodeIndices.size());

  std::unordered_set<uint32_t> targetBones;
  for (uint32_t ji = 0; ji < boneCount; ++ji) {
    const int32_t ni = model.skin.jointNodeIndices[ji];
    if (ni < 0 || static_cast<size_t>(ni) >= model.nodes.size()) continue;
    std::string nm = model.nodes[ni].name;
    if (nm.rfind("mixamorig:", 0) == 0) nm = nm.substr(10);
    else if (nm.rfind("mixamorig", 0) == 0) nm = nm.substr(9);
    if (nm == "Spine1" || nm == "Spine2" ||
        nm == "LeftShoulder" || nm == "RightShoulder" ||
        nm == "LeftArm" || nm == "RightArm") {
      targetBones.insert(ji);
    }
  }
  if (targetBones.size() < 3) return;

  for (auto& prim : model.primitives) {
    if (!prim.hasSkin || prim.vertices.empty()) continue;
    if (prim.materialIndex >= 0 && static_cast<size_t>(prim.materialIndex) < model.materials.size()) {
      const std::string mLow = toLowerCopy(model.materials[prim.materialIndex].name);
      if (containsAny(mLow, {"head", "face", "skin", "opacity", "hair", "visor"})) continue;
    }

    const size_t vCount = prim.vertices.size();
    glm::vec3 minP(1e30f), maxP(-1e30f);
    for (const auto& v : prim.vertices) {
      minP = glm::min(minP, v.position);
      maxP = glm::max(maxP, v.position);
    }
    const float diag = std::max(1e-3f, glm::length(maxP - minP));
    const float weldScale = 3600.0f / diag;

    struct GridKey {
      int32_t x, y, z;
      bool operator==(const GridKey& o) const { return x == o.x && y == o.y && z == o.z; }
    };
    struct GridHash {
      size_t operator()(const GridKey& k) const {
        return (static_cast<size_t>(k.x) * 73856093u) ^
               (static_cast<size_t>(k.y) * 19349663u) ^
               (static_cast<size_t>(k.z) * 83492791u);
      }
    };

    std::unordered_map<GridKey, uint32_t, GridHash> weldMap;
    std::vector<uint32_t> vertGroup(vCount, 0u);
    uint32_t groupCount = 0;
    for (size_t i = 0; i < vCount; ++i) {
      const glm::vec3& p = prim.vertices[i].position;
      GridKey k{
        static_cast<int32_t>(std::lround((p.x - minP.x) * weldScale)),
        static_cast<int32_t>(std::lround((p.y - minP.y) * weldScale)),
        static_cast<int32_t>(std::lround((p.z - minP.z) * weldScale))
      };
      auto [it, inserted] = weldMap.emplace(k, groupCount);
      if (inserted) ++groupCount;
      vertGroup[i] = it->second;
    }

    std::vector<std::vector<uint32_t>> neighbors(groupCount);
    auto addEdge = [&](uint32_t a, uint32_t b) {
      if (a == b) return;
      auto& na = neighbors[a];
      if (std::find(na.begin(), na.end(), b) == na.end()) na.push_back(b);
      auto& nb = neighbors[b];
      if (std::find(nb.begin(), nb.end(), a) == nb.end()) nb.push_back(a);
    };
    const size_t triCount = prim.indices.size() / 3u;
    for (size_t t = 0; t < triCount; ++t) {
      const uint32_t ia = prim.indices[t * 3u + 0u];
      const uint32_t ib = prim.indices[t * 3u + 1u];
      const uint32_t ic = prim.indices[t * 3u + 2u];
      if (ia >= vCount || ib >= vCount || ic >= vCount) continue;
      addEdge(vertGroup[ia], vertGroup[ib]);
      addEdge(vertGroup[ib], vertGroup[ic]);
      addEdge(vertGroup[ic], vertGroup[ia]);
    }

    std::vector<uint8_t> activeGroup(groupCount, 0u);
    std::vector<float> weights(static_cast<size_t>(groupCount) * boneCount, 0.0f);
    std::vector<float> counts(groupCount, 0.0f);
    for (size_t i = 0; i < vCount; ++i) {
      const uint32_t g = vertGroup[i];
      counts[g] += 1.0f;
      float targetSum = 0.0f;
      for (int c = 0; c < 4; ++c) {
        const uint32_t bi = prim.vertices[i].joints[c];
        const float w = prim.vertices[i].weights[c];
        if (bi < boneCount && w > 0.0f) {
          weights[static_cast<size_t>(g) * boneCount + bi] += w;
          if (targetBones.count(bi)) targetSum += w;
        }
      }
      if (targetSum > 0.72f) activeGroup[g] = 1u;
    }
    for (uint32_t g = 0; g < groupCount; ++g) {
      const float c = std::max(1.0f, counts[g]);
      for (uint32_t b = 0; b < boneCount; ++b) {
        weights[static_cast<size_t>(g) * boneCount + b] /= c;
      }
    }

    constexpr float kAlpha = 0.34f;
    std::vector<float> nextWeights(weights.size(), 0.0f);
    std::vector<float> avg(boneCount, 0.0f);
    for (int pass = 0; pass < 3; ++pass) {
      nextWeights = weights;
      for (uint32_t g = 0; g < groupCount; ++g) {
        if (!activeGroup[g] || neighbors[g].empty()) continue;
        const size_t base = static_cast<size_t>(g) * boneCount;
        float nonTarget = 0.0f;
        for (uint32_t b = 0; b < boneCount; ++b) {
          if (!targetBones.count(b)) nonTarget += weights[base + b];
        }
        if (nonTarget > 0.25f) continue;

        std::fill(avg.begin(), avg.end(), 0.0f);
        int nbValid = 0;
        for (uint32_t ng : neighbors[g]) {
          if (!activeGroup[ng]) continue;
          ++nbValid;
          const size_t nBase = static_cast<size_t>(ng) * boneCount;
          for (uint32_t b = 0; b < boneCount; ++b) avg[b] += weights[nBase + b];
        }
        if (nbValid == 0) continue;

        float sum = 0.0f;
        const float invNb = 1.0f / static_cast<float>(nbValid);
        for (uint32_t b = 0; b < boneCount; ++b) {
          const float blended = weights[base + b] * (1.0f - kAlpha) + (avg[b] * invNb) * kAlpha;
          nextWeights[base + b] = blended;
          sum += blended;
        }
        if (sum > 1e-5f) {
          for (uint32_t b = 0; b < boneCount; ++b) nextWeights[base + b] /= sum;
        }
      }
      weights.swap(nextWeights);
    }

    std::vector<std::pair<uint32_t, float>> top;
    top.reserve(16);
    for (size_t i = 0; i < vCount; ++i) {
      const uint32_t g = vertGroup[i];
      if (!activeGroup[g]) continue;
      const size_t base = static_cast<size_t>(g) * boneCount;
      top.clear();
      for (uint32_t b = 0; b < boneCount; ++b) {
        const float w = weights[base + b];
        if (w > 0.005f) top.emplace_back(b, w);
      }
      std::sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
      float s = 0.0f;
      const size_t k = std::min<size_t>(4, top.size());
      for (size_t c = 0; c < k; ++c) s += top[c].second;
      if (s <= 1e-5f) continue;
      for (size_t c = 0; c < 4; ++c) {
        prim.vertices[i].joints[static_cast<int>(c)] = (c < k) ? top[c].first : 0u;
        prim.vertices[i].weights[static_cast<int>(c)] = (c < k) ? (top[c].second / s) : 0.0f;
      }
    }
  }
}

void CharacterTailor::polishCharacterModel(GltfModel& bizModel) {
  // Cap oversized 2048x2048 character textures at 1024x1024 (4x lower CPU & GPU mipmap memory, crisp close-up detail)
  for (auto& td : bizModel.textures) {
    while ((td.width > 1024u || td.height > 1024u) && td.width >= 2u && td.height >= 2u &&
           td.rgba8.size() >= static_cast<size_t>(td.width) * td.height * 4u) {
      const uint32_t nw = std::max(1u, td.width / 2u);
      const uint32_t nh = std::max(1u, td.height / 2u);
      std::vector<uint8_t> dst(static_cast<size_t>(nw) * nh * 4u);
      for (uint32_t y = 0; y < nh; ++y) {
        const uint32_t sy0 = std::min(td.height - 1u, y * 2u);
        const uint32_t sy1 = std::min(td.height - 1u, y * 2u + 1u);
        for (uint32_t x = 0; x < nw; ++x) {
          const uint32_t sx0 = std::min(td.width - 1u, x * 2u);
          const uint32_t sx1 = std::min(td.width - 1u, x * 2u + 1u);
          const uint8_t* p00 = &td.rgba8[(static_cast<size_t>(sy0) * td.width + sx0) * 4u];
          const uint8_t* p10 = &td.rgba8[(static_cast<size_t>(sy0) * td.width + sx1) * 4u];
          const uint8_t* p01 = &td.rgba8[(static_cast<size_t>(sy1) * td.width + sx0) * 4u];
          const uint8_t* p11 = &td.rgba8[(static_cast<size_t>(sy1) * td.width + sx1) * 4u];
          uint8_t* o = &dst[(static_cast<size_t>(y) * nw + x) * 4u];
          for (int c = 0; c < 4; ++c) {
            o[c] = static_cast<uint8_t>((uint32_t(p00[c]) + p10[c] + p01[c] + p11[c] + 2u) >> 2u);
          }
        }
      }
      td.width = nw;
      td.height = nh;
      td.rgba8 = std::move(dst);
    }
  }
  upgradeCharacterNormals(bizModel, 56.0f);
  smoothSuitShoulderWeights(bizModel);
  auto addSolidOrm = [&](uint8_t roughByte) -> int32_t {
    GltfTextureData orm;
    orm.width = 1;
    orm.height = 1;
    orm.rgba8 = {255u, roughByte, 0u, 255u};
    const int32_t idx = static_cast<int32_t>(bizModel.textures.size());
    bizModel.textures.push_back(std::move(orm));
    return idx;
  };
  for (auto& m : bizModel.materials) {
    const std::string low = toLowerCopy(m.name);
    if (containsAny(low, {"opacity", "hair", "eyebrow", "eyelash"})) {
      m.metallic = 0.0f;
      m.roughness = 1.0f;
      m.alphaCutoff = std::max(m.alphaCutoff, 0.36f);
      m.doubleSided = true;
      m.transparent = false;
      if (m.metallicRoughnessTexIndex < 0) m.metallicRoughnessTexIndex = addSolidOrm(242u);
    } else if (containsAny(low, {"head", "skin", "face"})) {
      m.metallic = 0.0f;
      m.roughness = 1.0f;
      if (m.metallicRoughnessTexIndex < 0) {
        if (m.baseColorTexIndex >= 0 && static_cast<size_t>(m.baseColorTexIndex) < bizModel.textures.size() &&
            !bizModel.textures[m.baseColorTexIndex].rgba8.empty()) {
          const auto& srcAlb = bizModel.textures[m.baseColorTexIndex];
          constexpr uint32_t kSz = 256u;
          std::vector<uint8_t> smallAlb;
          resizeRgbaBilinear(srcAlb.rgba8.data(), srcAlb.width, srcAlb.height, kSz, kSz, smallAlb);
          GltfTextureData headOrm;
          headOrm.width = kSz;
          headOrm.height = kSz;
          headOrm.rgba8.resize(static_cast<size_t>(kSz) * kSz * 4u, 255u);
          for (size_t pi = 0; pi < static_cast<size_t>(kSz) * kSz; ++pi) {
            const float r = smallAlb[pi * 4u + 0];
            const float g = smallAlb[pi * 4u + 1];
            const float b = smallAlb[pi * 4u + 2];
            const float luma = (0.299f * r + 0.587f * g + 0.114f * b) / 255.0f;
            // Matte 0.95 on painted scalp hair/eyebrows so skull never glints through hair cards;
            // natural 0.76 skin roughness on face/neck/ears.
            const float tSkin = std::clamp((luma - 0.20f) / 0.16f, 0.0f, 1.0f);
            const uint8_t rb = static_cast<uint8_t>(clampByte(244.0f * (1.0f - tSkin) + 194.0f * tSkin));
            headOrm.rgba8[pi * 4u + 0] = 255u;
            headOrm.rgba8[pi * 4u + 1] = rb;
            headOrm.rgba8[pi * 4u + 2] = 0u;
            headOrm.rgba8[pi * 4u + 3] = 255u;
          }
          m.metallicRoughnessTexIndex = static_cast<int32_t>(bizModel.textures.size());
          bizModel.textures.push_back(std::move(headOrm));
        } else {
          m.metallicRoughnessTexIndex = addSolidOrm(194u);
        }
      }
    } else {
      m.metallic = 0.0f;
      m.roughness = 1.0f;
      if (m.metallicRoughnessTexIndex < 0) m.metallicRoughnessTexIndex = addSolidOrm(242u);
    }
  }

  // Seam-locked Skinned Phong Tessellation on low-poly humanoid characters (< 10k tris)
  if (bizModel.skin.valid && (bizModel.totalIndices() / 3u) < 10000u) {
    subdivideSkinnedCharacterMesh(bizModel, 0.38f);
  }
}

void CharacterTailor::subdivideSkinnedCharacterMesh(GltfModel& model, float phongAlpha) {
  struct QPos {
    int32_t x, y, z;
    bool operator==(const QPos& o) const { return x == o.x && y == o.y && z == o.z; }
  };
  struct QPosHash {
    size_t operator()(const QPos& p) const noexcept {
      uint64_t h = static_cast<uint64_t>(static_cast<uint32_t>(p.x)) * 73856093ull;
      h ^= static_cast<uint64_t>(static_cast<uint32_t>(p.y)) * 19349663ull;
      h ^= static_cast<uint64_t>(static_cast<uint32_t>(p.z)) * 83492791ull;
      return static_cast<size_t>(h);
    }
  };

  auto packEdge = [](uint32_t a, uint32_t b) -> uint64_t {
    const uint32_t lo = std::min(a, b);
    const uint32_t hi = std::max(a, b);
    return (static_cast<uint64_t>(lo) << 32u) | static_cast<uint64_t>(hi);
  };

  for (auto& prim : model.primitives) {
    if (!prim.hasSkin || prim.indices.size() < 3u || prim.vertices.empty()) continue;
    if (prim.materialIndex >= 0 && static_cast<size_t>(prim.materialIndex) < model.materials.size()) {
      const std::string mLow = toLowerCopy(model.materials[prim.materialIndex].name);
      if (containsAny(mLow, {"opacity", "hair", "eyebrow", "eyelash"})) continue;
    }
    const size_t origV = prim.vertices.size();
    const size_t triCount = prim.indices.size() / 3u;
    if (triCount < 8u || triCount > 16000u) continue;

    // 1. Group co-located 3D vertices (welds UV seams so both sides deform & displace identically)
    std::unordered_map<QPos, uint32_t, QPosHash> posMap;
    posMap.reserve(origV);
    std::vector<uint32_t> vGroup(origV, 0u);
    std::vector<glm::vec3> gPos;
    std::vector<glm::vec3> gNorm;
    std::vector<uint32_t> gRepVert;
    gPos.reserve(origV);
    gNorm.reserve(origV);
    gRepVert.reserve(origV);

    for (size_t i = 0; i < origV; ++i) {
      const auto& p = prim.vertices[i].position;
      const QPos qp{
        static_cast<int32_t>(std::lround(p.x * 10000.0f)),
        static_cast<int32_t>(std::lround(p.y * 10000.0f)),
        static_cast<int32_t>(std::lround(p.z * 10000.0f)),
      };
      auto [it, inserted] = posMap.emplace(qp, static_cast<uint32_t>(gPos.size()));
      const uint32_t gid = it->second;
      vGroup[i] = gid;
      if (inserted) {
        gPos.push_back(p);
        gNorm.push_back(prim.vertices[i].normal);
        gRepVert.push_back(static_cast<uint32_t>(i));
      } else {
        gNorm[gid] += prim.vertices[i].normal;
      }
    }
    for (auto& n : gNorm) {
      const float len = glm::length(n);
      n = (len > 1e-6f) ? (n / len) : glm::vec3(0.0f, 1.0f, 0.0f);
    }

    // 2. Count triangles per geometric edge so boundary sockets (eyes, mouth, collar) stay locked
    std::unordered_map<uint64_t, uint32_t> geomEdgeTris;
    geomEdgeTris.reserve(triCount * 2u);
    for (size_t t = 0; t < triCount; ++t) {
      const uint32_t i0 = prim.indices[t * 3u + 0u];
      const uint32_t i1 = prim.indices[t * 3u + 1u];
      const uint32_t i2 = prim.indices[t * 3u + 2u];
      if (i0 >= origV || i1 >= origV || i2 >= origV) continue;
      const uint32_t g0 = vGroup[i0], g1 = vGroup[i1], g2 = vGroup[i2];
      if (g0 != g1) geomEdgeTris[packEdge(g0, g1)]++;
      if (g1 != g2) geomEdgeTris[packEdge(g1, g2)]++;
      if (g2 != g0) geomEdgeTris[packEdge(g2, g0)]++;
    }

    // Precompute canonical seam-safe midpoint 3D position + skin weights per geometric edge
    struct GeomMidCache {
      glm::vec3 pos{0.0f};
      glm::vec3 nrm{0.0f, 1.0f, 0.0f};
      glm::uvec4 joints{0u};
      glm::vec4 weights{1.0f, 0.0f, 0.0f, 0.0f};
    };
    std::unordered_map<uint64_t, GeomMidCache> geomMidMap;
    geomMidMap.reserve(geomEdgeTris.size());

    auto getGeomMid = [&](uint32_t ga, uint32_t gb) -> const GeomMidCache& {
      const uint32_t lo = std::min(ga, gb);
      const uint32_t hi = std::max(ga, gb);
      const uint64_t key = packEdge(lo, hi);
      auto it = geomMidMap.find(key);
      if (it != geomMidMap.end()) return it->second;

      GeomMidCache mc{};
      const glm::vec3 p0 = gPos[lo];
      const glm::vec3 p1 = gPos[hi];
      const glm::vec3 n0 = gNorm[lo];
      const glm::vec3 n1 = gNorm[hi];
      const glm::vec3 linearMid = 0.5f * (p0 + p1);
      const float edgeLen = glm::length(p1 - p0);
      const uint32_t sharedTris = (lo == hi) ? 0u : geomEdgeTris[key];

      // Clamped Phong tangent projection only on smooth interior manifold edges
      float effAlpha = (sharedTris >= 2u && glm::dot(n0, n1) > 0.55f) ? phongAlpha : 0.0f;
      glm::vec3 disp(0.0f);
      if (effAlpha > 0.0f && edgeLen > 1e-6f) {
        const glm::vec3 proj0 = linearMid - glm::dot(linearMid - p0, n0) * n0;
        const glm::vec3 proj1 = linearMid - glm::dot(linearMid - p1, n1) * n1;
        disp = 0.5f * effAlpha * ((proj0 + proj1) - 2.0f * linearMid);
        const float maxDisp = 0.055f * edgeLen;
        const float dLen = glm::length(disp);
        if (dLen > maxDisp && dLen > 1e-6f) {
          disp *= (maxDisp / dLen);
        }
      }
      mc.pos = linearMid + disp;
      const glm::vec3 ns = n0 + n1;
      const float nl = glm::length(ns);
      mc.nrm = (nl > 1e-6f) ? (ns / nl) : n0;

      // Blend skeletal skinning weights from canonical group representatives
      const GltfVertex& va = prim.vertices[gRepVert[lo]];
      const GltfVertex& vb = prim.vertices[gRepVert[hi]];
      std::array<std::pair<uint32_t, float>, 8> cand{};
      size_t candCnt = 0;
      auto accumBone = [&](uint32_t j, float w) {
        if (w <= 1e-5f) return;
        for (size_t ci = 0; ci < candCnt; ++ci) {
          if (cand[ci].first == j) {
            cand[ci].second += w;
            return;
          }
        }
        if (candCnt < cand.size()) cand[candCnt++] = {j, w};
      };
      for (int c = 0; c < 4; ++c) accumBone(va.joints[c], va.weights[c] * 0.5f);
      for (int c = 0; c < 4; ++c) accumBone(vb.joints[c], vb.weights[c] * 0.5f);
      for (size_t i = 1; i < candCnt; ++i) {
        const auto cur = cand[i];
        size_t j = i;
        while (j > 0 && cand[j - 1].second < cur.second) {
          cand[j] = cand[j - 1];
          --j;
        }
        cand[j] = cur;
      }
      const size_t k = std::min<size_t>(4u, candCnt);
      float wSum = 0.0f;
      for (size_t ci = 0; ci < k; ++ci) wSum += cand[ci].second;
      if (wSum > 1e-5f) {
        mc.joints = glm::uvec4(0u);
        mc.weights = glm::vec4(0.0f);
        for (size_t ci = 0; ci < k; ++ci) {
          mc.joints[static_cast<int>(ci)] = cand[ci].first;
          mc.weights[static_cast<int>(ci)] = cand[ci].second / wSum;
        }
      }
      return geomMidMap.emplace(key, mc).first->second;
    };

    // 3. Subdivide every triangle 1 -> 4 with exact attribute-edge midpoint caching
    std::unordered_map<uint64_t, uint32_t> vertEdgeMid;
    vertEdgeMid.reserve(triCount * 3u);
    std::vector<uint32_t> newIndices;
    newIndices.reserve(triCount * 12u);
    prim.vertices.reserve(origV + triCount * 2u);

    auto getVertMid = [&](uint32_t i0, uint32_t i1) -> uint32_t {
      const uint64_t vKey = packEdge(i0, i1);
      auto it = vertEdgeMid.find(vKey);
      if (it != vertEdgeMid.end()) return it->second;

      const auto& gm = getGeomMid(vGroup[i0], vGroup[i1]);
      const GltfVertex& v0 = prim.vertices[i0];
      const GltfVertex& v1 = prim.vertices[i1];
      GltfVertex vm{};
      vm.position = gm.pos;
      vm.normal = gm.nrm;
      vm.uv = 0.5f * (v0.uv + v1.uv);
      vm.color = 0.5f * (v0.color + v1.color);
      vm.joints = gm.joints;
      vm.weights = gm.weights;

      const uint32_t newIdx = static_cast<uint32_t>(prim.vertices.size());
      prim.vertices.push_back(vm);
      vertEdgeMid.emplace(vKey, newIdx);
      return newIdx;
    };

    for (size_t t = 0; t < triCount; ++t) {
      const uint32_t i0 = prim.indices[t * 3u + 0u];
      const uint32_t i1 = prim.indices[t * 3u + 1u];
      const uint32_t i2 = prim.indices[t * 3u + 2u];
      if (i0 >= origV || i1 >= origV || i2 >= origV) continue;
      const uint32_t m01 = getVertMid(i0, i1);
      const uint32_t m12 = getVertMid(i1, i2);
      const uint32_t m20 = getVertMid(i2, i0);

      newIndices.insert(newIndices.end(), {
        i0,  m01, m20,
        m01, i1,  m12,
        m20, m12, i2,
        m01, m12, m20,
      });
    }
    prim.indices.swap(newIndices);
  }

  upgradeCharacterNormals(model, 56.0f);
}

void CharacterTailor::appendVolumetricHairCrown(GltfModel& bizModel) {
  // Avoid duplicate hair crown if called more than once
  for (const auto& m : bizModel.materials) {
    if (m.name == "voss_volumetric_hair") return;
  }

  // Locate primary head primitive (m005_head) to sprout 3D ribbons directly from scalp triangles
  int headPrimIdx = -1;
  size_t bestVerts = 0;
  for (size_t pi = 0; pi < bizModel.primitives.size(); ++pi) {
    const auto& p = bizModel.primitives[pi];
    if (!p.hasSkin || p.materialIndex < 0 || static_cast<size_t>(p.materialIndex) >= bizModel.materials.size()) continue;
    const std::string mLow = toLowerCopy(bizModel.materials[p.materialIndex].name);
    if (containsAny(mLow, {"head", "face"}) && p.vertices.size() > bestVerts) {
      bestVerts = p.vertices.size();
      headPrimIdx = static_cast<int>(pi);
    }
  }
  if (headPrimIdx < 0) return;

  const GltfPrimitive& headPrim = bizModel.primitives[static_cast<size_t>(headPrimIdx)];
  const GltfMaterialInfo& headMat = bizModel.materials[static_cast<size_t>(headPrim.materialIndex)];
  const GltfTextureData* headAlb =
    (headMat.baseColorTexIndex >= 0 && static_cast<size_t>(headMat.baseColorTexIndex) < bizModel.textures.size())
      ? &bizModel.textures[static_cast<size_t>(headMat.baseColorTexIndex)]
      : nullptr;

  auto sampleScalpLuma = [&](const glm::vec2& uv) -> float {
    if (!headAlb || headAlb->width == 0 || headAlb->height == 0 || headAlb->rgba8.empty()) return 0.12f;
    const float u = uv.x - std::floor(uv.x);
    const float v = uv.y - std::floor(uv.y);
    const uint32_t px = std::min(headAlb->width - 1u, static_cast<uint32_t>(u * headAlb->width));
    const uint32_t py = std::min(headAlb->height - 1u, static_cast<uint32_t>(v * headAlb->height));
    const size_t idx = (static_cast<size_t>(py) * headAlb->width + px) * 4u;
    return (0.299f * headAlb->rgba8[idx] + 0.587f * headAlb->rgba8[idx + 1u] + 0.114f * headAlb->rgba8[idx + 2u]) / 255.0f;
  };

  // Measure head bounding box in rest-pose space (on business.glb: Z is Up [0.70..1.00], -Y is Face, +Y is Back)
  glm::vec3 hMin(1e9f), hMax(-1e9f);
  for (const auto& v : headPrim.vertices) {
    hMin = glm::min(hMin, v.position);
    hMax = glm::max(hMax, v.position);
  }
  const glm::vec3 hSize = hMax - hMin;
  const bool zIsUp = (hSize.z >= hSize.y && hMax.z > 0.65f);
  const float upMin = zIsUp ? hMin.z : hMin.y;
  const float upMax = zIsUp ? hMax.z : hMax.y;
  const float upSpan = std::max(0.05f, upMax - upMin);
  const float headRadius = 0.5f * std::max(hSize.x, zIsUp ? hSize.y : hSize.z);

  struct ScalpAnchor {
    glm::vec3 pos;
    glm::vec3 nrm;
    glm::uvec4 joints;
    glm::vec4 weights;
  };
  std::vector<ScalpAnchor> candidates;
  const size_t triCnt = headPrim.indices.size() / 3u;
  candidates.reserve(512);

  for (size_t t = 0; t < triCnt; ++t) {
    const uint32_t i0 = headPrim.indices[t * 3u + 0u];
    const uint32_t i1 = headPrim.indices[t * 3u + 1u];
    const uint32_t i2 = headPrim.indices[t * 3u + 2u];
    if (i0 >= headPrim.vertices.size() || i1 >= headPrim.vertices.size() || i2 >= headPrim.vertices.size()) continue;
    const auto& v0 = headPrim.vertices[i0];
    const auto& v1 = headPrim.vertices[i1];
    const auto& v2 = headPrim.vertices[i2];
    const glm::vec3 cPos = (v0.position + v1.position + v2.position) / 3.0f;
    glm::vec3 cNrm = v0.normal + v1.normal + v2.normal;
    const float nl = glm::length(cNrm);
    if (nl <= 1e-5f) continue;
    cNrm /= nl;

    const float upFrac = ((zIsUp ? cPos.z : cPos.y) - upMin) / upSpan;
    const float backCoord = zIsUp ? cPos.y : -cPos.z; // + is back of skull, - is front face
    // Keep upper cranium, side temples, and back nape; exclude forehead/brows/eyes/ears
    const bool onTopCrown = (upFrac > 0.63f && backCoord > -0.088f);
    const bool onBackOrSides = (upFrac > 0.34f && backCoord > -0.005f);
    if (!onTopCrown && !onBackOrSides) continue;
    if ((zIsUp ? cNrm.z : cNrm.y) < -0.35f) continue;

    const glm::vec2 cUv = (v0.uv + v1.uv + v2.uv) / 3.0f;
    if (sampleScalpLuma(cUv) > 0.24f) continue;

    candidates.push_back({cPos, cNrm, v0.joints, v0.weights});
  }
  if (candidates.empty()) return;

  // Synthesize 128x128 anisotropic dark-espresso hair strand RGBA + ORM texture
  constexpr uint32_t kTexSz = 128u;
  GltfTextureData hairAlb;
  hairAlb.width = kTexSz;
  hairAlb.height = kTexSz;
  hairAlb.rgba8.resize(static_cast<size_t>(kTexSz) * kTexSz * 4u, 0u);

  GltfTextureData hairOrm;
  hairOrm.width = 1u;
  hairOrm.height = 1u;
  hairOrm.rgba8 = {245u, 198u, 0u, 255u}; // natural satin keratin sheen (roughness ~0.77, metallic 0)

  for (uint32_t y = 0; y < kTexSz; ++y) {
    const float v = static_cast<float>(y) / static_cast<float>(kTexSz - 1u); // 0 = root, 1 = tip
    for (uint32_t x = 0; x < kTexSz; ++x) {
      const float u = static_cast<float>(x) / static_cast<float>(kTexSz - 1u);
      // Multi-fiber longitudinal strands + feathered edges & tapered tips
      const float edgeFade = std::sin(std::clamp(u, 0.0f, 1.0f) * 3.14159265f);
      const float strandWave = 0.5f + 0.5f * std::sin(u * 62.8318f + std::sin(v * 9.0f) * 0.6f);
      const float fineFiber = 0.5f + 0.5f * std::sin(u * 138.2f);
      const float tipTaper = 1.0f - std::pow(v, 2.2f) * 0.82f;
      const float alpha01 = std::clamp(edgeFade * tipTaper * (0.62f + 0.38f * strandWave), 0.0f, 1.0f);

      // Root-to-crown espresso melanin highlight
      const float sheenBand = std::exp(-std::pow((v - 0.38f) * 3.4f, 2.0f)) * 0.35f;
      const float shade = (0.55f + 0.45f * v) * (0.72f + 0.28f * fineFiber) + sheenBand;
      const uint8_t r = static_cast<uint8_t>(clampByte(28.0f * shade));
      const uint8_t g = static_cast<uint8_t>(clampByte(21.0f * shade));
      const uint8_t b = static_cast<uint8_t>(clampByte(18.0f * shade));
      const uint8_t a = static_cast<uint8_t>(clampByte(alpha01 * 255.0f));

      const size_t pi = (static_cast<size_t>(y) * kTexSz + x) * 4u;
      hairAlb.rgba8[pi + 0u] = r;
      hairAlb.rgba8[pi + 1u] = g;
      hairAlb.rgba8[pi + 2u] = b;
      hairAlb.rgba8[pi + 3u] = a;
    }
  }

  const int32_t albIdx = static_cast<int32_t>(bizModel.textures.size());
  bizModel.textures.push_back(std::move(hairAlb));
  const int32_t ormIdx = static_cast<int32_t>(bizModel.textures.size());
  bizModel.textures.push_back(std::move(hairOrm));

  GltfMaterialInfo hairMat{};
  hairMat.name = "voss_volumetric_hair";
  hairMat.baseColor = glm::vec4(1.0f);
  hairMat.metallic = 0.0f;
  hairMat.roughness = 0.78f;
  hairMat.alphaCutoff = 0.30f;
  hairMat.doubleSided = true;
  hairMat.transparent = false;
  hairMat.baseColorTexIndex = albIdx;
  hairMat.metallicRoughnessTexIndex = ormIdx;
  const int32_t hairMatIdx = static_cast<int32_t>(bizModel.materials.size());
  bizModel.materials.push_back(std::move(hairMat));

  // Build up to 240 curved 3-segment 3D hair ribbons across 2 volumetric loft layers
  GltfPrimitive hairPrim{};
  hairPrim.materialIndex = hairMatIdx;
  hairPrim.nodeIndex = headPrim.nodeIndex;
  hairPrim.hasSkin = true;

  const size_t targetStrands = std::min<size_t>(240u, candidates.size());
  const glm::vec3 worldUp = zIsUp ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
  const glm::vec3 sweepBack = zIsUp ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, -1.0f);

  for (size_t si = 0; si < targetStrands; ++si) {
    const size_t ci = (si * candidates.size()) / targetStrands;
    const ScalpAnchor& sc = candidates[ci];
    const float hash01 = std::fmod(static_cast<float>(si) * 0.6180339f, 1.0f);
    const bool upperLayer = (si % 2u == 1u);

    // Executive side-part flow: swept back (+back) with subtle right-part Comb flow and gravity droop
    const float partPushX = (sc.pos.x > -0.035f) ? 0.28f : -0.32f;
    glm::vec3 flowDir = sweepBack * 0.86f + glm::vec3(partPushX, 0.0f, 0.0f) - worldUp * 0.28f;
    // Project onto tangent of skull + slight loft so strands layer cleanly over the cranium
    flowDir = flowDir - glm::dot(flowDir, sc.nrm) * sc.nrm * 0.65f;
    const float fl = glm::length(flowDir);
    flowDir = (fl > 1e-5f) ? (flowDir / fl) : sweepBack;

    glm::vec3 sideVec = glm::cross(sc.nrm, flowDir);
    const float sl = glm::length(sideVec);
    sideVec = (sl > 1e-5f) ? (sideVec / sl) : glm::vec3(1.0f, 0.0f, 0.0f);

    const float strandLen = headRadius * (upperLayer ? (0.34f + 0.10f * hash01) : (0.25f + 0.08f * hash01));
    const float halfWidth = headRadius * (upperLayer ? 0.088f : 0.098f);
    const float rootLoft = headRadius * (upperLayer ? 0.028f : 0.010f);

    constexpr int kSegs = 3;
    const uint32_t baseV = static_cast<uint32_t>(hairPrim.vertices.size());
    for (int k = 0; k <= kSegs; ++k) {
      const float t = static_cast<float>(k) / static_cast<float>(kSegs);
      const float arch = std::sin(t * 3.14159265f) * headRadius * (upperLayer ? 0.048f : 0.028f);
      const float droop = t * t * headRadius * 0.085f;
      const glm::vec3 center =
        sc.pos +
        sc.nrm * (rootLoft + arch) +
        flowDir * (t * strandLen) -
        worldUp * droop;
      const float wScale = 1.0f - 0.58f * t * t;
      const glm::vec3 ribNrm = glm::normalize(sc.nrm * (1.0f - 0.35f * t) + flowDir * (0.35f * t));

      for (int s = 0; s < 2; ++s) {
        GltfVertex hv{};
        hv.position = center + sideVec * ((s == 0 ? -1.0f : 1.0f) * halfWidth * wScale);
        hv.normal = ribNrm;
        hv.uv = glm::vec2(static_cast<float>(s), t);
        hv.color = glm::vec4(1.0f);
        hv.joints = sc.joints;
        hv.weights = sc.weights;
        hairPrim.vertices.push_back(hv);
      }
    }
    for (int k = 0; k < kSegs; ++k) {
      const uint32_t r0 = baseV + static_cast<uint32_t>(k * 2);
      const uint32_t r1 = r0 + 2u;
      hairPrim.indices.insert(hairPrim.indices.end(), {
        r0, r0 + 1u, r1 + 1u,
        r0, r1 + 1u, r1,
      });
    }
  }

  if (!hairPrim.indices.empty()) {
    bizModel.primitives.push_back(std::move(hairPrim));
  }
}

void CharacterTailor::polishBaseBusinessman(GltfModel& bizModel) {
  polishCharacterModel(bizModel);
  appendVolumetricHairCrown(bizModel);
}

void CharacterTailor::applyBusinessSuitTailoring(
  const GltfModel& polishedBaseModel,
  GltfModel& outModel,
  const std::filesystem::path& publicDir,
  const std::string& presetId
) {
  outModel = polishedBaseModel;
  const VossSuitPresetDef& preset = findSuitPreset(presetId);

  const std::string suitPackId =
    (std::string(preset.id) == "ivory")
      ? "suit_linen"
      : ((std::string(preset.id) == "charcoal" ||
          std::string(preset.id) == "midnight_navy" ||
          std::string(preset.id) == "burgundy" ||
          std::string(preset.id) == "emerald")
           ? "suit_twill"
           : "suit_wool");

  const ClothPack& suitPack  = getCachedClothPack(publicDir, suitPackId);
  const ClothPack& shirtPack = getCachedClothPack(publicDir, "shirt_cotton");

  const RgbByte suitRgb  = parseHexRgb(preset.suitHex);
  const RgbByte shirtRgb = parseHexRgb(preset.shirtHex);
  const RgbByte tieRgb   = parseHexRgb(preset.tieHex);
  const RgbByte gloveRgb = parseHexRgb(preset.gloveHex);
  const RgbByte shoeRgb  = parseHexRgb(preset.shoeHex);

  // Classify skin joints once so shoe & glove UV islands come directly from actual skeletal triangles
  const size_t jointCount = polishedBaseModel.skin.jointNodeIndices.size();
  std::vector<uint8_t> jointIsFoot(jointCount, 0u);
  std::vector<uint8_t> jointIsHand(jointCount, 0u);
  for (size_t ji = 0; ji < jointCount; ++ji) {
    const int32_t ni = polishedBaseModel.skin.jointNodeIndices[ji];
    if (ni < 0 || static_cast<size_t>(ni) >= polishedBaseModel.nodes.size()) continue;
    const std::string nmLow = toLowerCopy(polishedBaseModel.nodes[ni].name);
    if (containsAny(nmLow, {"foot", "toebase"})) {
      jointIsFoot[ji] = 1u;
    } else if (nmLow.find("hand") != std::string::npos) {
      jointIsHand[ji] = 1u;
    }
  }

  for (size_t matIdx = 0; matIdx < outModel.materials.size(); ++matIdx) {
    auto& mat = outModel.materials[matIdx];
    const std::string low = toLowerCopy(mat.name);
    if (containsAny(low, {"head", "skin", "face", "opacity", "hair", "eyebrow", "eyelash", "visor"})) {
      continue;
    }
    if (mat.baseColorTexIndex < 0 || static_cast<size_t>(mat.baseColorTexIndex) >= outModel.textures.size()) {
      continue;
    }

    const GltfTextureData& origAlb = polishedBaseModel.textures[mat.baseColorTexIndex];
    if (origAlb.width == 0 || origAlb.height == 0 || origAlb.rgba8.empty()) continue;

    const uint32_t w = std::min<uint32_t>(1024u, origAlb.width);
    const uint32_t h = std::min<uint32_t>(1024u, origAlb.height);

    // Rasterize exact UV island masks (1 = body/suit, 2 = hand/glove, 3 = foot/shoe) from skinned triangles
    std::vector<uint8_t> uvPartMask(static_cast<size_t>(w) * h, 0u);
    for (const auto& prim : polishedBaseModel.primitives) {
      if (prim.materialIndex != static_cast<int32_t>(matIdx) || prim.vertices.empty()) continue;
      const size_t vCnt = prim.vertices.size();
      std::vector<float> vFoot(vCnt, 0.0f), vHand(vCnt, 0.0f);
      for (size_t vi = 0; vi < vCnt; ++vi) {
        for (int c = 0; c < 4; ++c) {
          const uint32_t ji = prim.vertices[vi].joints[c];
          const float wt = prim.vertices[vi].weights[c];
          if (ji < jointCount && wt > 0.0f) {
            if (jointIsFoot[ji]) vFoot[vi] += wt;
            if (jointIsHand[ji]) vHand[vi] += wt;
          }
        }
      }
      const size_t triCnt = prim.indices.size() / 3u;
      for (size_t ti = 0; ti < triCnt; ++ti) {
        const uint32_t i0 = prim.indices[ti * 3u + 0u];
        const uint32_t i1 = prim.indices[ti * 3u + 1u];
        const uint32_t i2 = prim.indices[ti * 3u + 2u];
        if (i0 >= vCnt || i1 >= vCnt || i2 >= vCnt) continue;
        const float footAvg = (vFoot[i0] + vFoot[i1] + vFoot[i2]) / 3.0f;
        const float handAvg = (vHand[i0] + vHand[i1] + vHand[i2]) / 3.0f;
        const uint8_t tag = (footAvg > 0.45f) ? 3u : ((handAvg > 0.45f) ? 2u : 1u);

        auto wrap01 = [](float q) { return q - std::floor(q); };
        const glm::vec2 uv0(wrap01(prim.vertices[i0].uv.x) * w, wrap01(prim.vertices[i0].uv.y) * h);
        const glm::vec2 uv1(wrap01(prim.vertices[i1].uv.x) * w, wrap01(prim.vertices[i1].uv.y) * h);
        const glm::vec2 uv2(wrap01(prim.vertices[i2].uv.x) * w, wrap01(prim.vertices[i2].uv.y) * h);
        // Skip wrap-seam-spanning degenerate UV triangles
        if (std::max({uv0.x, uv1.x, uv2.x}) - std::min({uv0.x, uv1.x, uv2.x}) > w * 0.5f) continue;
        if (std::max({uv0.y, uv1.y, uv2.y}) - std::min({uv0.y, uv1.y, uv2.y}) > h * 0.5f) continue;

        const int minX = std::max(0, static_cast<int>(std::floor(std::min({uv0.x, uv1.x, uv2.x}))) - 1);
        const int maxX = std::min(static_cast<int>(w) - 1, static_cast<int>(std::ceil(std::max({uv0.x, uv1.x, uv2.x}))) + 1);
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({uv0.y, uv1.y, uv2.y}))) - 1);
        const int maxY = std::min(static_cast<int>(h) - 1, static_cast<int>(std::ceil(std::max({uv0.y, uv1.y, uv2.y}))) + 1);

        const glm::vec2 e0 = uv1 - uv0;
        const glm::vec2 e1 = uv2 - uv1;
        const glm::vec2 e2 = uv0 - uv2;
        const float area2 = e0.x * (uv2.y - uv0.y) - e0.y * (uv2.x - uv0.x);
        const float sgn = (area2 >= 0.0f) ? 1.0f : -1.0f;
        const float tol = -1.35f * std::max({glm::length(e0), glm::length(e1), glm::length(e2), 1.0f});

        for (int py = minY; py <= maxY; ++py) {
          for (int px = minX; px <= maxX; ++px) {
            const glm::vec2 p(px + 0.5f, py + 0.5f);
            const float c0 = (e0.x * (p.y - uv0.y) - e0.y * (p.x - uv0.x)) * sgn;
            const float c1 = (e1.x * (p.y - uv1.y) - e1.y * (p.x - uv1.x)) * sgn;
            const float c2 = (e2.x * (p.y - uv2.y) - e2.y * (p.x - uv2.x)) * sgn;
            if (c0 >= tol && c1 >= tol && c2 >= tol) {
              uint8_t& dst = uvPartMask[static_cast<size_t>(py) * w + px];
              if (tag > dst) dst = tag;
            }
          }
        }
      }
    }

    std::vector<uint8_t> d;
    resizeRgbaBilinear(origAlb.rgba8.data(), origAlb.width, origAlb.height, w, h, d);

    std::vector<uint8_t> origNorm;
    if (mat.normalTexIndex >= 0 && static_cast<size_t>(mat.normalTexIndex) < polishedBaseModel.textures.size()) {
      const GltfTextureData& on = polishedBaseModel.textures[mat.normalTexIndex];
      if (on.width > 0 && on.height > 0 && !on.rgba8.empty()) {
        resizeRgbaBilinear(on.rgba8.data(), on.width, on.height, w, h, origNorm);
      }
    }

    GltfTextureData ormTex;
    ormTex.width = w;
    ormTex.height = h;
    ormTex.rgba8.resize(static_cast<size_t>(w) * h * 4u, 255u);

    GltfTextureData normTex;
    normTex.width = w;
    normTex.height = h;
    normTex.rgba8.resize(static_cast<size_t>(w) * h * 4u, 255u);

    // Precompute 11x11 neighborhood luma so lapel notches, breast/hip pocket welts, sleeve seams,
    // and trouser creases produce crisp local seam AO + stitched edge highlights even on dark suits!
    const size_t totalPx = static_cast<size_t>(w) * h;
    std::vector<float> rawLuma(totalPx, 0.0f);
    std::vector<float> blurH(totalPx, 0.0f);
    std::vector<float> blurLuma(totalPx, 0.0f);
    for (size_t pi = 0; pi < totalPx; ++pi) {
      rawLuma[pi] = (0.299f * d[pi * 4u] + 0.587f * d[pi * 4u + 1u] + 0.114f * d[pi * 4u + 2u]) / 255.0f;
    }
    constexpr int kBlurR = 5;
    for (uint32_t y = 0; y < h; ++y) {
      const size_t row = static_cast<size_t>(y) * w;
      for (uint32_t x = 0; x < w; ++x) {
        float acc = 0.0f;
        int cnt = 0;
        const int x0 = std::max(0, static_cast<int>(x) - kBlurR);
        const int x1 = std::min(static_cast<int>(w) - 1, static_cast<int>(x) + kBlurR);
        for (int sx = x0; sx <= x1; ++sx) { acc += rawLuma[row + sx]; ++cnt; }
        blurH[row + x] = acc / static_cast<float>(cnt);
      }
    }
    for (uint32_t y = 0; y < h; ++y) {
      const int y0 = std::max(0, static_cast<int>(y) - kBlurR);
      const int y1 = std::min(static_cast<int>(h) - 1, static_cast<int>(y) + kBlurR);
      for (uint32_t x = 0; x < w; ++x) {
        float acc = 0.0f;
        int cnt = 0;
        for (int sy = y0; sy <= y1; ++sy) { acc += blurH[static_cast<size_t>(sy) * w + x]; ++cnt; }
        blurLuma[static_cast<size_t>(y) * w + x] = acc / static_cast<float>(cnt);
      }
    }

    constexpr float kClothTile = 11.0f;
    const bool isCharcoalPinstripe = (std::string(preset.id) == "charcoal" || std::string(preset.id) == "midnight_navy");

    for (uint32_t y = 0; y < h; ++y) {
      const float v = static_cast<float>(y) / static_cast<float>(h);
      for (uint32_t x = 0; x < w; ++x) {
        const float u = static_cast<float>(x) / static_cast<float>(w);
        const size_t pixIdx = static_cast<size_t>(y) * w + x;
        const size_t i = pixIdx * 4u;
        const uint8_t partTag = uvPartMask[pixIdx];

        const int r = d[i + 0];
        const int g = d[i + 1];
        const int b = d[i + 2];
        const float luma = rawLuma[pixIdx];
        const float localDiff = luma - blurLuma[pixIdx]; // <0 inside lapel/pocket seams, >0 on raised stitched edges!
        const int chroma = std::max({r, g, b}) - std::min({r, g, b});

        int outR = r;
        int outG = g;
        int outB = b;
        int aoByte = 255;
        int roughByte = 166; // ~0.65 tailored worsted wool satin-matte sheen

        // Amplify baked lapel/pocket/fold normal curvature from business.glb before layering micro-surface normals
        float nx = !origNorm.empty() ? ((static_cast<float>(origNorm[i + 0]) / 127.5f - 1.0f) * 1.75f) : 0.0f;
        float ny = !origNorm.empty() ? ((static_cast<float>(origNorm[i + 1]) / 127.5f - 1.0f) * 1.75f) : 0.0f;
        const float bakedSlope = std::min(1.0f, std::sqrt(nx * nx + ny * ny));

        const bool inHandBox = (v >= 0.808f) && (u <= 0.242f || u >= 0.758f);
        const bool isHandSkin = (partTag == 2u) || (inHandBox && (r > 62) && (r - g >= 4) && (r - b >= 8));
        const bool isShoe = (partTag == 3u);
        const bool isTie = !isHandSkin && !isShoe && (v >= 0.825f) && (u >= 0.34f && u <= 0.66f) && (r > g + 14) && (r > b + 12);
        const bool isShirt = !isHandSkin && !isShoe && !isTie && (luma >= 0.36f) && (chroma <= 32);
        const bool isButton = !isShirt && !isHandSkin && !isShoe && (luma > 0.22f) &&
          ((u >= 0.49f && u <= 0.525f && v >= 0.59f && v <= 0.75f) ||
           ((u <= 0.14f || u >= 0.86f) && v >= 0.72f && v <= 0.80f));

        if (isHandSkin) {
          // Pebble-grain Italian calfskin assassin gloves with crisp knuckle creases & wrist welt
          const float shade = std::clamp(0.72f + (luma - 0.45f) * 0.95f + localDiff * 2.2f, 0.44f, 1.26f);
          const float gx = u * 340.0f;
          const float gy = v * 340.0f;
          const float cellX = gx - std::floor(gx) - 0.5f;
          const float cellY = gy - std::floor(gy) - 0.5f;
          const float pebble = std::clamp(1.0f - std::sqrt(cellX * cellX + cellY * cellY) * 1.85f, 0.0f, 1.0f);
          nx += -cellX * 0.55f;
          ny += -cellY * 0.55f;
          const float wristSeam = (v >= 0.820f && v <= 0.831f) ? 0.72f : 1.0f;
          const float mul = shade * (0.90f + 0.22f * pebble) * wristSeam;
          const float specSheen = pebble * 9.0f;
          outR = clampByte(gloveRgb.r * mul + specSheen);
          outG = clampByte(gloveRgb.g * mul + specSheen);
          outB = clampByte(gloveRgb.b * mul + specSheen * 1.05f);
          aoByte = clampByte(255.0f * std::clamp(0.78f + 0.22f * pebble + localDiff * 2.5f, 0.42f, 1.0f));
          roughByte = clampByte(108.0f + (1.0f - pebble) * 34.0f); // 0.42..0.55 supple calfskin leather sheen
        } else if (isTie) {
          // Diagonal Savile Row woven silk jacquard rep tie
          const float diag = std::sin((x * 1.35f + y * 1.35f) * 0.85f);
          const float fineWeave = std::sin((x - y) * 2.1f);
          nx += diag * 0.34f;
          ny += diag * 0.34f;
          const float tieShade = std::clamp(0.56f + (static_cast<float>(r) / 255.0f) * 0.88f + diag * 0.09f + fineWeave * 0.04f, 0.38f, 1.28f);
          outR = clampByte(tieRgb.r * tieShade + std::max(0.0f, diag) * 10.0f);
          outG = clampByte(tieRgb.g * tieShade + std::max(0.0f, diag) * 10.0f);
          outB = clampByte(tieRgb.b * tieShade + std::max(0.0f, diag) * 10.0f);
          aoByte = clampByte(255.0f * std::clamp(0.90f + localDiff * 2.4f, 0.50f, 1.0f));
          roughByte = clampByte(92.0f + (1.0f - diag * 0.5f) * 26.0f); // 0.36..0.46 lustrous silk
        } else if (isShoe) {
          // Hand-burnished cap-toe Oxford leather dress shoes
          const float shoeShade = std::clamp(0.58f + (luma - 0.08f) * 3.4f + localDiff * 2.6f, 0.42f, 1.35f);
          outR = clampByte(shoeRgb.r * shoeShade + 6.0f);
          outG = clampByte(shoeRgb.g * shoeShade + 6.0f);
          outB = clampByte(shoeRgb.b * shoeShade + 7.0f);
          aoByte = clampByte(255.0f * std::clamp(0.86f + localDiff * 3.0f, 0.40f, 1.0f));
          roughByte = 68; // ~0.27 polished Oxford calfskin
        } else if (isShirt) {
          // Crisp Egyptian cotton poplin dress shirt with collar & placket seam AO
          const float shirtShade = std::clamp(0.72f + (luma - 0.55f) * 0.95f + localDiff * 1.85f, 0.52f, 1.12f);
          float weaveMul = 1.0f;
          int clothRough = 186;
          float packAo = 1.0f;
          if (shirtPack.valid) {
            const uint32_t sz = ClothPack::kSize;
            const uint32_t tx = static_cast<uint32_t>(std::floor(u * 38.0f * sz)) % sz;
            const uint32_t ty = static_cast<uint32_t>(std::floor(v * 38.0f * sz)) % sz;
            const size_t ti = (static_cast<size_t>(ty) * sz + tx) * 4u;
            const float cl = (shirtPack.color[ti] + shirtPack.color[ti + 1] + shirtPack.color[ti + 2]) / (3.0f * 255.0f);
            const float centered = cl - shirtPack.meanLuma;
            weaveMul = std::clamp(1.0f + centered * 0.34f, 0.92f, 1.07f);
            clothRough = std::clamp(static_cast<int>(std::lround(170.0f + (shirtPack.rough[ti] / 255.0f) * 34.0f)), 166, 206);
            nx += (static_cast<float>(shirtPack.normal[ti]) / 127.5f - 1.0f) * 0.65f;
            ny += (static_cast<float>(shirtPack.normal[ti + 1]) / 127.5f - 1.0f) * 0.65f;
            if (!shirtPack.ao.empty()) packAo = 0.88f + 0.12f * (shirtPack.ao[ti] / 255.0f);
          }
          const float mul = shirtShade * weaveMul;
          outR = clampByte(shirtRgb.r * mul);
          outG = clampByte(shirtRgb.g * mul);
          outB = clampByte(shirtRgb.b * mul);
          aoByte = clampByte(255.0f * std::clamp(packAo * (0.94f + localDiff * 3.2f - bakedSlope * 0.14f), 0.38f, 1.0f));
          roughByte = clothRough;
        } else if (isButton) {
          // Polished horn suit buttons
          outR = 38;
          outG = 40;
          outB = 48;
          aoByte = 190;
          roughByte = 78;
        } else if (partTag == 1u || luma > 0.008f) {
          // Bespoke Savile Row Super-150s Worsted Wool / Herringbone Twill:
          // Combines 2K photogrammetry cloth scan + crisp diagonal herringbone micro-ridge + seam/lapel relief!
          const float foldBase = std::clamp(0.76f + (luma - 0.085f) * 3.1f + localDiff * 4.2f, 0.44f, 1.34f);

          // Crisp Savile Row herringbone chevron + twill yarn ridge at real thread scale
          const float hBand = std::fmod(u * 96.0f, 2.0f);
          const float chevronDir = (hBand < 1.0f) ? 1.0f : -1.0f;
          const float twillPhase = (u * 320.0f + chevronDir * v * 320.0f) * 3.14159265f;
          const float twillRidge = std::sin(twillPhase);
          nx += twillRidge * 0.28f;
          ny += twillRidge * chevronDir * 0.28f;

          float yarnContrast = twillRidge * 0.11f;
          int clothRough = 156; // ~0.61 satin worsted wool
          float packAo = 1.0f;
          if (suitPack.valid) {
            const uint32_t sz = ClothPack::kSize;
            const uint32_t tx = static_cast<uint32_t>(std::floor(u * kClothTile * sz)) % sz;
            const uint32_t ty = static_cast<uint32_t>(std::floor(v * kClothTile * sz)) % sz;
            const size_t ti = (static_cast<size_t>(ty) * sz + tx) * 4u;
            const float cl = (suitPack.color[ti] + suitPack.color[ti + 1] + suitPack.color[ti + 2]) / (3.0f * 255.0f);
            yarnContrast += (cl - suitPack.meanLuma) * 1.15f;
            clothRough = std::clamp(static_cast<int>(std::lround(138.0f + (suitPack.rough[ti] / 255.0f) * 44.0f - twillRidge * 10.0f)), 128, 188);
            nx += (static_cast<float>(suitPack.normal[ti]) / 127.5f - 1.0f) * 1.55f;
            ny += (static_cast<float>(suitPack.normal[ti + 1]) / 127.5f - 1.0f) * 1.55f;
            if (!suitPack.ao.empty()) packAo = 0.72f + 0.28f * (suitPack.ao[ti] / 255.0f);
          }

          // Subtle tonal chalk pinstripe on Continental Charcoal & Savile Midnight
          float stripeLift = 0.0f;
          if (isCharcoalPinstripe) {
            const float sFrac = std::abs(std::fmod(u * 64.0f, 1.0f) - 0.5f);
            if (sFrac < 0.055f) stripeLift = (1.0f - sFrac / 0.055f) * 14.0f;
          }

          const float weaveMul = std::clamp(1.0f + yarnContrast, 0.74f, 1.28f);
          const float mul = foldBase * weaveMul;
          // Subtle worsted-wool silver-indigo fiber glint + raised lapel/pocket pick-stitch edge highlight
          // so even jet-black suits show crisp woven threads, lapel rolls, and pocket flaps!
          const float seamLip = std::clamp(localDiff * 5.5f, 0.0f, 1.0f) * 18.0f;
          const float fiberLift = std::max(0.0f, yarnContrast) * 22.0f + seamLip + stripeLift;

          outR = clampByte(suitRgb.r * mul + fiberLift * 0.94f);
          outG = clampByte(suitRgb.g * mul + fiberLift * 0.97f);
          outB = clampByte(suitRgb.b * mul + fiberLift * 1.06f);
          aoByte = clampByte(255.0f * std::clamp(packAo * (0.94f + localDiff * 4.8f - bakedSlope * 0.22f), 0.30f, 1.0f));
          roughByte = clothRough;
        }

        d[i + 0] = static_cast<uint8_t>(outR);
        d[i + 1] = static_cast<uint8_t>(outG);
        d[i + 2] = static_cast<uint8_t>(outB);

        // glTF ORM convention: R = Ambient Occlusion, G = Roughness, B = Metallic
        ormTex.rgba8[i + 0] = static_cast<uint8_t>(aoByte);
        ormTex.rgba8[i + 1] = static_cast<uint8_t>(roughByte);
        ormTex.rgba8[i + 2] = 0u;
        ormTex.rgba8[i + 3] = 255u;

        const float nz = 1.0f;
        const float nInv = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
        normTex.rgba8[i + 0] = static_cast<uint8_t>(clampByte((nx * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 1] = static_cast<uint8_t>(clampByte((ny * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 2] = static_cast<uint8_t>(clampByte((nz * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 3] = 255u;
      }
    }

    outModel.textures[mat.baseColorTexIndex].width = w;
    outModel.textures[mat.baseColorTexIndex].height = h;
    outModel.textures[mat.baseColorTexIndex].rgba8 = std::move(d);

    if (mat.normalTexIndex >= 0 && static_cast<size_t>(mat.normalTexIndex) < outModel.textures.size()) {
      outModel.textures[mat.normalTexIndex] = std::move(normTex);
    } else {
      mat.normalTexIndex = static_cast<int32_t>(outModel.textures.size());
      outModel.textures.push_back(std::move(normTex));
    }

    mat.metallicRoughnessTexIndex = static_cast<int32_t>(outModel.textures.size());
    outModel.textures.push_back(std::move(ormTex));
    mat.baseColor = glm::vec4(1.0f);
    mat.metallic = 0.0f;
    mat.roughness = 1.0f; // Modulated per-pixel by ormTex.g (0.95 suit, 0.70 gloves, 0.52 shoes)
  }
}

const std::vector<CivilianVariantDef>& CharacterTailor::civilianVariants() {
  static const std::vector<CivilianVariantDef> kCivVariants = {
    // -----------------------------------------------------------------------
    // 1. UrbanCasual (civilian.glb — 6 distinct jackets, shirts, denim/chinos & skin tones)
    // -----------------------------------------------------------------------
    {CivilianArchetypeKind::UrbanCasual, 0, "civ_charcoal_henley",  "Charcoal Wool Overshirt",
     "#3f454f", "#9e4b3b", "#2a4668", "#8f5b44", "#222222", "#e2b89d", "#241b16", "suit_wool",  true},
    {CivilianArchetypeKind::UrbanCasual, 1, "civ_camel_suede",      "Camel Suede Bomber",
     "#b58354", "#eceae4", "#5c7ea3", "#e6e4de", "#222222", "#966445", "#141110", "suit_linen", true},
    {CivilianArchetypeKind::UrbanCasual, 2, "civ_olive_field",      "Olive Canvas Field Jacket",
     "#44523c", "#c8ccd2", "#1e293b", "#452e22", "#222222", "#ebcfc0", "#4a3322", "suit_twill", true},
    {CivilianArchetypeKind::UrbanCasual, 3, "civ_burgundy_cord",    "Burgundy Corduroy Blazer",
     "#662532", "#e8dfc8", "#3a3d45", "#522128", "#222222", "#66412c", "#0f0d0d", "suit_twill", true},
    {CivilianArchetypeKind::UrbanCasual, 4, "civ_navy_harrington",  "Navy Harrington Jacket",
     "#223654", "#9ec0de", "#b8a382", "#e8e8ea", "#222222", "#cfa282", "#1c1714", "suit_wool",  true},
    {CivilianArchetypeKind::UrbanCasual, 5, "civ_obsidian_leather", "Obsidian Moto Jacket",
     "#24272e", "#8f242c", "#1b1e24", "#202228", "#222222", "#b88662", "#121010", "suit_wool",  true},

    // -----------------------------------------------------------------------
    // 2. StreetFlannel (delivery.glb — 5 plaid flannels, couriers, cuffed jeans & beanies)
    // -----------------------------------------------------------------------
    {CivilianArchetypeKind::StreetFlannel, 0, "flannel_crimson",    "Crimson Lumberjack Flannel",
     "#b8292f", "#24161a", "#5f7fa3", "#1d1f24", "#2b2e36", "#dfb397", "#1e1713", "suit_twill", true},
    {CivilianArchetypeKind::StreetFlannel, 1, "flannel_forest",     "Forest & Gold Plaid",
     "#2c593d", "#c79b3b", "#243b59", "#a87442", "#3b4734", "#8f5d3e", "#120f0e", "suit_twill", true},
    {CivilianArchetypeKind::StreetFlannel, 2, "flannel_cobalt",     "Pacific Cobalt Check",
     "#2c588f", "#dce4ee", "#474c54", "#3d291e", "#1d2d47", "#ebd0c0", "#4f3724", "suit_twill", true},
    {CivilianArchetypeKind::StreetFlannel, 3, "flannel_ochre",      "Mustard Ochre Flannel",
     "#bf862b", "#2e241b", "#222f42", "#5c3a24", "#59222b", "#613d29", "#0e0c0c", "suit_twill", true},
    {CivilianArchetypeKind::StreetFlannel, 4, "courier_express",    "Westgate Express Courier",
     "#236478", "#e09f2d", "#8c7a62", "#1f2226", "#1c3b47", "#c79979", "#1a1512", "shirt_cotton", true},

    // -----------------------------------------------------------------------
    // 3. CorporateExec (business.glb — 5 bare-handed downtown suits & summer linen)
    // -----------------------------------------------------------------------
    {CivilianArchetypeKind::CorporateExec, 0, "exec_banker_grey",   "Downtown Banker's Grey",
     "#58606d", "#d8e6f5", "#1f3558", "#23252b", "#222222", "#e4baa0", "#29201a", "suit_wool",  true},
    {CivilianArchetypeKind::CorporateExec, 1, "exec_sand_linen",    "Riviera Sandstone Linen",
     "#c4b296", "#f4f2ec", "#b5493a", "#6b442b", "#222222", "#996747", "#141110", "suit_linen", true},
    {CivilianArchetypeKind::CorporateExec, 2, "exec_mid_blue",      "Pacific Executive Blue",
     "#2b4770", "#f2f4f8", "#b88d32", "#4f301f", "#222222", "#69432e", "#0f0d0d", "suit_twill", true},
    {CivilianArchetypeKind::CorporateExec, 3, "exec_taupe_tweed",   "Sovereign Taupe Tweed",
     "#6e6256", "#f0eadf", "#264736", "#3b281e", "#222222", "#eccfc0", "#6b6866", "suit_wool",  true},
    {CivilianArchetypeKind::CorporateExec, 4, "exec_slate_plum",    "Financial Slate Suit",
     "#3b424f", "#e6def0", "#592842", "#1d1f24", "#222222", "#c49472", "#181412", "suit_twill", true},

    // -----------------------------------------------------------------------
    // 4. CoastalAthlete (sports.glb — 1 beach swimmer + 3 clothed coastal joggers)
    // -----------------------------------------------------------------------
    {CivilianArchetypeKind::CoastalAthlete, 0, "beach_swimmer",     "Del Sol Beach Swimmer",
     "#1e6b9e", "#e8eef5", "#1b2838", "#e0ded8", "#222222", "#d9a989", "#2b2018", "shirt_cotton", false},
    {CivilianArchetypeKind::CoastalAthlete, 1, "jogger_cobalt",     "Coastal Track Runner",
     "#225ea8", "#f0f4f8", "#1f242d", "#1e3a6e", "#222222", "#e8c4ad", "#3d2a1d", "shirt_cotton", true},
    {CivilianArchetypeKind::CoastalAthlete, 2, "jogger_crimson",    "Mirror Park Sprinter",
     "#b82834", "#f2c641", "#23262e", "#262930", "#222222", "#6b4530", "#100e0e", "shirt_cotton", true},
    {CivilianArchetypeKind::CoastalAthlete, 3, "jogger_emerald",    "Venice Canal Jogger",
     "#267a5c", "#e6ecea", "#2b3340", "#1e3b30", "#222222", "#b88662", "#1a1512", "shirt_cotton", true},

    // -----------------------------------------------------------------------
    // 5. HarborTrades (construction.glb — 3 dockworkers & municipal trades)
    // -----------------------------------------------------------------------
    {CivilianArchetypeKind::HarborTrades, 0, "trades_hivis",        "Seaport Dock Supervisor",
     "#3b6998", "#d4dce6", "#2b4566", "#2b2623", "#e8c42a", "#dea98a", "#2b211a", "suit_twill", true},
    {CivilianArchetypeKind::HarborTrades, 1, "trades_orange",       "Municipal Road Crew",
     "#8f422c", "#e6dcc8", "#354458", "#38281e", "#e06224", "#6e4731", "#121010", "suit_twill", true},
    {CivilianArchetypeKind::HarborTrades, 2, "trades_olive",        "Harbor Rigging Mechanic",
     "#4a5940", "#cfd4cc", "#263242", "#242426", "#e6e8ec", "#c49370", "#4f4c4a", "suit_twill", true},

    // -----------------------------------------------------------------------
    // 6. FireRescue (firefighter.glb — 2 civic fire & rescue responders)
    // -----------------------------------------------------------------------
    {CivilianArchetypeKind::FireRescue, 0, "rescue_turnout",        "WGFR Engine Firefighter",
     "#242b38", "#d8e63a", "#262d3a", "#1c1d21", "#e2c428", "#e0b498", "#241b15", "suit_twill", true},
    {CivilianArchetypeKind::FireRescue, 1, "rescue_battalion",      "WGFR Battalion Chief",
     "#333946", "#dce842", "#2b313d", "#1c1d21", "#bd2428", "#8c5b3e", "#121010", "suit_twill", true},
  };
  return kCivVariants;
}

int CharacterTailor::civilianVariantCount(CivilianArchetypeKind archetype) {
  int cnt = 0;
  for (const auto& v : civilianVariants()) {
    if (v.archetype == archetype) ++cnt;
  }
  return std::max(1, cnt);
}

const CivilianVariantDef& CharacterTailor::findCivilianVariant(CivilianArchetypeKind archetype, int variantIdx) {
  const auto& all = civilianVariants();
  std::vector<const CivilianVariantDef*> matches;
  for (const auto& v : all) {
    if (v.archetype == archetype) matches.push_back(&v);
  }
  if (!matches.empty()) {
    const int idx = ((variantIdx % static_cast<int>(matches.size())) + static_cast<int>(matches.size())) %
                    static_cast<int>(matches.size());
    return *matches[static_cast<size_t>(idx)];
  }
  return all.front();
}

void CharacterTailor::applyCivilianTailoring(
  const GltfModel& polishedBaseModel,
  GltfModel& outModel,
  const std::filesystem::path& publicDir,
  CivilianArchetypeKind archetype,
  int variantIdx
) {
  if (archetype == CivilianArchetypeKind::CorporateExec) {
    // CorporateExec reuses business.glb's Savile Row cloth tailoring, then restores natural bare skin hands
    // and applies multi-ethnic face/hand skin & hair diversity so Julian Voss's gloves stay unique!
    outModel = polishedBaseModel;
  } else {
    outModel = polishedBaseModel;
  }

  const CivilianVariantDef& vd = findCivilianVariant(archetype, variantIdx);
  const ClothPack& fabricPack = getCachedClothPack(publicDir, vd.clothPackId ? vd.clothPackId : "suit_twill");
  const ClothPack& shirtPack  = getCachedClothPack(publicDir, "shirt_cotton");

  const RgbByte primRgb  = parseHexRgb(vd.primaryHex);
  const RgbByte secRgb   = parseHexRgb(vd.secondaryHex);
  const RgbByte pantsRgb = parseHexRgb(vd.pantsHex);
  const RgbByte shoeRgb  = parseHexRgb(vd.shoeHex);
  const RgbByte gearRgb  = parseHexRgb(vd.headgearHex);
  const RgbByte skinRgb  = parseHexRgb(vd.skinHex);
  const RgbByte hairRgb  = parseHexRgb(vd.hairHex);

  // Compute bind-pose world/model vertex positions so every UV texel gets exact 3D meter (vx, vy, vz) & bone tags
  const size_t nodeCount = polishedBaseModel.nodes.size();
  std::vector<glm::mat4> nodeWorld(nodeCount, glm::mat4(1.0f));
  std::vector<uint8_t> nodeDone(nodeCount, 0u);
  auto evalNodeWorld = [&](auto& self, size_t ni) -> const glm::mat4& {
    if (nodeDone[ni]) return nodeWorld[ni];
    const auto& nd = polishedBaseModel.nodes[ni];
    const glm::mat4 localM =
      glm::translate(glm::mat4(1.0f), nd.restT) *
      glm::mat4_cast(nd.restR) *
      glm::scale(glm::mat4(1.0f), nd.restS);
    if (nd.parent >= 0 && static_cast<size_t>(nd.parent) < nodeCount) {
      nodeWorld[ni] = self(self, static_cast<size_t>(nd.parent)) * localM;
    } else {
      nodeWorld[ni] = localM;
    }
    nodeDone[ni] = 1u;
    return nodeWorld[ni];
  };
  for (size_t ni = 0; ni < nodeCount; ++ni) evalNodeWorld(evalNodeWorld, ni);

  const size_t jointCount = polishedBaseModel.skin.jointNodeIndices.size();
  std::vector<glm::mat4> restSkinMat(jointCount, glm::mat4(1.0f));
  std::vector<uint8_t> jointTag(jointCount, 1u); // 1=torso, 2=hand, 3=foot, 4=leg, 5=arm, 6=head
  for (size_t ji = 0; ji < jointCount; ++ji) {
    const int32_t ni = polishedBaseModel.skin.jointNodeIndices[ji];
    if (ni >= 0 && static_cast<size_t>(ni) < nodeCount && ji < polishedBaseModel.skin.inverseBindMatrices.size()) {
      restSkinMat[ji] = nodeWorld[static_cast<size_t>(ni)] * polishedBaseModel.skin.inverseBindMatrices[ji];
    }
    if (ni < 0 || static_cast<size_t>(ni) >= polishedBaseModel.nodes.size()) continue;
    const std::string nm = toLowerCopy(polishedBaseModel.nodes[ni].name);
    if (containsAny(nm, {"foot", "toebase"})) jointTag[ji] = 3u;
    else if (containsAny(nm, {"hand", "finger", "thumb", "index", "mid", "ring", "pinky"})) jointTag[ji] = 2u;
    else if (containsAny(nm, {"upleg", "thigh", "calf", "leg", "knee"})) jointTag[ji] = 4u;
    else if (containsAny(nm, {"upperarm", "forearm", "clavicle", "shoulder"})) jointTag[ji] = 5u;
    else if (containsAny(nm, {"head", "neck"})) jointTag[ji] = 6u;
  }

  auto recolorSkin = [&](float r, float g, float b, float& outR, float& outG, float& outB) {
    const float lum = (0.299f * r + 0.587f * g + 0.114f * b) / 255.0f;
    const float microShade = std::clamp(lum / 0.67f, 0.32f, 1.32f);
    // Preserve subtle natural lip/cheek vascular warmth while shifting melanin cleanly
    const float blush = std::clamp((r - g * 1.18f) / 65.0f, 0.0f, 0.35f);
    outR = std::clamp(skinRgb.r * microShade * (1.0f + blush * 0.28f), 8.0f, 252.0f);
    outG = std::clamp(skinRgb.g * microShade * (1.0f - blush * 0.10f), 6.0f, 248.0f);
    outB = std::clamp(skinRgb.b * microShade * (1.0f - blush * 0.14f), 5.0f, 244.0f);
  };

  constexpr uint32_t kCivTexSz = 512u;

  for (size_t matIdx = 0; matIdx < outModel.materials.size(); ++matIdx) {
    auto& mat = outModel.materials[matIdx];
    const std::string low = toLowerCopy(mat.name);
    if (containsAny(low, {"opacity", "eyebrow", "eyelash", "visor", "tools"})) {
      continue;
    }
    if (mat.baseColorTexIndex < 0 || static_cast<size_t>(mat.baseColorTexIndex) >= polishedBaseModel.textures.size()) {
      continue;
    }
    const GltfTextureData& origAlb = polishedBaseModel.textures[mat.baseColorTexIndex];
    if (origAlb.width == 0 || origAlb.height == 0 || origAlb.rgba8.empty()) continue;

    const bool isHeadMat   = containsAny(low, {"head", "face", "skin"});
    const bool isHelmetMat = containsAny(low, {"helmet"});
    const uint32_t w = std::min<uint32_t>(kCivTexSz, origAlb.width);
    const uint32_t h = std::min<uint32_t>(kCivTexSz, origAlb.height);
    const size_t totalPx = static_cast<size_t>(w) * h;

    // Rasterize barycentric 3D vertex coordinates (vx, vy) & skeletal region tag into UV space
    std::vector<uint8_t> uvTag(totalPx, 0u);
    std::vector<float> uvPosX(totalPx, 0.0f);
    std::vector<float> uvPosY(totalPx, -1.0f); // -1.0 = unrasterized UV gutter
    for (const auto& prim : polishedBaseModel.primitives) {
      if (prim.materialIndex != static_cast<int32_t>(matIdx) || prim.vertices.empty()) continue;
      const size_t vCnt = prim.vertices.size();
      std::vector<uint8_t> vTag(vCnt, 1u);
      std::vector<float> vFoot(vCnt, 0.0f), vHand(vCnt, 0.0f);
      std::vector<glm::vec3> vSkinnedPos(vCnt, glm::vec3(0.0f));
      for (size_t vi = 0; vi < vCnt; ++vi) {
        float bestW = -1.0f;
        uint8_t bestT = 1u;
        glm::mat4 skinM(0.0f);
        float wSum = 0.0f;
        for (int c = 0; c < 4; ++c) {
          const uint32_t ji = prim.vertices[vi].joints[c];
          const float wt = prim.vertices[vi].weights[c];
          if (ji < jointCount) {
            if (wt > bestW) {
              bestW = wt;
              bestT = jointTag[ji];
            }
            if (wt > 0.0f) {
              skinM += restSkinMat[ji] * wt;
              wSum += wt;
              if (jointTag[ji] == 3u) vFoot[vi] += wt;
              if (jointTag[ji] == 2u) vHand[vi] += wt;
            }
          }
        }
        vTag[vi] = bestT;
        vSkinnedPos[vi] = (wSum > 1e-4f)
          ? glm::vec3(skinM * glm::vec4(prim.vertices[vi].position, 1.0f))
          : prim.vertices[vi].position;
      }

      const size_t triCnt = prim.indices.size() / 3u;
      for (size_t ti = 0; ti < triCnt; ++ti) {
        const uint32_t i0 = prim.indices[ti * 3u + 0u];
        const uint32_t i1 = prim.indices[ti * 3u + 1u];
        const uint32_t i2 = prim.indices[ti * 3u + 2u];
        if (i0 >= vCnt || i1 >= vCnt || i2 >= vCnt) continue;

        auto wrap01 = [](float q) { return q - std::floor(q); };
        const glm::vec2 uv0(wrap01(prim.vertices[i0].uv.x) * w, wrap01(prim.vertices[i0].uv.y) * h);
        const glm::vec2 uv1(wrap01(prim.vertices[i1].uv.x) * w, wrap01(prim.vertices[i1].uv.y) * h);
        const glm::vec2 uv2(wrap01(prim.vertices[i2].uv.x) * w, wrap01(prim.vertices[i2].uv.y) * h);
        if (std::max({uv0.x, uv1.x, uv2.x}) - std::min({uv0.x, uv1.x, uv2.x}) > w * 0.55f) continue;
        if (std::max({uv0.y, uv1.y, uv2.y}) - std::min({uv0.y, uv1.y, uv2.y}) > h * 0.55f) continue;

        const float area = (uv1.x - uv0.x) * (uv2.y - uv0.y) - (uv1.y - uv0.y) * (uv2.x - uv0.x);
        if (std::abs(area) < 1e-4f) continue;
        const float invArea = 1.0f / area;
        const float sgn = (area >= 0.0f) ? 1.0f : -1.0f;
        const glm::vec2 e0 = uv1 - uv0, e1 = uv2 - uv1, e2 = uv0 - uv2;
        const float tol = -1.35f * std::max({glm::length(e0), glm::length(e1), glm::length(e2), 1.0f});

        // Majority-weight triangle tag so sleeve/trouser cuff triangles never bleed into hand/shoe
        const float footAvg = (vFoot[i0] + vFoot[i1] + vFoot[i2]) / 3.0f;
        const float handAvg = (vHand[i0] + vHand[i1] + vHand[i2]) / 3.0f;
        uint8_t triTag = vTag[i0];
        if (footAvg > 0.48f) triTag = 3u;
        else if (handAvg > 0.48f) triTag = 2u;
        else if (triTag == 2u || triTag == 3u) triTag = 1u;

        const glm::vec3 p0 = vSkinnedPos[i0];
        const glm::vec3 p1 = vSkinnedPos[i1];
        const glm::vec3 p2 = vSkinnedPos[i2];

        const int minX = std::max(0, static_cast<int>(std::floor(std::min({uv0.x, uv1.x, uv2.x}))) - 1);
        const int maxX = std::min(static_cast<int>(w) - 1, static_cast<int>(std::ceil(std::max({uv0.x, uv1.x, uv2.x}))) + 1);
        const int minY = std::max(0, static_cast<int>(std::floor(std::min({uv0.y, uv1.y, uv2.y}))) - 1);
        const int maxY = std::min(static_cast<int>(h) - 1, static_cast<int>(std::ceil(std::max({uv0.y, uv1.y, uv2.y}))) + 1);

        for (int py = minY; py <= maxY; ++py) {
          for (int px = minX; px <= maxX; ++px) {
            const glm::vec2 p(px + 0.5f, py + 0.5f);
            const float c0 = (e0.x * (p.y - uv0.y) - e0.y * (p.x - uv0.x)) * sgn;
            const float c1 = (e1.x * (p.y - uv1.y) - e1.y * (p.x - uv1.x)) * sgn;
            const float c2 = (e2.x * (p.y - uv2.y) - e2.y * (p.x - uv2.x)) * sgn;
            const bool strictInside = (c0 >= -0.02f && c1 >= -0.02f && c2 >= -0.02f);
            const size_t idx = static_cast<size_t>(py) * w + px;
            // True interior texels always write; dilated UV-seam gutter halo only fills empty gutter texels (uvTag == 0)
            // so neighboring arm/back triangles NEVER overwrite interior chest/shorts texels!
            if (strictInside || (uvTag[idx] == 0u && c0 >= tol && c1 >= tol && c2 >= tol)) {
              const float w0 = std::clamp(((uv1.x - p.x) * (uv2.y - p.y) - (uv1.y - p.y) * (uv2.x - p.x)) * invArea, 0.0f, 1.0f);
              const float w1 = std::clamp(((uv2.x - p.x) * (uv0.y - p.y) - (uv2.y - p.y) * (uv0.x - p.x)) * invArea, 0.0f, 1.0f);
              const float w2 = std::max(0.0f, 1.0f - w0 - w1);
              uvTag[idx] = strictInside ? (triTag | 0x80u) : triTag;
              uvPosX[idx] = p0.x * w0 + p1.x * w1 + p2.x * w2;
              uvPosY[idx] = p0.y * w0 + p1.y * w1 + p2.y * w2;
            }
          }
        }
      }
    }

    std::vector<uint8_t> d;
    resizeRgbaBilinear(origAlb.rgba8.data(), origAlb.width, origAlb.height, w, h, d);

    std::vector<uint8_t> origNorm;
    if (mat.normalTexIndex >= 0 && static_cast<size_t>(mat.normalTexIndex) < polishedBaseModel.textures.size()) {
      const GltfTextureData& on = polishedBaseModel.textures[mat.normalTexIndex];
      if (on.width > 0 && on.height > 0 && !on.rgba8.empty()) {
        resizeRgbaBilinear(on.rgba8.data(), on.width, on.height, w, h, origNorm);
      }
    }

    GltfTextureData ormTex;
    ormTex.width = w;
    ormTex.height = h;
    ormTex.rgba8.resize(totalPx * 4u, 255u);

    GltfTextureData normTex;
    normTex.width = w;
    normTex.height = h;
    normTex.rgba8.resize(totalPx * 4u, 255u);

    // 1) Helmet material (construction.glb hardhat / firefighter.glb turnout helmet)
    if (isHelmetMat) {
      for (size_t pi = 0; pi < totalPx; ++pi) {
        const size_t i = pi * 4u;
        const float r = d[i], g = d[i + 1], b = d[i + 2];
        const float lum = (0.299f * r + 0.587f * g + 0.114f * b) / 255.0f;
        const float maxC = std::max({r, g, b}) / 255.0f;
        const float minC = std::min({r, g, b}) / 255.0f;
        // Keep black rubber ear-muffs / straps dark; recolor painted shell cleanly
        if (lum > 0.24f) {
          const float sh = std::clamp(0.55f + lum * 0.72f, 0.35f, 1.25f);
          d[i + 0] = static_cast<uint8_t>(clampByte(gearRgb.r * sh));
          d[i + 1] = static_cast<uint8_t>(clampByte(gearRgb.g * sh));
          d[i + 2] = static_cast<uint8_t>(clampByte(gearRgb.b * sh));
          ormTex.rgba8[i + 0] = static_cast<uint8_t>(clampByte(195.0f + 60.0f * lum));
          ormTex.rgba8[i + 1] = (maxC - minC < 0.10f && lum > 0.68f) ? 68u : 92u; // glossy ABS polycarbonate shell!
          ormTex.rgba8[i + 2] = 0u;
        } else {
          ormTex.rgba8[i + 0] = 190u;
          ormTex.rgba8[i + 1] = 215u;
          ormTex.rgba8[i + 2] = 0u;
        }
        if (!origNorm.empty()) {
          normTex.rgba8[i + 0] = origNorm[i + 0];
          normTex.rgba8[i + 1] = origNorm[i + 1];
          normTex.rgba8[i + 2] = origNorm[i + 2];
        } else {
          normTex.rgba8[i + 0] = 128u;
          normTex.rgba8[i + 1] = 128u;
          normTex.rgba8[i + 2] = 255u;
        }
      }
      outModel.textures[mat.baseColorTexIndex].width = w;
      outModel.textures[mat.baseColorTexIndex].height = h;
      outModel.textures[mat.baseColorTexIndex].rgba8 = std::move(d);
      if (mat.normalTexIndex >= 0 && static_cast<size_t>(mat.normalTexIndex) < outModel.textures.size()) {
        outModel.textures[mat.normalTexIndex] = std::move(normTex);
      }
      mat.metallicRoughnessTexIndex = static_cast<int32_t>(outModel.textures.size());
      outModel.textures.push_back(std::move(ormTex));
      mat.baseColor = glm::vec4(1.0f);
      mat.metallic = 0.0f;
      mat.roughness = 1.0f;
      continue;
    }

    // 2) Head material: Multi-ethnic facial skin + hair/beard tone + knit beanie (on StreetFlannel)
    if (isHeadMat) {
      for (size_t pi = 0; pi < totalPx; ++pi) {
        const size_t i = pi * 4u;
        const float r = d[i], g = d[i + 1], b = d[i + 2];
        const float maxC = std::max({r, g, b});
        const float minC = std::min({r, g, b});
        const float sat = (maxC > 1.0f) ? ((maxC - minC) / maxC) : 0.0f;
        const float lum = (0.299f * r + 0.587f * g + 0.114f * b) / 255.0f;
        const float vy = uvPosY[pi];

        float nx = 0.0f, ny = 0.0f;
        if (!origNorm.empty()) {
          nx = (static_cast<float>(origNorm[i + 0]) / 127.5f - 1.0f) * 1.25f;
          ny = (static_cast<float>(origNorm[i + 1]) / 127.5f - 1.0f) * 1.25f;
        }
        int roughB = 192;
        int aoB = 242;

        // Knit wool beanie on StreetFlannel (delivery.glb crown/forehead cap: low chroma & high Y)
        if (archetype == CivilianArchetypeKind::StreetFlannel && vy > 1.635f && sat < 0.24f) {
          const float u = static_cast<float>(pi % w) / static_cast<float>(w);
          const float rib = std::sin(u * 380.0f);
          nx += rib * 0.36f;
          const float sh = std::clamp(0.55f + lum * 1.45f + rib * 0.08f, 0.34f, 1.28f);
          d[i + 0] = static_cast<uint8_t>(clampByte(gearRgb.r * sh));
          d[i + 1] = static_cast<uint8_t>(clampByte(gearRgb.g * sh));
          d[i + 2] = static_cast<uint8_t>(clampByte(gearRgb.b * sh));
          roughB = 228;
          aoB = static_cast<int>(clampByte(215.0f + rib * 25.0f));
        } else if (sat < 0.15f && lum > 0.54f) {
          // Eye sclera / teeth highlights: keep crisp natural white
          roughB = 72;
        } else if (lum < 0.23f || (sat < 0.20f && lum < 0.32f)) {
          // Painted scalp hair, beard, eyebrows & eyelashes
          const float hSh = std::clamp(0.55f + lum * 2.8f, 0.35f, 1.45f);
          d[i + 0] = static_cast<uint8_t>(clampByte(hairRgb.r * hSh));
          d[i + 1] = static_cast<uint8_t>(clampByte(hairRgb.g * hSh));
          d[i + 2] = static_cast<uint8_t>(clampByte(hairRgb.b * hSh));
          roughB = 236;
          aoB = 220;
        } else if (!(lum > 0.75f && sat < 0.14f) && r >= g * 0.94f && g >= b * 0.84f && sat >= 0.09f) {
          // Facial / neck / ear human skin (excludes white sclera/teeth while catching soft jawline shadows)
          float sr = r, sg = g, sb = b;
          recolorSkin(r, g, b, sr, sg, sb);
          const float blend = std::clamp((sat - 0.08f) / 0.10f, 0.0f, 1.0f);
          d[i + 0] = static_cast<uint8_t>(clampByte(r * (1.0f - blend) + sr * blend));
          d[i + 1] = static_cast<uint8_t>(clampByte(g * (1.0f - blend) + sg * blend));
          d[i + 2] = static_cast<uint8_t>(clampByte(b * (1.0f - blend) + sb * blend));
          roughB = 186;
          aoB = static_cast<int>(clampByte(205.0f + 50.0f * lum));
        }

        ormTex.rgba8[i + 0] = static_cast<uint8_t>(aoB);
        ormTex.rgba8[i + 1] = static_cast<uint8_t>(roughB);
        ormTex.rgba8[i + 2] = 0u;
        ormTex.rgba8[i + 3] = 255u;

        const float nInv = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);
        normTex.rgba8[i + 0] = static_cast<uint8_t>(clampByte((nx * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 1] = static_cast<uint8_t>(clampByte((ny * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 2] = static_cast<uint8_t>(clampByte((1.0f * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 3] = 255u;
      }

      outModel.textures[mat.baseColorTexIndex].width = w;
      outModel.textures[mat.baseColorTexIndex].height = h;
      outModel.textures[mat.baseColorTexIndex].rgba8 = std::move(d);
      if (mat.normalTexIndex >= 0 && static_cast<size_t>(mat.normalTexIndex) < outModel.textures.size()) {
        outModel.textures[mat.normalTexIndex] = std::move(normTex);
      } else {
        mat.normalTexIndex = static_cast<int32_t>(outModel.textures.size());
        outModel.textures.push_back(std::move(normTex));
      }
      mat.metallicRoughnessTexIndex = static_cast<int32_t>(outModel.textures.size());
      outModel.textures.push_back(std::move(ormTex));
      mat.baseColor = glm::vec4(1.0f);
      mat.metallic = 0.0f;
      mat.roughness = 1.0f;
      continue;
    }

    // 3) Body material: Local seam high-pass AO + UV-island chroma neighborhood + Archetype-specific PBR tailoring
    std::vector<float> pixLuma(totalPx, 0.0f);
    std::vector<float> pixRB(totalPx, 0.0f);
    std::vector<float> blurH(totalPx, 0.0f), blurHV(totalPx, 0.0f);
    std::vector<float> blurRBH(totalPx, 0.0f), blurRB(totalPx, 0.0f);
    for (size_t k = 0; k < totalPx; ++k) {
      pixLuma[k] = (0.299f * d[k * 4] + 0.587f * d[k * 4 + 1] + 0.114f * d[k * 4 + 2]) / 255.0f;
      pixRB[k]   = static_cast<float>(d[k * 4]) - static_cast<float>(d[k * 4 + 2]);
    }
    for (uint32_t py = 0; py < h; ++py) {
      const size_t row = static_cast<size_t>(py) * w;
      for (uint32_t px = 0; px < w; ++px) {
        float acc = 0.0f, accRB = 0.0f; int cnt = 0;
        for (int dx = -4; dx <= 4; ++dx) {
          const int sx = static_cast<int>(px) + dx;
          if (sx >= 0 && sx < static_cast<int>(w)) {
            acc += pixLuma[row + sx];
            accRB += pixRB[row + sx];
            ++cnt;
          }
        }
        const float inv = 1.0f / static_cast<float>(std::max(1, cnt));
        blurH[row + px] = acc * inv;
        blurRBH[row + px] = accRB * inv;
      }
    }
    for (uint32_t py = 0; py < h; ++py) {
      for (uint32_t px = 0; px < w; ++px) {
        float acc = 0.0f, accRB = 0.0f; int cnt = 0;
        for (int dy = -4; dy <= 4; ++dy) {
          const int sy = static_cast<int>(py) + dy;
          if (sy >= 0 && sy < static_cast<int>(h)) {
            acc += blurH[static_cast<size_t>(sy) * w + px];
            accRB += blurRBH[static_cast<size_t>(sy) * w + px];
            ++cnt;
          }
        }
        const float inv = 1.0f / static_cast<float>(std::max(1, cnt));
        blurHV[static_cast<size_t>(py) * w + px] = acc * inv;
        blurRB[static_cast<size_t>(py) * w + px] = accRB * inv;
      }
    }

    auto smoothstepF = [](float edge0, float edge1, float x) -> float {
      const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
      return t * t * (3.0f - 2.0f * t);
    };

    for (uint32_t py = 0; py < h; ++py) {
      const float v = (static_cast<float>(py) + 0.5f) / static_cast<float>(h);
      for (uint32_t px = 0; px < w; ++px) {
        const float u = (static_cast<float>(px) + 0.5f) / static_cast<float>(w);
        const size_t pi = static_cast<size_t>(py) * w + px;
        const size_t i = pi * 4u;

        const float r = d[i], g = d[i + 1], b = d[i + 2];
        const float maxC = std::max({r, g, b});
        const float minC = std::min({r, g, b});
        const float sat = (maxC > 1.0f) ? ((maxC - minC) / maxC) : 0.0f;
        const float lum = pixLuma[pi];
        const float localDiff = lum - blurHV[pi];
        const uint8_t tag = static_cast<uint8_t>(uvTag[pi] & 0x7Fu);
        const float vx = uvPosX[pi];
        const float vy = uvPosY[pi];

        float nx = 0.0f, ny = 0.0f;
        if (!origNorm.empty()) {
          nx = (static_cast<float>(origNorm[i + 0]) / 127.5f - 1.0f) * 1.45f;
          ny = (static_cast<float>(origNorm[i + 1]) / 127.5f - 1.0f) * 1.45f;
        }
        const float bakedSlope = std::min(1.0f, std::sqrt(nx * nx + ny * ny));
        auto clamp255f = [](float val) -> float { return std::clamp(std::round(val), 0.0f, 255.0f); };

        float outR = r, outG = g, outB = b;
        int aoB = clampByte(255.0f * std::clamp(0.92f + localDiff * 3.2f - bakedSlope * 0.16f, 0.34f, 1.0f));
        int roughB = 185;
        int metalB = 0;

        // Sample photogrammetry fabric weave helper
        auto sampleFabricWeave = [&](const ClothPack& cp, float tileScale, float nAmp, float& outWeaveContrast, int& outRough, float& outPackAo) {
          outWeaveContrast = 0.0f;
          outRough = 172;
          outPackAo = 1.0f;
          if (cp.valid) {
            const uint32_t sz = ClothPack::kSize;
            const uint32_t tx = static_cast<uint32_t>(std::floor(u * tileScale * sz)) % sz;
            const uint32_t ty = static_cast<uint32_t>(std::floor(v * tileScale * sz)) % sz;
            const size_t ti = (static_cast<size_t>(ty) * sz + tx) * 4u;
            const float cl = (cp.color[ti] + cp.color[ti + 1] + cp.color[ti + 2]) / (3.0f * 255.0f);
            outWeaveContrast = (cl - cp.meanLuma) * 0.95f;
            outRough = std::clamp(static_cast<int>(std::lround(145.0f + (cp.rough[ti] / 255.0f) * 65.0f)), 135, 222);
            nx += (static_cast<float>(cp.normal[ti]) / 127.5f - 1.0f) * nAmp;
            ny += (static_cast<float>(cp.normal[ti + 1]) / 127.5f - 1.0f) * nAmp;
            if (!cp.ao.empty()) outPackAo = 0.78f + 0.22f * (cp.ao[ti] / 255.0f);
          }
        };

        // Diagonal selvedge denim twill weave helper
        auto applyDenimTwill = [&](const RgbByte& targetRgb, float baseMeanLum, float cuffBoost) {
          const float diag = std::sin((u * 290.0f + v * 290.0f) * 3.14159265f);
          const float slub = std::sin(v * 520.0f) * 0.04f;
          nx += diag * 0.34f;
          ny += diag * 0.34f;
          const float sh = std::clamp((lum / std::max(0.16f, baseMeanLum)) * 0.92f + localDiff * 2.2f + diag * 0.07f + slub, 0.38f, 1.42f);
          const float cMix = std::clamp(cuffBoost, 0.0f, 0.55f);
          outR = clamp255f((targetRgb.r * (1.0f - cMix) + 210.0f * cMix) * sh);
          outG = clamp255f((targetRgb.g * (1.0f - cMix) + 216.0f * cMix) * sh);
          outB = clamp255f((targetRgb.b * (1.0f - cMix) + 226.0f * cMix) * sh);
          roughB = 204;
        };

        const float islandRB = blurRB[pi];
        // Bare hands on non-gloved civilians: require actual warm skin UV island (never dark jacket sleeve cuffs!)
        const bool inBizHandBox = (archetype == CivilianArchetypeKind::CorporateExec) &&
                                  (v >= 0.808f) && (u <= 0.242f || u >= 0.758f) && (r > 62.0f) && (r - g >= 4.0f) && (r - b >= 8.0f);
        const bool isBareHand = (archetype != CivilianArchetypeKind::FireRescue) &&
                                (inBizHandBox || (tag == 2u && lum > 0.24f && r >= g * 0.96f && r > b + 7.0f));
        const bool isNeckSkin = (vy > 1.44f && r > g * 1.08f && g > b * 1.06f && sat > 0.16f && archetype != CivilianArchetypeKind::FireRescue);

        if (isBareHand || isNeckSkin) {
          recolorSkin(r, g, b, outR, outG, outB);
          roughB = 188;
        } else if (archetype == CivilianArchetypeKind::CoastalAthlete) {
          // sports.glb: Clothed Coastal Jogger (variants 1..3) vs Del Sol Beach Swimmer (variant 0)
          float skinR = r, skinG = g, skinB = b;
          recolorSkin(r, g, b, skinR, skinG, skinB);
          outR = skinR; outG = skinG; outB = skinB;
          roughB = 184;

          const bool isShorts = (vy >= 0.60f && vy <= 0.99f) && ((lum < 0.36f) || (b > r + 16.0f));
          if (isShorts) {
            const float stripeW = smoothstepF(0.136f, 0.148f, std::abs(vx));
            const float sh = std::clamp(0.68f + lum * 1.45f + localDiff * 2.0f, 0.44f, 1.28f);
            outR = clamp255f((pantsRgb.r * (1.0f - stripeW) + secRgb.r * stripeW) * sh);
            outG = clamp255f((pantsRgb.g * (1.0f - stripeW) + secRgb.g * stripeW) * sh);
            outB = clamp255f((pantsRgb.b * (1.0f - stripeW) + secRgb.b * stripeW) * sh);
            roughB = 168;
          } else if (vd.clothedTorso && vy >= 0.0f && vy < 0.125f) {
            // Smooth anti-aliased Running Sneaker (white EVA midsole + breathable mesh upper + clean ankle collar)
            const float shoeAlpha = 1.0f - smoothstepF(0.098f, 0.122f, vy);
            const float soleW = 1.0f - smoothstepF(0.028f, 0.042f, vy);
            const float meshDimple = std::sin(u * 420.0f) * std::sin(v * 420.0f);
            nx += meshDimple * 0.32f * shoeAlpha;
            ny += meshDimple * 0.32f * shoeAlpha;
            const float sh = std::clamp(0.72f + lum * 0.38f + meshDimple * 0.05f, 0.52f, 1.16f);
            const float sr = (shoeRgb.r * (1.0f - soleW) + 238.0f * soleW) * sh;
            const float sg = (shoeRgb.g * (1.0f - soleW) + 240.0f * soleW) * sh;
            const float sb = (shoeRgb.b * (1.0f - soleW) + 244.0f * soleW) * sh;
            outR = clamp255f(skinR * (1.0f - shoeAlpha) + sr * shoeAlpha);
            outG = clamp255f(skinG * (1.0f - shoeAlpha) + sg * shoeAlpha);
            outB = clamp255f(skinB * (1.0f - shoeAlpha) + sb * shoeAlpha);
            roughB = static_cast<int>(184.0f * (1.0f - shoeAlpha) + 188.0f * shoeAlpha);
            aoB = static_cast<int>(aoB * (1.0f - shoeAlpha) + (soleW > 0.5f ? 212.0f : 234.0f) * shoeAlpha);
            // Smooth anti-aliased athletic singlet on Spine..Spine2/Shoulder torso (zero jagged border noise!)
          } else if (vd.clothedTorso && (tag == 1u || tag == 5u) && vy >= 0.92f && vy <= 1.46f) {
            const float neckEll = std::sqrt((vx * vx) / (0.092f * 0.092f) + ((vy - 1.455f) * (vy - 1.455f)) / (0.140f * 0.140f));
            const float armSpan = 0.168f - 0.048f * std::clamp((vy - 1.15f) / 0.27f, 0.0f, 1.0f);
            const float inNeck  = smoothstepF(0.94f, 1.06f, neckEll);
            const float inArm   = 1.0f - smoothstepF(armSpan - 0.014f, armSpan + 0.008f, std::abs(vx));
            const float inHem   = smoothstepF(0.925f, 0.950f, vy) * (1.0f - smoothstepF(1.425f, 1.452f, vy));
            const float singW   = inNeck * inArm * inHem;
            if (singW > 0.01f) {
              const float trimNeck = (1.0f - smoothstepF(1.06f, 1.18f, neckEll)) * smoothstepF(0.94f, 1.03f, neckEll);
              const float trimArm  = smoothstepF(armSpan - 0.028f, armSpan - 0.014f, std::abs(vx)) * inArm;
              const float trimW    = std::clamp(std::max(trimNeck, trimArm), 0.0f, 1.0f);
              float wv = 0.0f, pAo = 1.0f; int cR = 178;
              sampleFabricWeave(shirtPack, 24.0f, 0.85f * singW, wv, cR, pAo);
              const float jersey = std::sin(u * 360.0f) * std::cos(v * 360.0f) * 0.04f;
              const float sh = std::clamp(0.70f + lum * 0.42f + wv * 0.5f + jersey, 0.48f, 1.18f);
              const float cr = (primRgb.r * (1.0f - trimW) + secRgb.r * trimW) * sh;
              const float cg = (primRgb.g * (1.0f - trimW) + secRgb.g * trimW) * sh;
              const float cb = (primRgb.b * (1.0f - trimW) + secRgb.b * trimW) * sh;
              outR = clamp255f(skinR * (1.0f - singW) + cr * singW);
              outG = clamp255f(skinG * (1.0f - singW) + cg * singW);
              outB = clamp255f(skinB * (1.0f - singW) + cb * singW);
              roughB = 182;
            }
          }
        } else if (archetype == CivilianArchetypeKind::UrbanCasual) {
          // civilian.glb UV islands: warm terracotta sneakers (bottom), blue denim trousers (B > R),
          // warm brick collared shirt (R > B + 18), and neutral grey outer jacket/overshirt!
          const bool isShoeIsland  = (vy >= 0.0f && vy < 0.16f && islandRB > 12.0f);
          const bool isDenimIsland = !isShoeIsland && ((b > r + 7.0f) || (islandRB < -6.0f));
          const bool isShirtIsland = !isShoeIsland && !isDenimIsland && (islandRB > 16.0f || r > b + 20.0f);
          if (isShoeIsland) {
            const float sh = std::clamp(0.58f + lum * 1.15f + localDiff * 2.0f, 0.36f, 1.28f);
            outR = clamp255f(shoeRgb.r * sh);
            outG = clamp255f(shoeRgb.g * sh);
            outB = clamp255f(shoeRgb.b * sh);
            roughB = 148;
          } else if (isDenimIsland) {
            applyDenimTwill(pantsRgb, 0.34f, 0.0f);
          } else if (isShirtIsland) {
            float wv = 0.0f, pAo = 1.0f; int cR = 180;
            sampleFabricWeave(shirtPack, 22.0f, 0.85f, wv, cR, pAo);
            const float sh = std::clamp((lum / 0.42f) * 0.92f + wv + localDiff * 2.2f, 0.42f, 1.26f);
            outR = clamp255f(secRgb.r * sh);
            outG = clamp255f(secRgb.g * sh);
            outB = clamp255f(secRgb.b * sh);
            roughB = cR;
          } else {
            float wv = 0.0f, pAo = 1.0f; int cR = 166;
            sampleFabricWeave(fabricPack, 13.0f, 1.35f, wv, cR, pAo);
            const float sh = std::clamp((lum / 0.28f) * 0.88f + wv + localDiff * 3.4f, 0.40f, 1.32f);
            outR = clamp255f(primRgb.r * sh);
            outG = clamp255f(primRgb.g * sh);
            outB = clamp255f(primRgb.b * sh);
            roughB = (std::string(vd.id) == "civ_obsidian_leather") ? 112 : cR;
            aoB = clampByte(aoB * pAo);
          }
        } else if (archetype == CivilianArchetypeKind::StreetFlannel) {
          // delivery.glb UV islands: matte black boots (lum < 0.18 at bottom), cool blue jeans (islandRB < 8),
          // and red/black woven plaid shirt (islandRB >= 8)! Zero waist/boot triangle bleed!
          const bool isFlannelIsland = (islandRB >= 8.0f) || (r > b + 28.0f);
          const bool isBootIsland    = !isFlannelIsland && (vy >= 0.0f && vy < 0.275f && lum < 0.20f && b < r + 10.0f);
          if (isBootIsland) {
            const float sh = std::clamp(0.55f + lum * 2.4f + localDiff * 2.4f, 0.34f, 1.32f);
            outR = clamp255f(shoeRgb.r * sh);
            outG = clamp255f(shoeRgb.g * sh);
            outB = clamp255f(shoeRgb.b * sh);
            roughB = 128;
          } else if (!isFlannelIsland) {
            const float rolledCuff = (vy >= 0.0f && vy < 0.355f && lum > 0.50f) ? 0.42f : 0.0f;
            applyDenimTwill(pantsRgb, 0.46f, rolledCuff);
          } else if (lum > 0.66f && sat < 0.20f) {
            // Crisp pearl shirt buttons & collar tee
            outR = 232.0f; outG = 232.0f; outB = 236.0f;
            roughB = 120;
          } else if (std::string(vd.id) == "courier_express") {
            // Westgate Express solid cotton courier uniform shirt with subtle collar/pocket piping
            float wv = 0.0f, pAo = 1.0f; int cR = 176;
            sampleFabricWeave(shirtPack, 20.0f, 0.95f, wv, cR, pAo);
            const float accent = smoothstepF(0.38f, 0.46f, lum) * 0.28f;
            const float sh = std::clamp(0.68f + (lum - 0.22f) * 0.95f + wv + localDiff * 2.4f, 0.44f, 1.24f);
            outR = clamp255f((primRgb.r * (1.0f - accent) + secRgb.r * accent) * sh);
            outG = clamp255f((primRgb.g * (1.0f - accent) + secRgb.g * accent) * sh);
            outB = clamp255f((primRgb.b * (1.0f - accent) + secRgb.b * accent) * sh);
            roughB = cR;
          } else {
            // Authentic woven lumberjack plaid: dark check grid lines (lum < 0.14), secondary cross-band (0.14..0.24), rich primary squares (> 0.24)
            float wv = 0.0f, pAo = 1.0f; int cR = 178;
            sampleFabricWeave(fabricPack, 14.0f, 1.25f, wv, cR, pAo);
            const float darkLine = smoothstepF(0.06f, 0.17f, lum);
            const float mainSq   = smoothstepF(0.19f, 0.31f, lum);
            const float crossBand = darkLine * (1.0f - mainSq);
            const float baseR = primRgb.r * (0.22f * (1.0f - darkLine) + mainSq) + (0.52f * primRgb.r + 0.48f * secRgb.r) * crossBand;
            const float baseG = primRgb.g * (0.22f * (1.0f - darkLine) + mainSq) + (0.52f * primRgb.g + 0.48f * secRgb.g) * crossBand;
            const float baseB = primRgb.b * (0.22f * (1.0f - darkLine) + mainSq) + (0.52f * primRgb.b + 0.48f * secRgb.b) * crossBand;
            const float sh = std::clamp(0.86f + wv + localDiff * 2.4f, 0.52f, 1.28f);
            outR = clamp255f(baseR * sh);
            outG = clamp255f(baseG * sh);
            outB = clamp255f(baseB * sh);
            roughB = cR;
          }
        } else if (archetype == CivilianArchetypeKind::CorporateExec) {
          // business.glb: Bare-hand corporate suits (Oxford shoes, silk tie, crisp poplin shirt, herringbone suit)
          const bool isShoe  = (tag == 3u) && (vy >= 0.0f && vy < 0.135f);
          const bool isTie   = !isShoe && (v >= 0.825f) && (u >= 0.34f && u <= 0.66f) && (r > g + 14.0f) && (r > b + 12.0f);
          const bool isShirt = !isShoe && !isTie && (lum >= 0.36f) && ((maxC - minC) <= 34.0f);
          if (isShoe) {
            const float sh = std::clamp(0.58f + (lum - 0.08f) * 3.2f + localDiff * 2.4f, 0.40f, 1.32f);
            outR = clamp255f(shoeRgb.r * sh + 5.0f);
            outG = clamp255f(shoeRgb.g * sh + 5.0f);
            outB = clamp255f(shoeRgb.b * sh + 6.0f);
            roughB = 72;
          } else if (isTie) {
            const float silk = std::sin((u * 380.0f + v * 380.0f) * 3.14159f) * 0.07f;
            const float sh = std::clamp(0.55f + lum * 1.25f + silk, 0.38f, 1.28f);
            outR = clamp255f(pantsRgb.r * sh);
            outG = clamp255f(pantsRgb.g * sh);
            outB = clamp255f(pantsRgb.b * sh);
            roughB = 104;
          } else if (isShirt) {
            const float sh = std::clamp(0.74f + (lum - 0.55f) * 0.90f + localDiff * 1.8f, 0.54f, 1.10f);
            outR = clamp255f(secRgb.r * sh);
            outG = clamp255f(secRgb.g * sh);
            outB = clamp255f(secRgb.b * sh);
            roughB = 184;
          } else {
            float wv = 0.0f, pAo = 1.0f; int cR = 158;
            sampleFabricWeave(fabricPack, 12.0f, 1.40f, wv, cR, pAo);
            const float sh = std::clamp(0.76f + (lum - 0.085f) * 2.8f + wv + localDiff * 3.6f, 0.44f, 1.30f);
            outR = clamp255f(primRgb.r * sh);
            outG = clamp255f(primRgb.g * sh);
            outB = clamp255f(primRgb.b * sh);
            roughB = cR;
            aoB = clampByte(aoB * pAo);
          }
        } else if (archetype == CivilianArchetypeKind::HarborTrades) {
          // construction.glb: Work boots + Oiled leather toolbelt + Denim + Plaid workshirt
          const bool isToolBelt = (islandRB > 20.0f && r > g && g > b + 14.0f);
          const bool isBoot     = !isToolBelt && (vy >= 0.0f && vy < 0.145f && lum < 0.22f);
          const bool isJeans    = !isToolBelt && !isBoot && (vy >= 0.0f && vy < 0.90f && b >= r - 4.0f);
          if (isBoot) {
            const float sh = std::clamp(0.55f + lum * 2.0f, 0.36f, 1.24f);
            outR = clamp255f(shoeRgb.r * sh);
            outG = clamp255f(shoeRgb.g * sh);
            outB = clamp255f(shoeRgb.b * sh);
            roughB = 142;
          } else if (isToolBelt) {
            roughB = 136;
          } else if (isJeans) {
            applyDenimTwill(pantsRgb, 0.42f, 0.0f);
          } else {
            float wv = 0.0f, pAo = 1.0f; int cR = 178;
            sampleFabricWeave(fabricPack, 14.0f, 1.20f, wv, cR, pAo);
            const float checkT = std::clamp((lum - 0.25f) / 0.42f, 0.0f, 1.0f);
            const float sh = std::clamp(0.65f + lum * 0.85f + wv + localDiff * 2.2f, 0.40f, 1.25f);
            outR = clamp255f((primRgb.r * (1.0f - checkT * 0.45f) + secRgb.r * (checkT * 0.45f)) * sh);
            outG = clamp255f((primRgb.g * (1.0f - checkT * 0.45f) + secRgb.g * (checkT * 0.45f)) * sh);
            outB = clamp255f((primRgb.b * (1.0f - checkT * 0.45f) + secRgb.b * (checkT * 0.45f)) * sh);
            roughB = cR;
          }
        } else if (archetype == CivilianArchetypeKind::FireRescue) {
          // firefighter.glb: Smooth blend between high-vis lime/silver reflective tape & Nomex turnout coat!
          const float limeTape   = smoothstepF(18.0f, 38.0f, std::min(r - b, g - b));
          const float silverTape = smoothstepF(0.42f, 0.62f, lum);
          const float reflW      = std::max(limeTape, silverTape);
          float wv = 0.0f, pAo = 1.0f; int cR = 188;
          sampleFabricWeave(fabricPack, 14.0f, 1.25f * (1.0f - reflW), wv, cR, pAo);
          const float sh = std::clamp(0.75f + lum * 1.45f + wv + localDiff * 2.6f, 0.42f, 1.30f);
          const float coatR = clamp255f(primRgb.r * sh);
          const float coatG = clamp255f(primRgb.g * sh);
          const float coatB = clamp255f(primRgb.b * sh);
          outR = clamp255f(coatR * (1.0f - reflW) + r * reflW);
          outG = clamp255f(coatG * (1.0f - reflW) + g * reflW);
          outB = clamp255f(coatB * (1.0f - reflW) + b * reflW);
          roughB = static_cast<int>(cR * (1.0f - reflW) + 74.0f * reflW);
          metalB = static_cast<int>(64.0f * reflW);
        }

        d[i + 0] = static_cast<uint8_t>(outR);
        d[i + 1] = static_cast<uint8_t>(outG);
        d[i + 2] = static_cast<uint8_t>(outB);

        ormTex.rgba8[i + 0] = static_cast<uint8_t>(aoB);
        ormTex.rgba8[i + 1] = static_cast<uint8_t>(roughB);
        ormTex.rgba8[i + 2] = static_cast<uint8_t>(metalB);
        ormTex.rgba8[i + 3] = 255u;

        const float nInv = 1.0f / std::sqrt(nx * nx + ny * ny + 1.0f);
        normTex.rgba8[i + 0] = static_cast<uint8_t>(clampByte((nx * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 1] = static_cast<uint8_t>(clampByte((ny * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 2] = static_cast<uint8_t>(clampByte((1.0f * nInv * 0.5f + 0.5f) * 255.0f));
        normTex.rgba8[i + 3] = 255u;
      }
    }

    outModel.textures[mat.baseColorTexIndex].width = w;
    outModel.textures[mat.baseColorTexIndex].height = h;
    outModel.textures[mat.baseColorTexIndex].rgba8 = std::move(d);

    if (mat.normalTexIndex >= 0 && static_cast<size_t>(mat.normalTexIndex) < outModel.textures.size()) {
      outModel.textures[mat.normalTexIndex] = std::move(normTex);
    } else {
      mat.normalTexIndex = static_cast<int32_t>(outModel.textures.size());
      outModel.textures.push_back(std::move(normTex));
    }

    mat.metallicRoughnessTexIndex = static_cast<int32_t>(outModel.textures.size());
    outModel.textures.push_back(std::move(ormTex));
    mat.baseColor = glm::vec4(1.0f);
    mat.metallic = 0.0f;
    mat.roughness = 1.0f;
  }

  // Downscale any untouched auxiliary textures (opacity, tools, etc.) > 512x512 so VRAM & preview streaming stay crisp & fast
  for (auto& td : outModel.textures) {
    if (td.width > kCivTexSz || td.height > kCivTexSz) {
      const uint32_t nw = std::min<uint32_t>(kCivTexSz, td.width);
      const uint32_t nh = std::min<uint32_t>(kCivTexSz, td.height);
      std::vector<uint8_t> smallRgba;
      resizeRgbaBilinear(td.rgba8.data(), td.width, td.height, nw, nh, smallRgba);
      td.width = nw;
      td.height = nh;
      td.rgba8 = std::move(smallRgba);
    }
  }
}

} // namespace westgate
