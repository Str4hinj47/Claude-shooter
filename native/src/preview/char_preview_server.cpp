#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include "westgate/CharacterAnimator.hpp"
#include "westgate/CharacterTailor.hpp"
#include "westgate/GameSession.hpp"
#include "westgate/GltfAssetLoader.hpp"
#include "westgate/WeaponSystem3D.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using namespace westgate;

struct ByteBuffer {
  std::vector<uint8_t> data;

  void writeU32(uint32_t v) {
    const uint8_t b[4] = {
      static_cast<uint8_t>(v & 0xFFu),
      static_cast<uint8_t>((v >> 8) & 0xFFu),
      static_cast<uint8_t>((v >> 16) & 0xFFu),
      static_cast<uint8_t>((v >> 24) & 0xFFu),
    };
    data.insert(data.end(), b, b + 4);
  }
  void writeI32(int32_t v) { writeU32(static_cast<uint32_t>(v)); }
  void writeF32(float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    writeU32(bits);
  }
  void writeFloats(const float* ptr, size_t count) {
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(ptr);
    data.insert(data.end(), raw, raw + count * sizeof(float));
  }
  void writeBytesPadded4(const std::vector<uint8_t>& bytes) {
    writeU32(static_cast<uint32_t>(bytes.size()));
    data.insert(data.end(), bytes.begin(), bytes.end());
    const size_t pad = (4u - (bytes.size() % 4u)) % 4u;
    for (size_t i = 0; i < pad; ++i) data.push_back(0u);
  }
};

void pngWriteCallback(void* context, void* data, int size) {
  auto* out = static_cast<std::vector<uint8_t>*>(context);
  const auto* bytes = static_cast<const uint8_t*>(data);
  out->insert(out->end(), bytes, bytes + size);
}

std::vector<uint8_t> encodeRgbaToPng(uint32_t w, uint32_t h, const uint8_t* rgba) {
  std::vector<uint8_t> out;
  if (w == 0 || h == 0 || !rgba) {
    const uint8_t white[4] = {255, 255, 255, 255};
    stbi_write_png_to_func(pngWriteCallback, &out, 1, 1, 4, white, 4);
    return out;
  }
  uint32_t curW = w, curH = h;
  std::vector<uint8_t> cur(rgba, rgba + static_cast<size_t>(w) * h * 4u);
  while (curW > 1024u || curH > 1024u) {
    const uint32_t nw = std::max(1u, curW / 2u);
    const uint32_t nh = std::max(1u, curH / 2u);
    std::vector<uint8_t> nxt(static_cast<size_t>(nw) * nh * 4u);
    for (uint32_t y = 0; y < nh; ++y) {
      for (uint32_t x = 0; x < nw; ++x) {
        const uint32_t sx0 = std::min(curW - 1u, x * 2u);
        const uint32_t sx1 = std::min(curW - 1u, x * 2u + 1u);
        const uint32_t sy0 = std::min(curH - 1u, y * 2u);
        const uint32_t sy1 = std::min(curH - 1u, y * 2u + 1u);
        for (uint32_t c = 0; c < 4u; ++c) {
          const uint32_t sum =
            cur[(sy0 * curW + sx0) * 4u + c] +
            cur[(sy0 * curW + sx1) * 4u + c] +
            cur[(sy1 * curW + sx0) * 4u + c] +
            cur[(sy1 * curW + sx1) * 4u + c];
          nxt[(y * nw + x) * 4u + c] = static_cast<uint8_t>((sum + 2u) >> 2);
        }
      }
    }
    cur = std::move(nxt);
    curW = nw;
    curH = nh;
  }
  stbi_write_png_to_func(pngWriteCallback, &out, static_cast<int>(curW), static_cast<int>(curH), 4, cur.data(), static_cast<int>(curW * 4));
  return out;
}

void appendGltfPartToRigBuffer(const GltfModel& mdl, const glm::vec4& defaultTint, ByteBuffer& buf) {
  buf.writeF32(defaultTint.r);
  buf.writeF32(defaultTint.g);
  buf.writeF32(defaultTint.b);
  buf.writeF32(defaultTint.a);

  buf.writeU32(static_cast<uint32_t>(mdl.textures.size()));
  for (const auto& t : mdl.textures) {
    const auto png = encodeRgbaToPng(t.width, t.height, t.rgba8.empty() ? nullptr : t.rgba8.data());
    buf.writeBytesPadded4(png);
  }

  buf.writeU32(static_cast<uint32_t>(mdl.materials.size()));
  for (const auto& m : mdl.materials) {
    buf.writeF32(m.baseColor.r);
    buf.writeF32(m.baseColor.g);
    buf.writeF32(m.baseColor.b);
    buf.writeF32(m.baseColor.a);
    buf.writeF32(m.metallic);
    buf.writeF32(m.roughness);
    buf.writeF32(m.alphaCutoff);
    buf.writeU32(m.doubleSided ? 1u : 0u);
    buf.writeI32(m.baseColorTexIndex);
    buf.writeI32(m.normalTexIndex);
    buf.writeI32(m.metallicRoughnessTexIndex);
    buf.writeI32(m.emissiveTexIndex);
  }

  buf.writeU32(static_cast<uint32_t>(mdl.primitives.size()));
  for (const auto& p : mdl.primitives) {
    buf.writeI32(p.materialIndex);
    buf.writeU32(static_cast<uint32_t>(p.vertices.size()));
    buf.writeU32(static_cast<uint32_t>(p.indices.size()));
    for (const auto& v : p.vertices) {
      buf.writeF32(v.position.x); buf.writeF32(v.position.y); buf.writeF32(v.position.z);
      buf.writeF32(v.normal.x);   buf.writeF32(v.normal.y);   buf.writeF32(v.normal.z);
      buf.writeF32(v.uv.x);       buf.writeF32(v.uv.y);
      buf.writeF32(v.color.r);    buf.writeF32(v.color.g);    buf.writeF32(v.color.b);
      buf.writeU32(std::min<uint32_t>(v.joints.x, kMaxSkinBones - 1));
      buf.writeU32(std::min<uint32_t>(v.joints.y, kMaxSkinBones - 1));
      buf.writeU32(std::min<uint32_t>(v.joints.z, kMaxSkinBones - 1));
      buf.writeU32(std::min<uint32_t>(v.joints.w, kMaxSkinBones - 1));
      buf.writeF32(v.weights.x);  buf.writeF32(v.weights.y);  buf.writeF32(v.weights.z);  buf.writeF32(v.weights.w);
    }
    for (uint32_t idx : p.indices) {
      buf.writeU32(idx);
    }
  }
}

struct PreviewStudioAssets {
  std::filesystem::path repoRoot;
  std::filesystem::path uiHtmlPath;

  GltfModel bizBaseModel;
  GltfModel vossModel;
  GltfModel civBaseModel;
  GltfModel delBaseModel;
  GltfModel sptBaseModel;
  GltfModel conBaseModel;
  GltfModel firBaseModel;
  GltfModel bodyModel;
  GltfModel shortsModel;
  GltfModel hairModel;

  CharacterAnimator vossAnim;
  CharacterAnimator civAnim;
  CharacterAnimator delAnim;
  CharacterAnimator sptAnim;
  CharacterAnimator conAnim;
  CharacterAnimator firAnim;
  CharacterAnimator bodyAnim;
  CharacterAnimator shortsAnim;
  CharacterAnimator hairAnim;

  std::unordered_map<std::string, CharacterAnimator::SourceClip> clips;

  ByteBuffer cachedVossRigBin;
  ByteBuffer cachedBrawlerRigBin;
  ByteBuffer cachedWeaponsBin;

  mutable std::mutex suitCacheMutex;
  mutable std::unordered_map<std::string, ByteBuffer> cachedSuitTexBins;
  mutable std::unordered_map<std::string, ByteBuffer> cachedCivRigBins;

  bool init(const std::filesystem::path& root) {
    repoRoot = root;
    uiHtmlPath = repoRoot / "native" / "src" / "preview" / "char_preview_ui.html";
    const auto pub = repoRoot / "public";

    std::string err;
    if (!GltfAssetLoader::loadGlb((pub / "characters/business.glb").string(), bizBaseModel, true, &err)) {
      std::fprintf(stderr, "Failed loading business.glb: %s\n", err.c_str());
      return false;
    }
    for (size_t i = 0; i < bizBaseModel.animations.size(); ++i) {
      CharacterAnimator::SourceClip sc;
      const std::string& nm = bizBaseModel.animations[i].name;
      if (CharacterAnimator::buildSourceClip(nm, bizBaseModel, i, true, sc)) {
        clips[nm] = std::move(sc);
      }
    }

    // Apply all bespoke Julian Voss mesh & material upgrades (56-deg normal welding, shoulder weight smoothing,
    // skin/hair roughness & alpha cutout, CC0 woven wool suit, cotton shirt, silk tie, and matte leather gloves)
    CharacterTailor::polishBaseBusinessman(bizBaseModel);
    CharacterTailor::applyBusinessSuitTailoring(bizBaseModel, vossModel, pub, "noir");

    if (!GltfAssetLoader::loadGlb((pub / "characters/fighter/base_body.glb").string(), bodyModel, true, &err)) {
      std::fprintf(stderr, "Failed loading base_body.glb: %s\n", err.c_str());
      return false;
    }
    GltfAssetLoader::loadGlb((pub / "characters/fighter/clothing_shorts.glb").string(), shortsModel, true, &err);
    GltfAssetLoader::loadGlb((pub / "characters/fighter/hair_short02.glb").string(), hairModel, true, &err);

    struct CombatClipDef {
      const char* id;
      const char* file;
      bool loop;
      float tStart;
      float tEnd;
      bool pingPong;
    };
    const CombatClipDef combatDefs[] = {
      {"fight_idle", "animations/combat/fight_idle.glb", true,  0.00f, -1.00f, false},
      {"jab",        "animations/combat/jab.glb",        false, 0.22f,  1.05f, false},
      {"cross",      "animations/combat/cross.glb",      false, 0.65f,  1.55f, false},
      {"hook",       "animations/combat/hook.glb",       false, 0.72f,  1.72f, false},
      {"uppercut",   "animations/combat/uppercut.glb",   false, 0.16f,  0.96f, false},
      {"kick",       "animations/combat/kick.glb",       false, 0.22f,  1.28f, false},
      {"block",      "animations/combat/block.glb",      true,  0.44f,  0.86f, true},
      {"dodge",      "animations/combat/dodge.glb",      false, 0.04f,  0.78f, false},
      {"hit",        "animations/combat/hit.glb",        false, 0.05f,  0.78f, false},
      {"knockdown",  "animations/combat/knockdown.glb",  false, 0.05f,  2.15f, false},
    };
    for (const auto& def : combatDefs) {
      GltfModel am;
      if (GltfAssetLoader::loadGlb((pub / def.file).string(), am, false, nullptr)) {
        CharacterAnimator::SourceClip sc;
        if (CharacterAnimator::buildSourceClip(def.id, am, 0, def.loop, sc, def.tStart, def.tEnd, def.pingPong)) {
          clips[def.id] = std::move(sc);
        }
      }
    }

    vossAnim.initForTarget(vossModel);
    bodyAnim.initForTarget(bodyModel);
    if (!shortsModel.primitives.empty()) shortsAnim.initForTarget(shortsModel);
    if (!hairModel.primitives.empty()) hairAnim.initForTarget(hairModel);

    auto loadCivBase = [&](const char* rel, GltfModel& mdl, CharacterAnimator& anim) {
      if (GltfAssetLoader::loadGlb((pub / rel).string(), mdl, true, nullptr)) {
        CharacterTailor::polishCharacterModel(mdl);
        anim.initForTarget(mdl);
      }
    };
    loadCivBase("characters/civilian.glb", civBaseModel, civAnim);
    loadCivBase("characters/delivery.glb", delBaseModel, delAnim);
    loadCivBase("characters/sports.glb", sptBaseModel, sptAnim);
    loadCivBase("characters/construction.glb", conBaseModel, conAnim);
    loadCivBase("characters/firefighter.glb", firBaseModel, firAnim);

    // Pre-encode Julian Voss Rig ("RIG1")
    cachedVossRigBin.writeU32(0x52494731u);
    cachedVossRigBin.writeU32(1u);
    cachedVossRigBin.writeF32(3.14159265f); // Matches WorldRenderer.cpp Business/Protagonist modelYaw += PI
    appendGltfPartToRigBuffer(vossModel, glm::vec4(1.0f), cachedVossRigBin);

    // Pre-encode Iron Pit Brawler Rig ("RIG1")
    const uint32_t bParts = 1u + (!shortsModel.primitives.empty() ? 1u : 0u) + (!hairModel.primitives.empty() ? 1u : 0u);
    cachedBrawlerRigBin.writeU32(0x52494731u);
    cachedBrawlerRigBin.writeU32(bParts);
    cachedBrawlerRigBin.writeF32(0.0f);
    appendGltfPartToRigBuffer(bodyModel, glm::vec4(1.0f), cachedBrawlerRigBin);
    if (!shortsModel.primitives.empty()) appendGltfPartToRigBuffer(shortsModel, glm::vec4(0.84f, 0.22f, 0.22f, 1.0f), cachedBrawlerRigBin);
    if (!hairModel.primitives.empty()) appendGltfPartToRigBuffer(hairModel, glm::vec4(1.0f, 1.0f, 1.0f, 2.0f), cachedBrawlerRigBin);

    // Pre-encode all 30 3rd-person procedural 3D Weapon Meshes + 4 PBR texture sets ("WPN1")
    std::array<WeaponPbrTextureSet, kWeaponSurfaceMatCount> wepTex{};
    std::array<WeaponPartCpuMesh, kWeaponMeshPartCount> wepMeshes{};
    WeaponSystem3D::generateProceduralTextures(wepTex);
    WeaponSystem3D::generateAllPartMeshes(wepMeshes);

    cachedWeaponsBin.writeU32(0x57504E31u);
    cachedWeaponsBin.writeU32(static_cast<uint32_t>(kWeaponSurfaceMatCount));
    for (size_t si = 0; si < kWeaponSurfaceMatCount; ++si) {
      const auto& ts = wepTex[si];
      cachedWeaponsBin.writeBytesPadded4(encodeRgbaToPng(ts.width, ts.height, ts.albedoRgba.data()));
      cachedWeaponsBin.writeBytesPadded4(encodeRgbaToPng(ts.width, ts.height, ts.normalRgba.data()));
      cachedWeaponsBin.writeBytesPadded4(encodeRgbaToPng(ts.width, ts.height, ts.ormRgba.data()));
    }
    constexpr uint32_t kThirdPersonPartCount = 30u; // Parts 0..29 (exclude FPV arms)
    cachedWeaponsBin.writeU32(kThirdPersonPartCount);
    for (uint32_t pi = 0; pi < kThirdPersonPartCount; ++pi) {
      const auto& m = wepMeshes[pi];
      cachedWeaponsBin.writeU32(static_cast<uint32_t>(m.material));
      cachedWeaponsBin.writeU32(static_cast<uint32_t>(m.vertices.size()));
      cachedWeaponsBin.writeU32(static_cast<uint32_t>(m.indices.size()));
      cachedWeaponsBin.writeFloats(reinterpret_cast<const float*>(m.vertices.data()), m.vertices.size() * 13u);
      for (uint32_t idx : m.indices) cachedWeaponsBin.writeU32(idx);
    }

    // Warm default Noir suit packet
    getOrBuildSuitTexBin("noir");

    std::printf("[WestgateCharPreview] Ready: voss=%zu verts (business.glb tailored), brawler=%zu verts, clips=%zu, rigBin=%.1fKB, wepBin=%.1fKB\n",
                vossModel.totalVertices(), bodyModel.totalVertices(), clips.size(),
                cachedVossRigBin.data.size() / 1024.0, cachedWeaponsBin.data.size() / 1024.0);
    std::fflush(stdout);
    return true;
  }

  const ByteBuffer& getOrBuildSuitTexBin(const std::string& requestedId) const {
    const std::string presetId = CharacterTailor::findSuitPreset(requestedId).id;
    std::lock_guard<std::mutex> lock(suitCacheMutex);
    auto it = cachedSuitTexBins.find(presetId);
    if (it != cachedSuitTexBins.end()) return it->second;

    GltfModel tailored;
    CharacterTailor::applyBusinessSuitTailoring(bizBaseModel, tailored, repoRoot / "public", presetId);

    // Material 0 on business.glb is m005_body (suit, shirt, tie, gloves, shoes)
    uint32_t matIdx = 0u;
    for (size_t mi = 0; mi < tailored.materials.size(); ++mi) {
      if (tailored.materials[mi].name.find("body") != std::string::npos) {
        matIdx = static_cast<uint32_t>(mi);
        break;
      }
    }
    const auto& m = tailored.materials[matIdx];
    const auto encodeTexIdx = [&](int32_t ti) -> std::vector<uint8_t> {
      if (ti >= 0 && static_cast<size_t>(ti) < tailored.textures.size()) {
        const auto& td = tailored.textures[ti];
        return encodeRgbaToPng(td.width, td.height, td.rgba8.empty() ? nullptr : td.rgba8.data());
      }
      return encodeRgbaToPng(0, 0, nullptr);
    };

    ByteBuffer buf;
    buf.writeU32(0x53555431u); // "SUT1"
    buf.writeU32(matIdx);
    buf.writeBytesPadded4(encodeTexIdx(m.baseColorTexIndex));
    buf.writeBytesPadded4(encodeTexIdx(m.normalTexIndex));
    buf.writeBytesPadded4(encodeTexIdx(m.metallicRoughnessTexIndex));
    return cachedSuitTexBins.emplace(presetId, std::move(buf)).first->second;
  }

  const ByteBuffer& getOrBuildCivilianRigBin(const std::string& civId) const {
    std::lock_guard<std::mutex> lock(suitCacheMutex);
    auto it = cachedCivRigBins.find(civId);
    if (it != cachedCivRigBins.end()) return it->second;

    const auto& allVars = CharacterTailor::civilianVariants();
    const CivilianVariantDef* found = allVars.empty() ? nullptr : &allVars.front();
    for (const auto& v : allVars) {
      if (v.id == civId) { found = &v; break; }
    }
    if (!found) return cachedVossRigBin;

    const GltfModel* baseMdl = &civBaseModel;
    switch (found->archetype) {
      case CivilianArchetypeKind::UrbanCasual:   baseMdl = &civBaseModel; break;
      case CivilianArchetypeKind::StreetFlannel: baseMdl = &delBaseModel; break;
      case CivilianArchetypeKind::CorporateExec: baseMdl = &bizBaseModel; break;
      case CivilianArchetypeKind::CoastalAthlete:baseMdl = &sptBaseModel; break;
      case CivilianArchetypeKind::HarborTrades:  baseMdl = &conBaseModel; break;
      case CivilianArchetypeKind::FireRescue:    baseMdl = &firBaseModel; break;
    }
    if (baseMdl->primitives.empty()) return cachedVossRigBin;

    GltfModel tailored;
    CharacterTailor::applyCivilianTailoring(*baseMdl, tailored, repoRoot / "public", found->archetype, found->variantIdx);

    ByteBuffer buf;
    buf.writeU32(0x52494731u);
    buf.writeU32(1u);
    buf.writeF32(3.14159265f);
    appendGltfPartToRigBuffer(tailored, glm::vec4(1.0f), buf);
    return cachedCivRigBins.emplace(civId, std::move(buf)).first->second;
  }

  const CharacterAnimator& resolveSinglePartAnim(const std::string& rigStr) const {
    if (rigStr.rfind("civ:", 0) == 0) {
      const std::string civId = rigStr.substr(4);
      for (const auto& v : CharacterTailor::civilianVariants()) {
        if (v.id == civId) {
          switch (v.archetype) {
            case CivilianArchetypeKind::UrbanCasual:   return civAnim;
            case CivilianArchetypeKind::StreetFlannel: return delAnim;
            case CivilianArchetypeKind::CorporateExec: return vossAnim;
            case CivilianArchetypeKind::CoastalAthlete:return sptAnim;
            case CivilianArchetypeKind::HarborTrades:  return conAnim;
            case CivilianArchetypeKind::FireRescue:    return firAnim;
          }
        }
      }
      return civAnim;
    }
    return vossAnim;
  }

  ByteBuffer bakeAnimationPacket(const std::unordered_map<std::string, std::string>& q) const {
    const auto getStr = [&](const char* k, const char* def) -> std::string {
      auto it = q.find(k);
      return (it != q.end() && !it->second.empty()) ? it->second : std::string(def);
    };
    const auto getInt = [&](const char* k, int def) -> int {
      auto it = q.find(k);
      return (it != q.end() && !it->second.empty()) ? std::atoi(it->second.c_str()) : def;
    };

    const std::string rigStr = getStr("rig", "voss");
    const bool isVoss = (rigStr != "brawler");
    const CharacterAnimator& singleAnim = resolveSinglePartAnim(rigStr);
    const std::string reqAnim = getStr("anim", "Idle");
    const bool hasWeapon = (getInt("hasWeapon", 1) != 0);
    const int weaponSlot = std::clamp(getInt("weaponSlot", 2), 1, 6);
    const bool forceAim = (getInt("aim", 0) != 0);
    const int optic = std::clamp(getInt("optic", 1), 0, 4);
    const int muzzle = std::clamp(getInt("muzzle", 1), 0, 4);
    const int under = std::clamp(getInt("under", 1), 0, 3);
    const int mag = std::clamp(getInt("mag", 0), 0, 2);
    const int finish = std::clamp(getInt("finish", 0), 0, 7);

    std::string baseClipId = "Idle";
    bool isCqcStrike = false;
    bool loopFlag = true;
    float baseIdleWeight = 1.0f;
    float sprintLean = 0.0f;
    float crouchWeight = 0.0f;
    float airWeight = 0.0f;
    float phoneW = 0.0f, cupW = 0.0f, parcelW = 0.0f, talkW = 0.0f, cowerW = 0.0f;
    bool presetAim = forceAim;
    bool isFireLoop = false;
    bool isReloadLoop = false;

    if (reqAnim == "Idle" || reqAnim == "WeaponIdle") {
      baseClipId = "Idle"; baseIdleWeight = 1.0f;
    } else if (reqAnim == "Walk") {
      baseClipId = "Walk"; baseIdleWeight = 0.15f;
    } else if (reqAnim == "Run") {
      baseClipId = "Run"; baseIdleWeight = 0.10f; sprintLean = 0.92f;
    } else if (reqAnim == "CivPhone") {
      baseClipId = "Walk"; baseIdleWeight = 0.15f; phoneW = 1.0f;
    } else if (reqAnim == "CivCoffee") {
      baseClipId = "Walk"; baseIdleWeight = 0.15f; cupW = 0.92f;
    } else if (reqAnim == "CivParcel") {
      baseClipId = "Walk"; baseIdleWeight = 0.15f; parcelW = 0.96f;
    } else if (reqAnim == "CivTalk") {
      baseClipId = "Idle"; baseIdleWeight = 0.85f; talkW = 0.90f;
    } else if (reqAnim == "CivCower") {
      baseClipId = "Idle"; baseIdleWeight = 0.30f; cowerW = 1.0f;
    } else if (reqAnim == "CrouchIdle") {
      baseClipId = "Idle"; crouchWeight = 1.0f;
    } else if (reqAnim == "CrouchWalk") {
      baseClipId = "Walk"; baseIdleWeight = 0.15f; crouchWeight = 1.0f;
    } else if (reqAnim == "Airborne") {
      baseClipId = "Idle"; baseIdleWeight = 0.15f; airWeight = 1.0f;
    } else if (reqAnim == "AimStand") {
      baseClipId = "Idle"; baseIdleWeight = 0.35f; presetAim = true;
    } else if (reqAnim == "AimWalk") {
      baseClipId = "Walk"; baseIdleWeight = 0.15f; presetAim = true;
    } else if (reqAnim == "AimCrouch") {
      baseClipId = "Idle"; baseIdleWeight = 0.35f; presetAim = true; crouchWeight = 1.0f;
    } else if (reqAnim == "FireRecoil") {
      baseClipId = "Idle"; baseIdleWeight = 0.25f; presetAim = true; isFireLoop = true;
    } else if (reqAnim == "Reload") {
      baseClipId = "Idle"; baseIdleWeight = 0.35f; isReloadLoop = true;
    } else if (clips.count(reqAnim)) {
      baseClipId = reqAnim;
      loopFlag = clips.at(reqAnim).loop;
      isCqcStrike =
        (reqAnim == "jab" || reqAnim == "cross" || reqAnim == "hook" ||
         reqAnim == "uppercut" || reqAnim == "kick" || reqAnim == "dodge" ||
         reqAnim == "hit" || reqAnim == "knockdown");
      baseIdleWeight = (reqAnim == "fight_idle") ? 1.0f : 0.15f;
    }

    if (!clips.count(baseClipId) && !clips.empty()) {
      baseClipId = clips.begin()->first;
    }
    const auto& srcClip = clips.at(baseClipId);

    float durationSec = std::max(0.25f, srcClip.duration);
    if (baseClipId == "Idle" && durationSec > 4.0f) durationSec = 4.0f;
    if (isFireLoop) durationSec = 1.20f;
    if (isReloadLoop) durationSec = 1.85f;

    WeaponSlotState wState{};
    wState.isMelee = false;
    if (weaponSlot == 1)      wState.id = "pistol";
    else if (weaponSlot == 2) wState.id = "carbine";
    else if (weaponSlot == 3) wState.id = "smg";
    else if (weaponSlot == 4) wState.id = "shotgun";
    else if (weaponSlot == 5) wState.id = "dmr";
    else                      wState.id = "pistol";
    const bool twoHanded = (weaponSlot != 1 && weaponSlot != 6);

    wState.optic = static_cast<WeaponOpticKind>(optic);
    wState.muzzle = (weaponSlot == 6 && muzzle == 0)
      ? WeaponMuzzleKind::Suppressor
      : static_cast<WeaponMuzzleKind>(muzzle);
    wState.underbarrel = static_cast<WeaponUnderbarrelKind>(under);
    wState.mag = static_cast<WeaponMagKind>(mag);
    const auto fin = static_cast<WeaponFinishKind>(finish);
    wState.finish = fin;
    wState.bodyFinish = fin;
    wState.accentFinish = fin;
    wState.hardwareFinish = WeaponFinishKind::Obsidian;
    wState.surfaceSheen = 0.50f;
    wState.reticleColorIdx = 0;

    const auto weapMount = WeaponSystem3D::mountSpecForWeapon(wState.id);

    const uint32_t kFrames = std::clamp<uint32_t>(
      static_cast<uint32_t>(std::ceil(durationSec * 45.0f)),
      54u,
      160u
    );
    const uint32_t partMeshCount = isVoss
      ? 1u
      : (1u + (!shortsModel.primitives.empty() ? 1u : 0u) + (!hairModel.primitives.empty() ? 1u : 0u));

    ByteBuffer out;
    out.writeU32(0x414E4D31u); // "ANM1"
    out.writeU32(kFrames);
    out.writeF32(durationSec);
    out.writeU32(loopFlag ? 1u : 0u);
    out.writeU32(partMeshCount);
    out.writeU32(kMaxSkinBones);
    out.writeU32(6u); // 6 world-space bone markers

    std::array<glm::mat4, kMaxSkinBones> pal0{}, pal1{}, pal2{};
    std::vector<WeaponPartDrawInstance> wepParts;
    const char* markerNames[6] = {"Hips", "Spine2", "Head", "RightShoulder", "RightHand", "LeftHand"};

    for (uint32_t fi = 0; fi < kFrames; ++fi) {
      const float u01 = static_cast<float>(fi) / static_cast<float>(kFrames - 1u);
      const float tSec = u01 * durationSec;

      float recoil01 = 0.0f;
      if (isFireLoop) {
        const float cycle = std::fmod(u01 * 3.0f, 1.0f);
        recoil01 = std::exp(-cycle * 6.5f);
      }
      const float reload01 = isReloadLoop ? std::clamp(u01, 0.01f, 0.99f) : 0.0f;

      glm::vec3 localWeapPos{0.20f, 1.15f, -0.26f};
      glm::quat localWeapRot(1.0f, 0.0f, 0.0f, 0.0f);

      CharacterPoseOverlay ov{};
      ov.timeSec = tSec;
      ov.seed = 1.0f;
      ov.idleWeight = baseIdleWeight;
      ov.sprintLean = sprintLean;
      ov.weaponHoldWeight = (hasWeapon && !isCqcStrike) ? 1.0f : 0.0f;
      ov.twoHandedWeapon = twoHanded;
      ov.aimWeight = (hasWeapon && !isCqcStrike && presetAim) ? 1.0f : 0.0f;
      ov.recoilKick = hasWeapon ? recoil01 : 0.0f;
      ov.reloadProgress = hasWeapon ? reload01 : 0.0f;
      ov.fistWeight = (!hasWeapon && (baseClipId == "fight_idle" || isCqcStrike || baseClipId == "block")) ? 1.0f : 0.28f;
      ov.crouchWeight = crouchWeight;
      ov.airWeight = airWeight;
      ov.koProgress = (baseClipId == "knockdown") ? std::clamp(tSec / 0.55f, 0.0f, 1.0f) : 0.0f;
      ov.hasVerticalForegrip = (wState.underbarrel == WeaponUnderbarrelKind::VerticalGrip);
      ov.weaponId = wState.id;
      ov.weaponMagKind = static_cast<int>(wState.mag);
      ov.weaponForegripLocal = weapMount.underPos;
      ov.weaponMagLocal = weapMount.magPos;
      ov.outWeaponGripLocalPos = &localWeapPos;
      ov.outWeaponLocalRot = &localWeapRot;
      ov.phoneLookWeight = phoneW;
      ov.carryCupWeight = cupW;
      ov.carryParcelWeight = parcelW;
      ov.talkGestureWeight = talkW;
      ov.cowerWeight = cowerW;

      const float sampleT = (isFireLoop || isReloadLoop)
        ? std::fmod(tSec, std::max(0.01f, srcClip.duration))
        : std::min(tSec, srcClip.duration);

      const float modelYaw = isVoss ? 3.14159265f : 0.0f;
      const glm::quat charRot = glm::angleAxis(modelYaw, glm::vec3(0.0f, 1.0f, 0.0f));
      const glm::mat4 charWorld = glm::mat4_cast(charRot);

      if (isVoss) {
        singleAnim.evaluateClip(srcClip, sampleT, pal0, &ov);
        out.writeFloats(reinterpret_cast<const float*>(pal0.data()), kMaxSkinBones * 16u);

        for (int bi = 0; bi < 6; ++bi) {
          const glm::vec3 lp = singleAnim.animatedBonePos(markerNames[bi], pal0, {0.0f, 1.0f, 0.0f});
          const glm::vec3 wp = glm::vec3(charWorld * glm::vec4(lp, 1.0f));
          out.writeF32(wp.x); out.writeF32(wp.y); out.writeF32(wp.z);
        }
      } else {
        bodyAnim.evaluateClip(srcClip, sampleT, pal0, &ov);
        out.writeFloats(reinterpret_cast<const float*>(pal0.data()), kMaxSkinBones * 16u);
        ov.outWeaponGripLocalPos = nullptr;
        ov.outWeaponLocalRot = nullptr;
        if (!shortsModel.primitives.empty()) {
          shortsAnim.evaluateClip(srcClip, sampleT, pal1, &ov);
          out.writeFloats(reinterpret_cast<const float*>(pal1.data()), kMaxSkinBones * 16u);
        }
        if (!hairModel.primitives.empty()) {
          hairAnim.evaluateClip(srcClip, sampleT, pal2, &ov);
          out.writeFloats(reinterpret_cast<const float*>(pal2.data()), kMaxSkinBones * 16u);
        }

        for (int bi = 0; bi < 6; ++bi) {
          const glm::vec3 lp = bodyAnim.animatedBonePos(markerNames[bi], pal0, {0.0f, 1.0f, 0.0f});
          const glm::vec3 wp = glm::vec3(charWorld * glm::vec4(lp, 1.0f));
          out.writeF32(wp.x); out.writeF32(wp.y); out.writeF32(wp.z);
        }
      }

      wepParts.clear();
      if (hasWeapon && !isCqcStrike) {
        const glm::vec3 pHandWorld = glm::vec3(charWorld * glm::vec4(localWeapPos, 1.0f));
        const glm::quat wRot = glm::normalize(charRot * localWeapRot);
        WeaponSystem3D::appendAssembledWeapon(
          pHandWorld,
          wRot,
          wState,
          recoil01,
          reload01,
          1.0f,
          true,
          wepParts
        );
      }

      out.writeU32(static_cast<uint32_t>(wepParts.size()));
      for (const auto& wp : wepParts) {
        out.writeU32(static_cast<uint32_t>(wp.part));
        out.writeF32(wp.pos.x);   out.writeF32(wp.pos.y);   out.writeF32(wp.pos.z);
        out.writeF32(wp.rot.x);   out.writeF32(wp.rot.y);   out.writeF32(wp.rot.z);   out.writeF32(wp.rot.w);
        out.writeF32(wp.scale.x); out.writeF32(wp.scale.y); out.writeF32(wp.scale.z);
        out.writeF32(wp.color.r); out.writeF32(wp.color.g); out.writeF32(wp.color.b);
        out.writeF32(wp.emissive);
        out.writeF32(wp.roughness);
        out.writeF32(wp.metallic);
      }
    }

    return out;
  }
};

std::string urlDecode(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '+') out.push_back(' ');
    else if (s[i] == '%' && i + 2 < s.size()) {
      char hex[3] = {s[i + 1], s[i + 2], 0};
      out.push_back(static_cast<char>(std::strtol(hex, nullptr, 16)));
      i += 2;
    } else {
      out.push_back(s[i]);
    }
  }
  return out;
}

std::unordered_map<std::string, std::string> parseQuery(const std::string& q) {
  std::unordered_map<std::string, std::string> out;
  size_t pos = 0;
  while (pos < q.size()) {
    const size_t amp = q.find('&', pos);
    const std::string pair = q.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
    const size_t eq = pair.find('=');
    if (eq != std::string::npos) {
      out[urlDecode(pair.substr(0, eq))] = urlDecode(pair.substr(eq + 1));
    }
    if (amp == std::string::npos) break;
    pos = amp + 1;
  }
  return out;
}

void sendAll(int fd, const void* buf, size_t len) {
  const auto* p = static_cast<const uint8_t*>(buf);
  size_t sent = 0;
  while (sent < len) {
    const ssize_t n = ::send(fd, p + sent, len - sent, MSG_NOSIGNAL);
    if (n <= 0) break;
    sent += static_cast<size_t>(n);
  }
}

void sendResponse(int fd, int code, const char* status, const char* contentType, const void* body, size_t bodyLen) {
  char hdr[512];
  const int hdrLen = std::snprintf(
    hdr, sizeof(hdr),
    "HTTP/1.1 %d %s\r\n"
    "Content-Type: %s\r\n"
    "Content-Length: %zu\r\n"
    "Access-Control-Allow-Origin: *\r\n"
    "Cache-Control: no-store\r\n"
    "Connection: close\r\n\r\n",
    code, status, contentType, bodyLen
  );
  sendAll(fd, hdr, static_cast<size_t>(hdrLen));
  if (body && bodyLen > 0) {
    sendAll(fd, body, bodyLen);
  }
}

void handleClient(int clientFd, const PreviewStudioAssets* studio) {
  char reqBuf[8192];
  const ssize_t n = ::recv(clientFd, reqBuf, sizeof(reqBuf) - 1, 0);
  if (n <= 0) {
    ::close(clientFd);
    return;
  }
  reqBuf[n] = '\0';

  std::istringstream iss(reqBuf);
  std::string method, target;
  iss >> method >> target;

  std::string path = target;
  std::string query;
  const size_t qPos = target.find('?');
  if (qPos != std::string::npos) {
    path = target.substr(0, qPos);
    query = target.substr(qPos + 1);
  }

  if (path == "/" || path == "/index.html") {
    std::ifstream ifs(studio->uiHtmlPath, std::ios::binary);
    std::string html((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    sendResponse(clientFd, 200, "OK", "text/html; charset=utf-8", html.data(), html.size());
  } else if (path == "/api/rig.bin") {
    const auto q = parseQuery(query);
    const std::string rigVal = q.count("rig") ? q.at("rig") : "voss";
    if (rigVal == "brawler") {
      sendResponse(clientFd, 200, "OK", "application/octet-stream", studio->cachedBrawlerRigBin.data.data(), studio->cachedBrawlerRigBin.data.size());
    } else if (rigVal.rfind("civ:", 0) == 0) {
      const auto& bin = studio->getOrBuildCivilianRigBin(rigVal.substr(4));
      sendResponse(clientFd, 200, "OK", "application/octet-stream", bin.data.data(), bin.data.size());
    } else {
      sendResponse(clientFd, 200, "OK", "application/octet-stream", studio->cachedVossRigBin.data.data(), studio->cachedVossRigBin.data.size());
    }
  } else if (path == "/api/suit.bin") {
    const auto q = parseQuery(query);
    const std::string suitId = q.count("suit") ? q.at("suit") : "noir";
    const auto& bin = studio->getOrBuildSuitTexBin(suitId);
    sendResponse(clientFd, 200, "OK", "application/octet-stream", bin.data.data(), bin.data.size());
  } else if (path == "/api/weapons.bin") {
    const auto& bin = studio->cachedWeaponsBin;
    sendResponse(clientFd, 200, "OK", "application/octet-stream", bin.data.data(), bin.data.size());
  } else if (path == "/api/anim.bin") {
    const auto q = parseQuery(query);
    const ByteBuffer bin = studio->bakeAnimationPacket(q);
    sendResponse(clientFd, 200, "OK", "application/octet-stream", bin.data.data(), bin.data.size());
  } else if (path == "/api/diag") {
    const auto q = parseQuery(query);
    if (q.count("info")) {
      std::printf("[ClientDiag] %s\n", q.at("info").c_str());
      std::fflush(stdout);
    }
    const char* ok = "ok";
    sendResponse(clientFd, 200, "OK", "text/plain", ok, 2);
  } else {
    const char* msg = "Not Found";
    sendResponse(clientFd, 404, "Not Found", "text/plain", msg, std::strlen(msg));
  }

  ::close(clientFd);
}

} // namespace

int main(int argc, char** argv) {
  std::signal(SIGPIPE, SIG_IGN);

  int port = 8090;
  for (int i = 1; i + 1 < argc; ++i) {
    if (std::string(argv[i]) == "--port") port = std::atoi(argv[i + 1]);
  }

  std::filesystem::path repoRoot = std::filesystem::current_path();
#ifdef WESTGATE_SOURCE_ROOT
  if (!std::filesystem::exists(repoRoot / "public" / "characters" / "business.glb")) {
    repoRoot = WESTGATE_SOURCE_ROOT;
  }
#endif

  PreviewStudioAssets studio;
  if (!studio.init(repoRoot)) {
    return 1;
  }

  const int serverFd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (serverFd < 0) {
    std::perror("socket");
    return 1;
  }
  int opt = 1;
  ::setsockopt(serverFd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = INADDR_ANY; // 0.0.0.0 for Arena Live Preview proxy
  addr.sin_port = htons(static_cast<uint16_t>(port));

  if (::bind(serverFd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
    std::perror("bind");
    ::close(serverFd);
    return 1;
  }
  if (::listen(serverFd, 64) < 0) {
    std::perror("listen");
    ::close(serverFd);
    return 1;
  }

  std::printf("[WestgateCharPreview] Listening on http://0.0.0.0:%d/\n", port);
  std::fflush(stdout);

  while (true) {
    sockaddr_in clientAddr{};
    socklen_t clientLen = sizeof(clientAddr);
    const int clientFd = ::accept(serverFd, reinterpret_cast<sockaddr*>(&clientAddr), &clientLen);
    if (clientFd < 0) continue;
    std::thread(handleClient, clientFd, &studio).detach();
  }

  return 0;
}
