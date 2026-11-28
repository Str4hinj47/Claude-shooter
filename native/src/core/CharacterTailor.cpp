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
  static constexpr uint32_t kSize = 256;
  bool valid = false;
  std::vector<uint8_t> color;
  std::vector<uint8_t> rough;
  std::vector<uint8_t> normal;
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
    pack.valid = true;
  }
  return sCache.emplace(packId, std::move(pack)).first->second;
}

} // namespace

const std::vector<VossSuitPresetDef>& CharacterTailor::suitPresets() {
  static const std::vector<VossSuitPresetDef> kPresets = {
    {"noir",          "Signature Noir",       "Jet Black Suit · White Shirt · Crimson Tie",     "#16181e", "#f0f2f5", "#9c1922", "#17171b", "Black Calfskin Gloves",    "#131418"},
    {"charcoal",      "Continental Charcoal", "Charcoal Wool · Crisp White · Onyx Silk Tie",    "#313640", "#edf1f5", "#1a1d24", "#18191e", "Obsidian Leather Gloves",  "#14151a"},
    {"midnight_navy", "Savile Midnight",      "Midnight Navy · White Shirt · Silver Silk Tie",  "#1b2b47", "#f3f5f8", "#8c96a6", "#281b15", "Espresso Leather Gloves",  "#1c130f"},
    {"all_black",     "Shadow Tuxedo",        "Triple-Black Wool · Onyx Shirt · Satin Tie",     "#121318", "#1e2027", "#0e0f13", "#141519", "Matte Black Gloves",       "#101114"},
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

void CharacterTailor::polishBaseBusinessman(GltfModel& bizModel) {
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

    const uint32_t w = std::min<uint32_t>(512u, origAlb.width);
    const uint32_t h = std::min<uint32_t>(512u, origAlb.height);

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

    constexpr float kClothTile = 7.0f;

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
        const float luma = (0.299f * r + 0.587f * g + 0.114f * b) / 255.0f;
        const int chroma = std::max({r, g, b}) - std::min({r, g, b});

        int outR = r;
        int outG = g;
        int outB = b;
        int roughByte = 242; // ~0.95 ultra-matte tailored wool
        int nR = !origNorm.empty() ? origNorm[i + 0] : 128;
        int nG = !origNorm.empty() ? origNorm[i + 1] : 128;
        int nB = !origNorm.empty() ? origNorm[i + 2] : 255;

        const bool inHandBox = (v >= 0.808f) && (u <= 0.242f || u >= 0.758f);
        const bool isHandSkin = (partTag == 2u) || (inHandBox && (r > 62) && (r - g >= 4) && (r - b >= 8));
        const bool isShoe = (partTag == 3u);
        const bool isTie = !isHandSkin && !isShoe && (v >= 0.825f) && (u >= 0.34f && u <= 0.66f) && (r > g + 14) && (r > b + 12);
        const bool isShirt = !isHandSkin && !isShoe && !isTie && (luma >= 0.36f) && (chroma <= 32);
        const bool isButton = !isShirt && !isHandSkin && !isShoe && (luma > 0.22f) &&
          ((u >= 0.49f && u <= 0.525f && v >= 0.59f && v <= 0.75f) ||
           ((u <= 0.14f || u >= 0.86f) && v >= 0.72f && v <= 0.80f));

        if (isHandSkin) {
          // Matte kidskin leather assassin gloves preserving knuckle creases + wrist seam
          const float shade = std::clamp(0.68f + (luma - 0.45f) * 0.85f, 0.42f, 1.18f);
          const float hNoise = std::fmod(std::abs(std::sin(x * 12.9898f + y * 78.233f) * 43758.5453f), 1.0f);
          const float grain = (hNoise - 0.5f) * 0.08f;
          const float wristSeam = (v >= 0.820f && v <= 0.831f) ? 0.78f : 1.0f;
          const float mul = shade * (1.0f + grain) * wristSeam;
          outR = clampByte(gloveRgb.r * mul);
          outG = clampByte(gloveRgb.g * mul);
          outB = clampByte(gloveRgb.b * mul);
          roughByte = 178; // ~0.70 matte kidskin leather
        } else if (isTie) {
          const float tieShade = std::clamp(0.50f + (static_cast<float>(r) / 255.0f) * 0.85f, 0.36f, 1.20f);
          outR = clampByte(tieRgb.r * tieShade);
          outG = clampByte(tieRgb.g * tieShade);
          outB = clampByte(tieRgb.b * tieShade);
          roughByte = 185; // ~0.72 matte woven silk tie
        } else if (isShoe) {
          const float shoeShade = std::clamp(0.55f + (luma - 0.08f) * 3.2f, 0.42f, 1.28f);
          outR = clampByte(shoeRgb.r * shoeShade);
          outG = clampByte(shoeRgb.g * shoeShade);
          outB = clampByte(shoeRgb.b * shoeShade);
          roughByte = 132; // ~0.52 satin dress leather
        } else if (isShirt) {
          const float shirtShade = std::clamp(0.66f + (luma - 0.55f) * 0.90f, 0.52f, 1.10f);
          float weaveMul = 1.0f;
          int clothRough = 242;
          if (shirtPack.valid) {
            const uint32_t sz = ClothPack::kSize;
            const uint32_t tx = static_cast<uint32_t>(std::floor(u * kClothTile * sz)) % sz;
            const uint32_t ty = static_cast<uint32_t>(std::floor(v * kClothTile * sz)) % sz;
            const size_t ti = (static_cast<size_t>(ty) * sz + tx) * 4u;
            const float cl = (shirtPack.color[ti] + shirtPack.color[ti + 1] + shirtPack.color[ti + 2]) / (3.0f * 255.0f);
            weaveMul = std::clamp(0.86f + cl * 0.28f, 0.84f, 1.12f);
            clothRough = std::clamp(static_cast<int>(std::lround(234.0f + (shirtPack.rough[ti] / 255.0f) * 20.0f)), 234, 254);
            nR = std::clamp(static_cast<int>(std::lround(nR + (static_cast<int>(shirtPack.normal[ti]) - 128) * 0.45f)), 0, 255);
            nG = std::clamp(static_cast<int>(std::lround(nG + (static_cast<int>(shirtPack.normal[ti + 1]) - 128) * 0.45f)), 0, 255);
          }
          const float mul = shirtShade * weaveMul;
          outR = clampByte(shirtRgb.r * mul);
          outG = clampByte(shirtRgb.g * mul);
          outB = clampByte(shirtRgb.b * mul);
          roughByte = clothRough;
        } else if (isButton) {
          outR = 26;
          outG = 28;
          outB = 34;
          roughByte = 140;
        } else if (partTag == 1u || luma > 0.008f) {
          // Smooth Savile Row fold modulation: preserves lapel/pocket seam depth without black blotches on light suits
          const float suitShade = std::clamp(0.68f + (luma - 0.09f) * 2.8f, 0.56f, 1.16f);
          float weaveMul = (((x + y) & 1u) == 0u) ? 1.02f : 0.98f;
          int clothRough = 244;
          if (suitPack.valid) {
            const uint32_t sz = ClothPack::kSize;
            const uint32_t tx = static_cast<uint32_t>(std::floor(u * kClothTile * sz)) % sz;
            const uint32_t ty = static_cast<uint32_t>(std::floor(v * kClothTile * sz)) % sz;
            const size_t ti = (static_cast<size_t>(ty) * sz + tx) * 4u;
            const float cl = (suitPack.color[ti] + suitPack.color[ti + 1] + suitPack.color[ti + 2]) / (3.0f * 255.0f);
            weaveMul = std::clamp(0.84f + cl * 0.32f, 0.82f, 1.16f);
            clothRough = std::clamp(static_cast<int>(std::lround(238.0f + (suitPack.rough[ti] / 255.0f) * 16.0f)), 238, 254);
            nR = std::clamp(static_cast<int>(std::lround(nR + (static_cast<int>(suitPack.normal[ti]) - 128) * 0.55f)), 0, 255);
            nG = std::clamp(static_cast<int>(std::lround(nG + (static_cast<int>(suitPack.normal[ti + 1]) - 128) * 0.55f)), 0, 255);
          }
          const float mul = suitShade * weaveMul;
          outR = clampByte(suitRgb.r * mul);
          outG = clampByte(suitRgb.g * mul);
          outB = clampByte(suitRgb.b * mul);
          roughByte = clothRough;
        }

        d[i + 0] = static_cast<uint8_t>(outR);
        d[i + 1] = static_cast<uint8_t>(outG);
        d[i + 2] = static_cast<uint8_t>(outB);

        // glTF ORM convention: R = Ambient Occlusion, G = Roughness, B = Metallic
        ormTex.rgba8[i + 0] = 255u;
        ormTex.rgba8[i + 1] = static_cast<uint8_t>(roughByte);
        ormTex.rgba8[i + 2] = 0u;
        ormTex.rgba8[i + 3] = 255u;

        normTex.rgba8[i + 0] = static_cast<uint8_t>(nR);
        normTex.rgba8[i + 1] = static_cast<uint8_t>(nG);
        normTex.rgba8[i + 2] = static_cast<uint8_t>(nB);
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

} // namespace westgate
