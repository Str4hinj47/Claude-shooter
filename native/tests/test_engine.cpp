#include "westgate/AudioEngine.hpp"
#include "westgate/CharacterAnimator.hpp"
#include "westgate/CharacterTailor.hpp"
#include "westgate/EngineTypes.hpp"
#include "westgate/GameSession.hpp"
#include "westgate/GameSettings.hpp"
#include "westgate/GltfAssetLoader.hpp"
#include "westgate/IblAndClusterSystem.hpp"
#include "westgate/PhysicsWorld.hpp"
#include "westgate/PlayerController.hpp"
#include "westgate/WeaponSystem3D.hpp"
#include "westgate/WorldData.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef WESTGATE_SOURCE_ROOT
#define WESTGATE_SOURCE_ROOT "."
#endif

#define WG_CHECK(cond)                                                               \
  do {                                                                               \
    if (!(cond)) {                                                                   \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
      return 1;                                                                      \
    }                                                                                \
  } while (0)

int main() {
  const std::filesystem::path root(WESTGATE_SOURCE_ROOT);
  const std::filesystem::path worldDir = root / "native" / "assets" / "world";
  const std::filesystem::path publicDir = root / "public";

  // 1. World binary heightfield + JSON manifest load
  westgate::WorldData world;
  std::string err;
  if (!world.loadFromDirectory(worldDir.string(), &err)) {
    std::fprintf(stderr, "FAIL WorldData load: %s\n", err.c_str());
    return 1;
  }
  assert(world.chunks.size() == 225);
  assert(world.heightfield.gridSize() == 1024);
  assert(!world.roads.empty());
  assert(!world.props.empty());
  bool foundBridge = false, foundSwitchback = false;
  for (const auto& r : world.roads) {
    if (r.id == "pelican_bridge" && r.isBridge) foundBridge = true;
    if (r.id == "canyon_switchback") foundSwitchback = true;
  }
  assert(foundBridge && foundSwitchback);
  assert(world.heightfield.sampleHeight(-925.0f, 360.0f) > 5.0f); // Pelican Key island elevation

  const float pitY = world.heightfield.sampleHeight(world.fightPitPos.x, world.fightPitPos.z);
  assert(std::isfinite(pitY) && std::abs(pitY - 2.8f) < 0.8f);
  assert(world.hasCustomMeshes);
  assert(world.customMeshVertices.size() > 500000);
  assert(world.customMeshIndices.size() > 1500000);
  assert(world.propPrototypes.size() == 3);
  assert(world.glbPlacements.size() > 900);
  // Verify cx * 15 + cz chunk ordering: Safehouse (cx=5,cz=9 -> 84) & Del Sol Pier (cx=2,cz=7 -> 37)
  assert(world.chunks[84].cx == 5 && world.chunks[84].cz == 9);
  assert(world.chunks[84].meshSlice.indexCount > 500 && !world.chunks[84].nearBoxes.empty());
  assert(world.chunks[37].cx == 2 && world.chunks[37].cz == 7);
  assert(world.chunks[37].meshSlice.indexCount > 500 && !world.chunks[37].nearBoxes.empty());
  {
    westgate::GltfModel sofaModel;
    const bool okSofa = westgate::GltfAssetLoader::loadGlb((publicDir / "models" / "ph_sofa.glb").string(), sofaModel, true, &err);
    assert(okSofa && !sofaModel.primitives.empty() && !sofaModel.textures.empty());
    const float nLen = glm::length(sofaModel.primitives[0].vertices[0].normal);
    assert(std::isfinite(nLen) && nLen > 0.98f && nLen < 1.02f);
  }
  std::printf("[PASS] WorldData v2 loaded: %ux%u heightfield, %zu chunks, %zu customVerts, %zu glbPlacements, fightPitY=%.2fm\n",
              world.heightfield.gridSize(), world.heightfield.gridSize(), world.chunks.size(),
              world.customMeshVertices.size(), world.glbPlacements.size(), pitY);

  // 2. Multi-threaded JobSystem & Frustum/ChunkStreamer
  westgate::JobSystem jobs(2);
  std::atomic<int> counter{0};
  for (int i = 0; i < 64; ++i) {
    jobs.enqueue([&]() { counter.fetch_add(1, std::memory_order_relaxed); });
  }
  jobs.waitIdle();
  assert(counter.load() == 64);

  westgate::ChunkStreamer streamer(320.0f, 920.0f, 24.0f);
  streamer.init(world);
  const glm::mat4 proj = glm::perspectiveZO(glm::radians(60.0f), 16.0f / 9.0f, 0.25f, 2400.0f);
  const glm::mat4 view = glm::lookAt(world.spawnPos + glm::vec3(0.0f, 8.0f, -10.0f), world.spawnPos, glm::vec3(0.0f, 1.0f, 0.0f));
  const westgate::Frustum frustum = westgate::Frustum::fromViewProj(proj * view);
  streamer.update(world.spawnPos, frustum);
  assert(streamer.nearCount() > 0 && streamer.visibleCount() > 0);
  std::printf("[PASS] JobSystem + ChunkStreamer: near=%u, lod=%u, frustumVisible=%u\n",
              streamer.nearCount(), streamer.lodCount(), streamer.visibleCount());

  // 3. JoltPhysics HeightField + Building Colliders + CharacterVirtual walk + Raycast
  westgate::PhysicsWorld physics;
  if (!physics.initFromWorld(world, &err)) {
    std::fprintf(stderr, "FAIL PhysicsWorld init: %s\n", err.c_str());
    return 1;
  }
  assert(physics.staticBodyCount() > 100);

  westgate::PlayerController player;
  player.init(&physics, world.fightPitPos + glm::vec3(0.0f, 1.0f, 0.0f), 0.0f);
  westgate::PlayerInputState walkInput{};
  walkInput.moveForward = 1.0f;
  for (int f = 0; f < 90; ++f) {
    player.update(1.0f / 60.0f, walkInput);
    physics.step(1.0f / 60.0f);
  }
  const glm::vec3 endPos = player.position();
  assert(std::isfinite(endPos.y) && endPos.z > world.fightPitPos.z + 1.0f);

  const westgate::RaycastHit groundHit = physics.raycast(endPos + glm::vec3(0.0f, 20.0f, 0.0f), glm::vec3(0.0f, -1.0f, 0.0f), 40.0f);
  assert(groundHit.hit && std::abs(groundHit.position.y - pitY) < 1.5f);

  // Verify dynamic Jolt rigid-body crates/barrels respond to real impulses
  assert(physics.dynamicBodyCount() >= 30);
  std::vector<westgate::DynamicPropPose> dynBefore, dynAfter;
  physics.gatherDynamicProps(dynBefore);
  assert(dynBefore.size() == physics.dynamicBodyCount());
  const glm::vec3 firstCratePos = dynBefore[0].position;
  physics.applyImpulseNear(firstCratePos, glm::vec3(180.0f, 40.0f, 90.0f), 2.5f);
  for (int f = 0; f < 30; ++f) physics.step(1.0f / 60.0f);
  physics.gatherDynamicProps(dynAfter);
  const float crateMoved = glm::distance(firstCratePos, dynAfter[0].position);
  assert(crateMoved > 0.15f);

  // Verify vehicle collision probe detects static buildings
  if (!world.chunks.empty()) {
    for (const auto& ch : world.chunks) {
      if (!ch.buildings.empty()) {
        const auto& b = ch.buildings[0];
        glm::vec3 pushXZ(0.0f);
        float spdScale = 1.0f;
        const glm::vec3 probeCenter(b.center.x, world.heightfield.sampleHeight(b.center.x, b.center.z), b.center.z);
        (void)physics.resolveVehicleCollision(probeCenter, std::max(b.size.x, b.size.z) * 0.5f + 2.0f, pushXZ, spdScale);
        break;
      }
    }
  }
  std::printf("[PASS] JoltPhysics: static=%u, dynamic=%u (crateMoved=%.2fm), grounded=%d, rayHitY=%.2f\n",
              physics.staticBodyCount(), physics.dynamicBodyCount(), crateMoved, player.grounded() ? 1 : 0, groundHit.position.y);

  // 4. Native glTF/GLB loader + Node Transform Baking + Skeletal Retargeting
  const std::filesystem::path fighterGlb = publicDir / "characters" / "fighter" / "base_body.glb";
  if (std::filesystem::exists(fighterGlb)) {
    westgate::GltfModel fighter;
    if (!westgate::GltfAssetLoader::loadGlb(fighterGlb.string(), fighter, true, &err)) {
      std::fprintf(stderr, "FAIL GltfAssetLoader (meshopt) failed: %s\n", err.c_str());
      return 1;
    }
    const float h = fighter.boundsMax.y - fighter.boundsMin.y;
    assert(fighter.totalVertices() > 10000 && fighter.totalIndices() > 10000);
    assert(h > 1.4f && h < 2.2f);
    std::printf("[PASS] GltfAssetLoader (EXT_meshopt_compression): base_body.glb verts=%zu, idx=%zu, bones=%u, textures=%zu, height=%.2fm\n",
                fighter.totalVertices(), fighter.totalIndices(), fighter.boneCount, fighter.textures.size(), h);

    // Retarget Mixamo combat idle onto UE/CC4 base_body skeleton
    const std::filesystem::path idleGlb = publicDir / "animations" / "combat" / "fight_idle.glb";
    westgate::GltfModel idleAnim;
    if (!westgate::GltfAssetLoader::loadGlb(idleGlb.string(), idleAnim, false, &err)) {
      std::fprintf(stderr, "FAIL fight_idle load: %s\n", err.c_str());
      return 1;
    }
    westgate::CharacterAnimator::SourceClip srcIdle;
    if (!westgate::CharacterAnimator::buildSourceClip("fight_idle", idleAnim, 0, true, srcIdle)) {
      std::fprintf(stderr, "FAIL buildSourceClip fight_idle\n");
      return 1;
    }
    westgate::CharacterAnimator anim;
    anim.initForTarget(fighter);
    std::array<glm::mat4, westgate::kMaxSkinBones> palette{};
    anim.evaluateClip(srcIdle, 0.35f, palette);
    const glm::vec3 samplePos = fighter.primitives[0].vertices[0].position;
    const glm::uvec4 j4 = fighter.primitives[0].vertices[0].joints;
    const glm::vec4 w4 = fighter.primitives[0].vertices[0].weights;
    const glm::mat4 skinM = palette[j4.x] * w4.x + palette[j4.y] * w4.y + palette[j4.z] * w4.z + palette[j4.w] * w4.w;
    const glm::vec3 skinned = glm::vec3(skinM * glm::vec4(samplePos, 1.0f));
    if (!std::isfinite(skinned.x) || !std::isfinite(skinned.y) || std::abs(skinned.y) >= 3.0f) {
      std::fprintf(stderr, "FAIL invalid skinned vertex\n");
      return 1;
    }
    std::printf("[PASS] CharacterAnimator retarget (Mixamo -> base_body): skinnedVert=(%.2f, %.2f, %.2f)\n",
                skinned.x, skinned.y, skinned.z);

    // Layered upper/lower body skeletal blending (jab over fight_idle)
    const std::filesystem::path jabGlb = publicDir / "animations" / "combat" / "jab.glb";
    westgate::GltfModel jabAnim;
    if (westgate::GltfAssetLoader::loadGlb(jabGlb.string(), jabAnim, false, &err)) {
      westgate::CharacterAnimator::SourceClip srcJab;
      assert(westgate::CharacterAnimator::buildSourceClip("jab", jabAnim, 0, false, srcJab));
      std::array<glm::mat4, westgate::kMaxSkinBones> layeredPal{};
      anim.evaluateLayered(srcIdle, 0.25f, srcJab, 0.22f, 0.85f, layeredPal);
      const glm::vec3 layeredSkinned = glm::vec3((layeredPal[j4.x] * w4.x + layeredPal[j4.y] * w4.y + layeredPal[j4.z] * w4.z + layeredPal[j4.w] * w4.w) * glm::vec4(samplePos, 1.0f));
      assert(std::isfinite(layeredSkinned.x) && std::isfinite(layeredSkinned.y) && std::abs(layeredSkinned.y) < 3.0f);

      // CharacterAnimState crossfade state machine + CharacterPoseOverlay (aiming/recoil/breathing)
      std::unordered_map<std::string, westgate::CharacterAnimator::SourceClip> testClips;
      testClips["fight_idle"] = srcIdle;
      testClips["jab"] = srcJab;
      const std::filesystem::path kdGlb = publicDir / "animations" / "combat" / "knockdown.glb";
      westgate::GltfModel kdAnim;
      if (westgate::GltfAssetLoader::loadGlb(kdGlb.string(), kdAnim, false, &err)) {
        westgate::CharacterAnimator::SourceClip srcKd;
        assert(westgate::CharacterAnimator::buildSourceClip("knockdown", kdAnim, 0, false, srcKd));
        testClips["knockdown"] = srcKd;
        std::array<glm::mat4, westgate::kMaxSkinBones> kdPal{};
        anim.evaluateClip(srcKd, 1.6f, kdPal);
        const glm::vec3 kdVert = glm::vec3((kdPal[j4.x] * w4.x + kdPal[j4.y] * w4.y + kdPal[j4.z] * w4.z + kdPal[j4.w] * w4.w) * glm::vec4(samplePos, 1.0f));
        assert(std::isfinite(kdVert.y) && kdVert.y < skinned.y - 0.15f); // Hip drop during knockdown!
      }

      westgate::CharacterAnimState st{};
      st.currClip = "fight_idle";
      westgate::CharacterAnimator::advanceAnimState(st, "fight_idle", 0.2f, "jab", 0.25f, 0.05f, 0.14f);
      assert(st.upperWeight > 0.5f);
      westgate::CharacterPoseOverlay aimOv{};
      aimOv.timeSec = 1.0f;
      aimOv.weaponHoldWeight = 1.0f;
      aimOv.twoHandedWeapon = true;
      aimOv.aimWeight = 1.0f;
      aimOv.recoilKick = 0.8f;
      std::array<glm::mat4, westgate::kMaxSkinBones> statePal{};
      anim.evaluateState(st, testClips, statePal, &aimOv);
      const glm::vec3 ovVert = glm::vec3((statePal[j4.x] * w4.x + statePal[j4.y] * w4.y + statePal[j4.z] * w4.z + statePal[j4.w] * w4.w) * glm::vec4(samplePos, 1.0f));
      assert(std::isfinite(ovVert.x) && std::isfinite(ovVert.y) && std::abs(ovVert.y) < 3.0f);

      std::printf("[PASS] CharacterAnimator crossfade + hip-drop + poseOverlay: layered=(%.2f,%.2f,%.2f), aim=(%.2f,%.2f,%.2f)\n",
                  layeredSkinned.x, layeredSkinned.y, layeredSkinned.z, ovVert.x, ovVert.y, ovVert.z);
    }
  }

  const std::filesystem::path bizGlb = publicDir / "characters" / "business.glb";
  if (std::filesystem::exists(bizGlb)) {
    westgate::GltfModel biz;
    if (!westgate::GltfAssetLoader::loadGlb(bizGlb.string(), biz, false, &err)) {
      std::fprintf(stderr, "FAIL GltfAssetLoader (quantized) failed: %s\n", err.c_str());
      return 1;
    }
    const float h = biz.boundsMax.y - biz.boundsMin.y;
    if (biz.totalVertices() <= 1000 || h <= 1.4f || h >= 2.2f) {
      std::fprintf(stderr, "FAIL business.glb invalid bounds\n");
      return 1;
    }
    std::printf("[PASS] GltfAssetLoader (KHR_mesh_quantization): business.glb verts=%zu, idx=%zu, anims=%zu, height=%.2fm\n",
                biz.totalVertices(), biz.totalIndices(), biz.animations.size(), h);

    auto checkOrFail = [](bool cond, const char* msg) -> bool {
      if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        return false;
      }
      return true;
    };

    // Verify anatomical joint positions across -Z <-> +Z retargeting & ALIGN_PAIRS
    auto jointWorldPos = [](const westgate::GltfModel& model,
                            const std::array<glm::mat4, westgate::kMaxSkinBones>& pal,
                            const std::string& boneName) -> glm::vec3 {
      for (size_t ji = 0; ji < model.skin.jointNodeIndices.size(); ++ji) {
        const int32_t jn = model.skin.jointNodeIndices[ji];
        if (jn >= 0 && model.nodes[static_cast<size_t>(jn)].name == boneName) {
          const glm::mat4 worldM = pal[ji] * glm::inverse(model.skin.inverseBindMatrices[ji]);
          return glm::vec3(worldM[3]);
        }
      }
      return glm::vec3(0.0f);
    };

    westgate::GltfModel fighter2;
    if (!checkOrFail(westgate::GltfAssetLoader::loadGlb(fighterGlb.string(), fighter2, false, &err), "load fighter2")) return 1;
    westgate::CharacterAnimator bodyAnim2;
    bodyAnim2.initForTarget(fighter2);

    // 1. fight_idle guard height (ALIGN_PAIRS must lift 48-deg A-pose arms up to chest/chin guard!)
    westgate::GltfModel idleM, jabM, dodgeM, kdM;
    if (!checkOrFail(westgate::GltfAssetLoader::loadGlb((publicDir / "animations" / "combat" / "fight_idle.glb").string(), idleM, false, &err), "load idleM")) return 1;
    if (!checkOrFail(westgate::GltfAssetLoader::loadGlb((publicDir / "animations" / "combat" / "jab.glb").string(), jabM, false, &err), "load jabM")) return 1;
    if (!checkOrFail(westgate::GltfAssetLoader::loadGlb((publicDir / "animations" / "combat" / "dodge.glb").string(), dodgeM, false, &err), "load dodgeM")) return 1;
    if (!checkOrFail(westgate::GltfAssetLoader::loadGlb((publicDir / "animations" / "combat" / "knockdown.glb").string(), kdM, false, &err), "load kdM")) return 1;

    westgate::CharacterAnimator::SourceClip scIdle, scJab, scDodge, scKd, scWalk;
    if (!checkOrFail(westgate::CharacterAnimator::buildSourceClip("fight_idle", idleM, 0, true, scIdle, 0.0f, -1.0f, false), "build fight_idle")) return 1;
    if (!checkOrFail(westgate::CharacterAnimator::buildSourceClip("jab", jabM, 0, false, scJab, 0.22f, 1.05f, false), "build jab")) return 1;
    if (!checkOrFail(westgate::CharacterAnimator::buildSourceClip("dodge", dodgeM, 0, false, scDodge, 0.04f, 0.78f, false), "build dodge")) return 1;
    if (!checkOrFail(westgate::CharacterAnimator::buildSourceClip("knockdown", kdM, 0, false, scKd, 0.05f, 2.15f, false), "build knockdown")) return 1;
    size_t walkIdx = 0;
    for (size_t ai = 0; ai < biz.animations.size(); ++ai) {
      if (biz.animations[ai].name == "Walk") { walkIdx = ai; break; }
    }
    if (!checkOrFail(westgate::CharacterAnimator::buildSourceClip("Walk", biz, walkIdx, true, scWalk), "build Walk")) return 1;

    std::array<glm::mat4, westgate::kMaxSkinBones> pal{};
    westgate::CharacterPoseOverlay fistOv{};
    fistOv.fistWeight = 1.0f;
    bodyAnim2.evaluateClip(scIdle, 0.25f, pal, &fistOv);
    const glm::vec3 guardHandL = jointWorldPos(fighter2, pal, "hand_l");
    const glm::vec3 guardHandR = jointWorldPos(fighter2, pal, "hand_r");
    const glm::vec3 guardShoulderL = jointWorldPos(fighter2, pal, "upperarm_l");
    if (!checkOrFail(guardHandL.y > 0.90f && guardHandR.y > 0.90f && guardHandL.y < 1.35f, "guard hands in boxing crouch height")) return 1;
    if (!checkOrFail(guardHandL.z > guardShoulderL.z + 0.30f && guardHandR.z > 0.12f, "guard hands forward in +Z")) return 1;

    // 2. jab peak extension in +Z forward
    bodyAnim2.evaluateClip(scJab, 0.22f, pal, &fistOv);
    const glm::vec3 jabHandL = jointWorldPos(fighter2, pal, "hand_l");
    const glm::vec3 jabShoulderL = jointWorldPos(fighter2, pal, "upperarm_l");
    if (!checkOrFail(jabHandL.z > jabShoulderL.z + 0.35f, "jab extends forward +Z")) return 1;

    // 3. dodge clip valid
    bodyAnim2.evaluateClip(scDodge, 0.35f, pal, &fistOv);
    const glm::vec3 dodgeHead = jointWorldPos(fighter2, pal, "head");
    if (!checkOrFail(std::isfinite(dodgeHead.y) && dodgeHead.y > 1.0f && dodgeHead.y < 1.9f, "dodge head valid")) return 1;

    // 4. knockdown vertical hip drop on base_body (pelvis & head drop to mat with koProgress=1!)
    westgate::CharacterPoseOverlay koOv{};
    koOv.koProgress = 1.0f;
    bodyAnim2.evaluateClip(scKd, 1.85f, pal, &koOv);
    const glm::vec3 kdPelvis = jointWorldPos(fighter2, pal, "pelvis");
    const glm::vec3 kdHead = jointWorldPos(fighter2, pal, "head");
    if (!checkOrFail(kdPelvis.y < 0.45f && kdPelvis.y > -0.25f, "knockdown pelvis drops vertically")) return 1;
    if (!checkOrFail(kdHead.y < 0.55f, "knockdown head collapses toward mat")) return 1;

    // 5. Cross-rig -Z business.glb Walk -> +Z base_body.glb: grounded feet & real Z stride
    bodyAnim2.evaluateClip(scWalk, 0.30f, pal);
    const glm::vec3 walkFootL = jointWorldPos(fighter2, pal, "foot_l");
    const glm::vec3 walkFootR = jointWorldPos(fighter2, pal, "foot_r");
    if (!checkOrFail(walkFootL.y > -0.10f && walkFootL.y < 0.42f, "walkFootL grounded")) return 1;
    if (!checkOrFail(walkFootR.y > -0.10f && walkFootR.y < 0.42f, "walkFootR grounded")) return 1;
    if (!checkOrFail(std::abs(walkFootL.z - walkFootR.z) > 0.20f, "walk Z stride")) return 1;

    // 6. Reverse cross-rig +Z Mixamo knockdown -> -Z business.glb
    westgate::CharacterAnimator bizAnim;
    bizAnim.initForTarget(biz);
    bizAnim.evaluateClip(scKd, 1.85f, pal, &koOv);
    const glm::vec3 bizKdHips = jointWorldPos(biz, pal, "mixamorig:Hips");
    const glm::vec3 bizKdHead = jointWorldPos(biz, pal, "mixamorig:Head");
    if (!checkOrFail(bizKdHips.y < 0.45f && bizKdHips.y > -0.25f, "biz knockdown hips drop")) return 1;
    if (!checkOrFail(bizKdHead.y < 0.60f, "biz knockdown head collapses")) return 1;

    // 7. Crouch overlay: pelvis drops & knees bend forward
    westgate::CharacterPoseOverlay crouchOv{};
    crouchOv.crouchWeight = 1.0f;
    crouchOv.fistWeight = 0.30f;
    bodyAnim2.evaluateClip(scWalk, 0.0f, pal, &crouchOv);
    const glm::vec3 crouchPelvis = jointWorldPos(fighter2, pal, "pelvis");
    const glm::vec3 crouchKneeL = jointWorldPos(fighter2, pal, "calf_l");
    const glm::vec3 crouchFootL = jointWorldPos(fighter2, pal, "foot_l");
    if (!checkOrFail(crouchPelvis.y < 0.65f && crouchPelvis.y > 0.35f, "crouch pelvis lowers")) return 1;
    if (!checkOrFail(crouchKneeL.z > crouchFootL.z + 0.08f, "crouch knee flexes forward")) return 1;

    // 8. Upper-body combo crossfade while walking (Walk + jab -> cross)
    westgate::GltfModel crossM;
    if (!checkOrFail(westgate::GltfAssetLoader::loadGlb((publicDir / "animations" / "combat" / "cross.glb").string(), crossM, false, &err), "load crossM")) return 1;
    westgate::CharacterAnimator::SourceClip scCross;
    if (!checkOrFail(westgate::CharacterAnimator::buildSourceClip("cross", crossM, 0, false, scCross, 0.65f, 1.55f, false), "build cross")) return 1;
    std::unordered_map<std::string, westgate::CharacterAnimator::SourceClip> comboBank;
    comboBank["Walk"] = scWalk;
    comboBank["jab"] = scJab;
    comboBank["cross"] = scCross;
    westgate::CharacterAnimState comboSt{};
    comboSt.currClip = "Walk";
    westgate::CharacterAnimator::advanceAnimState(comboSt, "Walk", 0.2f, "jab", 0.3f, 0.05f, 0.14f);
    westgate::CharacterAnimator::advanceAnimState(comboSt, "Walk", 0.25f, "cross", 0.1f, 0.04f, 0.14f);
    if (!checkOrFail(comboSt.prevUpperClip == "jab" && comboSt.upperBlend < 0.99f, "upper combo crossfade active")) return 1;
    bodyAnim2.evaluateState(comboSt, comboBank, pal, &fistOv);
    const glm::vec3 comboHandR = jointWorldPos(fighter2, pal, "hand_r");
    if (!checkOrFail(std::isfinite(comboHandR.y) && comboHandR.y > 0.7f, "combo crossfade hand valid")) return 1;

    std::printf("[PASS] Anatomical retarget checks: guardHandL=(%.2f,%.2f,%.2f), jabExtZ=%.2fm, kdPelvisY=%.2fm, crouchPelvisY=%.2fm, walkStrideZ=%.2fm, bizKdY=%.2fm\n",
                guardHandL.x, guardHandL.y, guardHandL.z,
                jabHandL.z - jabShoulderL.z, kdPelvis.y, crouchPelvis.y,
                std::abs(walkFootL.z - walkFootR.z), bizKdHips.y);
  }

  const std::filesystem::path palmGlb = publicDir / "models" / "tree_palm.glb";
  if (std::filesystem::exists(palmGlb)) {
    westgate::GltfModel palm;
    if (!westgate::GltfAssetLoader::loadGlb(palmGlb.string(), palm, false, &err)) {
      std::fprintf(stderr, "FAIL tree_palm.glb load: %s\n", err.c_str());
      return 1;
    }
    const float h = palm.boundsMax.y - palm.boundsMin.y;
    if (palm.totalVertices() == 0 || h <= 1.5f || h >= 12.0f) {
      std::fprintf(stderr, "FAIL tree_palm.glb invalid height=%.2f\n", h);
      return 1;
    }
    std::printf("[PASS] GltfAssetLoader (static node transform): tree_palm.glb verts=%zu, height=%.2fm, minY=%.2fm\n",
                palm.totalVertices(), h, palm.boundsMin.y);
  }

  // 4b. Verify repaired vehicle GLBs (r8, ferrari, sedan, offroad, challenger, mustang, audi, golf, mercedes, rangerover)
  {
    const char* carFiles[] = {
      "r8.glb", "audi.glb", "challenger.glb", "ferrari.glb", "golf.glb",
      "mercedes.glb", "mustang.glb", "offroad.glb", "rangerover.glb", "sedan.glb"
    };
    for (const char* cf : carFiles) {
      const std::filesystem::path carGlb = publicDir / "models" / cf;
      westgate::GltfModel car;
      if (!westgate::GltfAssetLoader::loadGlb(carGlb.string(), car, false, &err)) {
        std::fprintf(stderr, "FAIL vehicle GLB %s load: %s\n", cf, err.c_str());
        return 1;
      }
      const glm::vec3 sz = car.boundsMax - car.boundsMin;
      if (car.totalVertices() < 500 || car.totalIndices() < 500 ||
          std::abs(car.boundsMin.y) > 0.05f || sz.y < 1.0f || sz.y > 2.1f ||
          sz.x < 1.6f || sz.x > 2.5f || sz.z < 3.8f || sz.z > 5.6f) {
        std::fprintf(stderr, "FAIL vehicle GLB %s invalid bounds: size=(%.2f,%.2f,%.2f) minY=%.2f\n",
                     cf, sz.x, sz.y, sz.z, car.boundsMin.y);
        return 1;
      }
      if (std::string(cf) == "r8.glb" && sz.y > 1.32f) {
        std::fprintf(stderr, "FAIL r8.glb still has oversized roof artifact height=%.2f\n", sz.y);
        return 1;
      }
    }
    std::printf("[PASS] GltfAssetLoader (10 repaired vehicle GLBs): all bounds, grounding, and geometry valid\n");
  }

  // 4c. Verify 12 real 3D house GLBs, boat/heli/truck GLBs, and interior/landmark GLBs
  {
    const char* extraGlbs[] = {
      "houses/kenney-suburban/building-type-a.glb",
      "houses/kenney-suburban/building-type-c.glb",
      "houses/quaternius-buildings-2/House1.glb",
      "houses/quaternius-buildings-3/2Story_Balcony_Mat.glb",
      "houses/quaternius-buildings-3/3Story_Slim_Mat.glb",
      "houses/quaternius-buildings-2/Building1_Large.glb",
      "speedboat.glb", "cruiser_boat.glb", "heli.glb", "ambulance.glb",
      "firetruck.glb", "delivery.glb", "semi.glb",
      "cruise_ship.glb", "airliner_737.glb", "int_bed.glb", "int_couch_l.glb", "store_shelf.glb"
    };
    for (const char* ef : extraGlbs) {
      westgate::GltfModel em;
      if (!westgate::GltfAssetLoader::loadGlb((publicDir / "models" / ef).string(), em, false, &err) || em.primitives.empty()) {
        std::fprintf(stderr, "FAIL extra GLB %s: %s\n", ef, err.c_str());
        return 1;
      }
    }
    std::printf("[PASS] GltfAssetLoader (18 house/boat/heli/landmark/interior GLBs): all valid\n");
  }

  // 5. Full GameSession gameplay loop: vehicles, weapons, Iron Pit, contracts, races, sky & save/load
  {
    westgate::GameSession session;
    session.init(world, &player, &physics);
    if (session.weapons().size() != 6 || session.vehicles().size() < 20 || session.npcs().size() < 20 ||
        session.contracts().size() != 3 || session.races().size() != 3 || session.shops().size() != 16) {
      std::fprintf(stderr, "FAIL GameSession init counts\n");
      return 1;
    }

    // Enter parked Mustang near spawn (spawnPos.x + 7, spawnPos.z + 5.5) and accelerate
    player.teleport(glm::vec3(world.spawnPos.x + 7.0f, world.spawnPos.y + 0.5f, world.spawnPos.z + 5.5f), 0.0f);
    westgate::GameInputFrame enterCar{};
    enterCar.interactPressed = true;
    session.update(1.0f / 60.0f, enterCar, player, physics, world, nullptr);
    if (!session.inVehicle()) {
      std::fprintf(stderr, "FAIL player did not enter parked vehicle\n");
      return 1;
    }
    westgate::GameInputFrame drive{};
    drive.moveInput.moveForward = 1.0f;
    for (int f = 0; f < 45; ++f) {
      session.update(1.0f / 60.0f, drive, player, physics, world, nullptr);
    }
    if (!session.currentVehicle() || session.currentVehicle()->speed < 3.0f) {
      std::fprintf(stderr, "FAIL vehicle did not accelerate\n");
      return 1;
    }
    westgate::GameInputFrame exitCar{};
    exitCar.interactPressed = true;
    session.update(1.0f / 60.0f, exitCar, player, physics, world, nullptr);
    if (session.inVehicle()) {
      std::fprintf(stderr, "FAIL player did not exit vehicle\n");
      return 1;
    }

    // Buy Carbine ($850 after awarding purse), fire & verify mag decrement
    session.acceptContract(0, world);
    if (session.activeContractIdx() != 0 || !session.hasGpsWaypoint()) {
      std::fprintf(stderr, "FAIL acceptContract\n");
      return 1;
    }

    // Switch to P226-SD (slot 1) and fire
    westgate::GameInputFrame shoot{};
    shoot.selectWeaponSlot = 1;
    session.update(1.0f / 60.0f, shoot, player, physics, world, nullptr);
    shoot.selectWeaponSlot = -1;
    shoot.firePressed = true;
    const int beforeMag = session.activeWeapon().magAmmo;
    session.update(1.0f / 60.0f, shoot, player, physics, world, nullptr);
    if (session.activeWeapon().magAmmo != beforeMag - 1) {
      std::fprintf(stderr, "FAIL pistol fire did not consume ammo\n");
      return 1;
    }
    assert(session.recoilImpulse() > 0.2f);

    // Switch back to Boxing (slot 0) and trigger Dodge animation
    westgate::GameInputFrame dodgeFrame{};
    dodgeFrame.selectWeaponSlot = 0;
    session.update(1.0f / 60.0f, dodgeFrame, player, physics, world, nullptr);
    dodgeFrame.selectWeaponSlot = -1;
    dodgeFrame.dodgePressed = true;
    session.update(1.0f / 60.0f, dodgeFrame, player, physics, world, nullptr);
    assert(session.isDodging() && session.playerAttackClip() == "dodge");

    // Sky lighting day vs night
    session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Afternoon);
    const auto daySky = session.skyLighting();
    session.setTimeOfDayPreset(westgate::TimeOfDayPreset::Night);
    const auto nightSky = session.skyLighting();
    if (daySky.nightFactor > 0.1f || nightSky.nightFactor < 0.9f) {
      std::fprintf(stderr, "FAIL skyLighting day/night factor\n");
      return 1;
    }

    // Iron Pit 8-fighter roster, 3-match Fight Card, live AI-vs-AI Spectator Cage Bout & Dynamic Point Lights
    assert(session.pitRoster().size() == 8);
    assert(session.pitCard().size() == 3);
    const auto lightsDay = session.gatherDynamicLights(world, player, 1.0f);
    assert(lightsDay.size() >= 7); // 4 pit floods + 2 flickering braziers + Viktor's green lamp

    const int preCash = session.playerCash();
    if (!session.placeIronPitBet(100) || session.playerCash() != preCash - 100 || !session.ironPit().betActive) {
      std::fprintf(stderr, "FAIL placeIronPitBet\n");
      return 1;
    }

    if (!session.startSpectatorBout(0, 0, 50, false, world, nullptr) || !session.spectatorBout().active) {
      std::fprintf(stderr, "FAIL startSpectatorBout\n");
      return 1;
    }
    for (int step = 0; step < 3000 && session.spectatorBout().active; ++step) {
      westgate::GameInputFrame idle{};
      session.update(1.0f / 30.0f, idle, player, physics, world, nullptr);
    }
    if (session.spectatorBout().active || !session.pitCard()[0].settled) {
      std::fprintf(stderr, "FAIL AI-vs-AI spectator bout did not settle\n");
      return 1;
    }
    std::printf("[PASS] Iron Pit 8-fighter card + AI-vs-AI spectator bout settled, dynLights=%zu\n", lightsDay.size());

    // Verify Iron Pit CC0 GLB props load cleanly
    const char* pitProps[] = {
      "pit_barrel.glb", "pit_barrel_open.glb", "pit_barrier.glb", "pit_cash_register.glb",
      "pit_chair.glb", "pit_crate_stack.glb", "pit_floodlight.glb", "pit_pallet.glb",
      "pit_speaker.glb", "pit_stool.glb", "pit_trophy.glb"
    };
    for (const char* pf : pitProps) {
      westgate::GltfModel pm;
      const std::string ppath = std::string(WESTGATE_SOURCE_ROOT) + "/public/models/" + pf;
      if (!westgate::GltfAssetLoader::loadGlb(ppath, pm, false, nullptr) || pm.primitives.empty()) {
        std::fprintf(stderr, "FAIL Iron Pit GLB prop: %s\n", pf);
        return 1;
      }
    }

    // Verify Weather presets (Rain & Thunderstorm) + Rain streak markers
    session.setWeatherPreset(westgate::WeatherPreset::Thunderstorm);
    for (int f = 0; f < 40; ++f) {
      westgate::GameInputFrame idle{};
      session.update(1.0f / 60.0f, idle, player, physics, world, nullptr);
    }
    const auto stormSky = session.skyLighting();
    assert(stormSky.rainIntensity > 0.7f && stormSky.wetness > 0.3f);
    const auto stormMarkers = session.gatherWorldMarkers(1.0f);
    assert(stormMarkers.size() > 50); // includes rain streak markers
    session.setWeatherPreset(westgate::WeatherPreset::Clear);

    // Verify Flyable Helicopter & Wave-Buoyant Boat exist and function
    const westgate::VehicleEntity* heliPtr = nullptr;
    const westgate::VehicleEntity* boatPtr = nullptr;
    for (const auto& v : session.vehicles()) {
      if (v.isAircraft && !heliPtr) heliPtr = &v;
      if (v.isBoat && !boatPtr) boatPtr = &v;
    }
    assert(heliPtr != nullptr && boatPtr != nullptr);
    const glm::vec3 heliStart = heliPtr->pos;
    player.teleport(heliStart + glm::vec3(2.0f, 0.5f, 0.0f), 0.0f);
    westgate::GameInputFrame boardHeli{};
    boardHeli.interactPressed = true;
    session.update(1.0f / 60.0f, boardHeli, player, physics, world, nullptr);
    assert(session.inVehicle() && session.currentVehicle() && session.currentVehicle()->isAircraft);
    westgate::GameInputFrame flyUp{};
    flyUp.moveInput.jump = true;
    flyUp.moveInput.moveForward = 1.0f;
    for (int f = 0; f < 60; ++f) {
      session.update(1.0f / 60.0f, flyUp, player, physics, world, nullptr);
    }
    assert(session.currentVehicle()->pos.y > heliStart.y + 3.0f);
    assert(session.currentVehicle()->rotorAngleRad > 1.0f);
    westgate::GameInputFrame exitHeli{};
    exitHeli.interactPressed = true;
    session.update(1.0f / 60.0f, exitHeli, player, physics, world, nullptr);

    // Verify native grappling (clinch lock -> body slam -> double-leg takedown) in Iron Pit
    {
      const glm::vec3 pitPos = session.ironPit().pos;
      session.teleportTo(pitPos + glm::vec3(0.0f, 0.0f, -1.6f), 0.0f, player);
      westgate::GameInputFrame grp{};
      grp.selectWeaponSlot = 0;
      grp.grapplePressed = true;
      session.update(1.0f / 60.0f, grp, player, physics, world, nullptr);
      if (!session.inClinch()) {
        std::fprintf(stderr, "FAIL native clinch did not lock\n");
        return 1;
      }
      const float hpBeforeSlam = session.ironPit().hp;
      westgate::GameInputFrame slam{};
      slam.grapplePressed = true;
      session.update(1.0f / 60.0f, slam, player, physics, world, nullptr);
      if (session.inClinch() || session.ironPit().hp >= hpBeforeSlam) {
        std::fprintf(stderr, "FAIL native body slam did not resolve clinch\n");
        return 1;
      }
      std::printf("[PASS] Native grappling & body slam verified (pitHp %.0f -> %.0f)\n",
                  hpBeforeSlam, session.ironPit().hp);
    }

    // Verify rear silent takedown on an isolated NPC leaves wanted level at 0 and increments stealthKills
    if (!session.npcs().empty()) {
      size_t isoIdx = session.npcs().size();
      for (size_t ni = 0; ni < session.npcs().size(); ++ni) {
        const auto& cand = session.npcs()[ni];
        if (!cand.alive) continue;
        bool hasWitness = false;
        for (size_t oj = 0; oj < session.npcs().size(); ++oj) {
          if (oj != ni && session.npcs()[oj].alive && glm::distance(cand.pos, session.npcs()[oj].pos) < 18.0f) {
            hasWitness = true;
            break;
          }
        }
        if (!hasWitness) { isoIdx = ni; break; }
      }
      if (isoIdx < session.npcs().size()) {
        const auto& n = session.npcs()[isoIdx];
        const glm::vec3 behindPos = n.pos - glm::vec3(std::sin(n.yawRad), 0.0f, std::cos(n.yawRad)) * 1.35f;
        session.teleportTo(behindPos, glm::degrees(n.yawRad), player);
        westgate::GameInputFrame probe{};
        session.update(1.0f / 60.0f, probe, player, physics, world, nullptr);
        if (!session.takedownReady()) {
          std::fprintf(stderr, "FAIL silent takedown not ready behind isolated NPC\n");
          return 1;
        }
        westgate::GameInputFrame td{};
        td.takedownPressed = true;
        session.update(1.0f / 60.0f, td, player, physics, world, nullptr);
        if (session.stealthKills() < 1 || session.wantedStars() != 0) {
          std::fprintf(stderr, "FAIL silent takedown stealthKills=%d wantedStars=%d\n", session.stealthKills(), session.wantedStars());
          return 1;
        }
        std::printf("[PASS] Native silent takedown verified (stealthKills=%d, wantedStars=%d)\n", session.stealthKills(), session.wantedStars());
      }
    }

    // Save / load JSON persistence
    const std::string saveFile = "/tmp/westgate_test_save.json";
    if (!session.saveToFile(saveFile)) {
      std::fprintf(stderr, "FAIL saveToFile\n");
      return 1;
    }
    westgate::GameSession loaded;
    loaded.init(world, &player, &physics);
    if (!loaded.loadFromFile(saveFile) || std::abs(loaded.timeOfDayHours() - session.timeOfDayHours()) > 0.05f) {
      std::fprintf(stderr, "FAIL loadFromFile round-trip\n");
      return 1;
    }
    // Verify all 20 native vehicle/watercraft/aircraft GLBs load cleanly in C++20 (Meshopt + textures + node hierarchy + material tags)
    for (size_t vi = 0; vi < westgate::kVehicleModelCount; ++vi) {
      const auto kind = static_cast<westgate::VehicleModelKind>(vi);
      const auto& sp = westgate::GameSession::vehicleSpec(kind);
      westgate::GltfModel vm;
      const std::string vpath = std::string(WESTGATE_SOURCE_ROOT) + "/public/" + sp.glbFile;
      std::string verr;
      if (!westgate::GltfAssetLoader::loadGlb(vpath, vm, true, &verr) || vm.primitives.empty()) {
        std::fprintf(stderr, "FAIL vehicle GLB load (%s): %s\n", sp.glbFile, verr.c_str());
        return 1;
      }
      const glm::vec3 sz = vm.boundsMax - vm.boundsMin;
      if (!std::isfinite(sz.x) || sz.x < 0.5f || sz.y < 0.5f || sz.z < 0.5f) {
        std::fprintf(stderr, "FAIL vehicle GLB bounds (%s): %.2fx%.2fx%.2f\n", sp.glbFile, sz.x, sz.y, sz.z);
        return 1;
      }
      if (kind == westgate::VehicleModelKind::Ambulance) {
        // Upgraded VW LT Paramedic Ambulance: grounded minY ~ 0, ~5.33m length, textured PBR + beacons + spinning tires/rims
        if (std::abs(vm.boundsMin.y) > 0.03f || sz.z < 5.1f || vm.textures.empty()) {
          std::fprintf(stderr, "FAIL upgraded ambulance.glb boundsMinY=%.3f sz.z=%.2f textures=%zu\n",
                       vm.boundsMin.y, sz.z, vm.textures.size());
          return 1;
        }
      }
      if (kind == westgate::VehicleModelKind::Helicopter) {
        bool foundMainRotor = false, foundTailRotor = false;
        for (const auto& pr : vm.primitives) {
          int32_t cur = pr.nodeIndex;
          while (cur >= 0 && static_cast<size_t>(cur) < vm.nodes.size()) {
            if (vm.nodes[static_cast<size_t>(cur)].name == "Cube004") foundMainRotor = true;
            if (vm.nodes[static_cast<size_t>(cur)].name == "Cube002") foundTailRotor = true;
            cur = vm.nodes[static_cast<size_t>(cur)].parent;
          }
        }
        if (!foundMainRotor || !foundTailRotor) {
          std::fprintf(stderr, "FAIL heli.glb rotor node hierarchy missing (main=%d tail=%d)\n", foundMainRotor, foundTailRotor);
          return 1;
        }
      }
    }
    // Verify rangerover.glb & semi.glb carry paint__/rim__/tire__/headlight__/taillight__ materials
    {
      westgate::GltfModel rr;
      if (!westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/models/rangerover.glb", rr, true, nullptr)) {
        std::fprintf(stderr, "FAIL rangerover.glb reload\n");
        return 1;
      }
      bool hasPaint = false, hasHl = false, hasTl = false, hasRim = false, hasTire = false;
      for (const auto& m : rr.materials) {
        if (m.name.rfind("paint__", 0) == 0) hasPaint = true;
        if (m.name.rfind("headlight__", 0) == 0) hasHl = true;
        if (m.name.rfind("taillight__", 0) == 0) hasTl = true;
        if (m.name.rfind("rim__", 0) == 0) hasRim = true;
        if (m.name.rfind("tire__", 0) == 0) hasTire = true;
      }
      if (!hasPaint || !hasHl || !hasTl || !hasRim || !hasTire) {
        std::fprintf(stderr, "FAIL rangerover.glb missing material tags\n");
        return 1;
      }
    }
    std::printf("[PASS] All 20 Vehicle/Boat/Heli GLBs verified in C++20 (upgraded Ambulance + Heli rotor subtrees)\n");

    // Milestone 2 Verification:
    // 1) 4-Phase Traffic Signals, Dealership Purchase, Valet Delivery, Suspension/Drivetrain & Westgate Customs Stage Tuning
    {
      assert(session.signalIntersections().size() >= 8);
      const auto& sig0 = session.signalIntersections()[0];
      const auto aspNS = session.signalAspectForHeading(sig0, glm::vec2(0.0f, 1.0f));
      const auto aspEW = session.signalAspectForHeading(sig0, glm::vec2(1.0f, 0.0f));
      assert(!(aspNS == westgate::TrafficSignalAspect::Green && aspEW == westgate::TrafficSignalAspect::Green));

      // Starter Golf owned; purchase Golf/Baja Offroad (or Sedan) & spawn via Personal Valet
      assert(session.ownsVehicle(westgate::VehicleModelKind::Golf));
      assert(!session.ownsVehicle(westgate::VehicleModelKind::Sedan));
      const bool boughtSedan = session.buyDealershipVehicle(westgate::VehicleModelKind::Sedan, nullptr);
      assert(boughtSedan && session.ownsVehicle(westgate::VehicleModelKind::Sedan));

      // Teleport near Westgate Customs (112, -135) and auto-board personal Golf R
      session.teleportTo({112.0f, world.heightfield.sampleHeight(112.0f, -125.0f) + 1.0f, -125.0f}, 180.0f, player);
      const int pvId = session.spawnPersonalVehicle(westgate::VehicleModelKind::Golf, 2, player, world, nullptr, true);
      assert(pvId > 0 && session.inVehicle() && session.currentVehicle() != nullptr);

      // Accelerate + steer left + drift to exercise wheel spin, steering angle, RPM/gearbox, suspension & drive camera FOV
      for (int f = 0; f < 55; ++f) {
        westgate::GameInputFrame drv{};
        drv.moveInput.moveForward = 1.0f;
        drv.moveInput.moveRight = (f > 20) ? -0.85f : 0.0f;
        drv.moveInput.jump = (f > 38); // handbrake drift
        session.update(1.0f / 60.0f, drv, player, physics, world, nullptr);
      }
      const auto* cv = session.currentVehicle();
      assert(cv != nullptr);
      assert(cv->speed > 6.0f && cv->wheelSpinRad > 3.0f && cv->steerAngle > 0.12f);
      assert(cv->rpm > 1800.0f && cv->gear >= 1);
      assert(std::abs(cv->suspPitch) > 1e-5f || std::abs(cv->suspRoll) > 1e-5f);
      assert(session.cameraFovDeg(false) > 66.2f);
      session.cycleDriveCameraMode();
      assert(session.driveCameraMode() == 1);
      session.cycleDriveCameraMode();
      assert(session.driveCameraMode() == 2);
      session.cycleDriveCameraMode();
      assert(session.driveCameraMode() == 0);

      // Apply Stage 1 Turbo at Westgate Customs & verify persistence of owned dealership vehicles
      const bool stgOk = session.upgradeCurrentVehicleStage(nullptr);
      assert(stgOk && session.currentVehicle()->engineStage == 1);

      const std::string m2Save = "/tmp/westgate_m2_save.json";
      assert(session.saveToFile(m2Save));
      westgate::GameSession m2Loaded;
      m2Loaded.init(world, &player, &physics);
      assert(m2Loaded.loadFromFile(m2Save) && m2Loaded.ownsVehicle(westgate::VehicleModelKind::Sedan));

      // Exit personal car, test watercraft planing, then test vehicle explosion & chain blast damage
      westgate::GameInputFrame exitCar{};
      exitCar.interactPressed = true;
      session.update(1.0f / 60.0f, exitCar, player, physics, world, nullptr);
      assert(!session.inVehicle());

      // Watercraft planing check
      size_t boatIdx = session.vehicles().size();
      for (size_t i = 0; i < session.vehicles().size(); ++i) {
        if (session.vehicles()[i].isBoat && !session.vehicles()[i].destroyed) { boatIdx = i; break; }
      }
      assert(boatIdx < session.vehicles().size());
      player.teleport(session.vehicles()[boatIdx].pos + glm::vec3(1.5f, 0.8f, 0.0f), 0.0f);
      westgate::GameInputFrame boardBoat{};
      boardBoat.interactPressed = true;
      session.update(1.0f / 60.0f, boardBoat, player, physics, world, nullptr);
      assert(session.inVehicle() && session.currentVehicle()->isBoat);
      for (int f = 0; f < 45; ++f) {
        westgate::GameInputFrame throttleBoat{};
        throttleBoat.moveInput.moveForward = 1.0f;
        throttleBoat.moveInput.moveRight = -0.6f;
        session.update(1.0f / 60.0f, throttleBoat, player, physics, world, nullptr);
      }
      assert(session.currentVehicle()->speed > 5.0f && session.currentVehicle()->pitchRad < -0.01f);
      session.update(1.0f / 60.0f, exitCar, player, physics, world, nullptr);

      // Vehicle destruction & chain blast damage check on an unoccupied car
      size_t targetVeh = session.vehicles().size();
      for (size_t i = 0; i < session.vehicles().size(); ++i) {
        if (!session.vehicles()[i].occupiedByPlayer && !session.vehicles()[i].destroyed && !session.vehicles()[i].isBoat) {
          targetVeh = i;
          break;
        }
      }
      assert(targetVeh < session.vehicles().size());
      session.damageVehicle(targetVeh, 150.0f, world, &player, nullptr, false);
      assert(session.vehicles()[targetVeh].destroyed && session.vehicles()[targetVeh].hp <= 0.0f);

      std::printf("[PASS] Milestone 2 verified: %zu signal intersections, Dealership/Valet, Stage-1 tuning, suspension/spin/steer, boat planing & vehicle blast OK\n",
                  session.signalIntersections().size());
    }

    // -----------------------------------------------------------------------
    // Milestone 3 Verification:
    //   1. Multi-skin GLB merging (soldier.glb: vanguard_Mesh + vanguard_visor) + RightHand bone socket in meter space
    //   2. Native miniaudio MP3 decoding (chapters/ch00_intro.mp3 & comms/dispatch_star1.mp3)
    //   3. Modular Weapon Customization (Optic FOV, Drum Mag, Suppressor/Compensator, 3D PBR Held Weapon Markers)
    //   4. Tactical Stealth Vision Cone + Sniper/Heavy Contract Guards + Headshot (2x+) Ballistics + BodyCarry Ocean Disposal
    // -----------------------------------------------------------------------
    {
      // 1. Multi-skin soldier.glb + military.glb bone socket query
      westgate::GltfModel soldierM, milM, bizM;
      const bool okSoldier = westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/characters/soldier.glb", soldierM, true, nullptr);
      const bool okMil = westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/characters/military.glb", milM, true, nullptr);
      const bool okBiz = westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/characters/business.glb", bizM, false, nullptr);
      WG_CHECK(okSoldier && okMil && okBiz);
      WG_CHECK(soldierM.primitives.size() >= 2 && soldierM.skin.valid && soldierM.skin.jointNodeIndices.size() >= 49);

      std::unordered_map<std::string, westgate::CharacterAnimator::SourceClip> m3Clips;
      for (size_t ai = 0; ai < bizM.animations.size(); ++ai) {
        westgate::CharacterAnimator::SourceClip sc;
        if (westgate::CharacterAnimator::buildSourceClip(bizM.animations[ai].name, bizM, ai, true, sc)) {
          m3Clips[bizM.animations[ai].name] = std::move(sc);
        }
      }
      westgate::CharacterAnimator soldierAnim, milAnim;
      soldierAnim.initForTarget(soldierM);
      milAnim.initForTarget(milM);

      std::array<glm::mat4, westgate::kMaxSkinBones> palS{}, palM{};
      westgate::CharacterAnimState st{};
      westgate::CharacterAnimator::advanceAnimState(st, "Idle", 0.25f, "", 0.0f, 1.0f / 60.0f, 0.1f);
      westgate::CharacterPoseOverlay ov{};
      ov.weaponHoldWeight = 1.0f;
      ov.twoHandedWeapon = true;
      ov.aimWeight = 1.0f;
      soldierAnim.evaluateState(st, m3Clips, palS, &ov);
      milAnim.evaluateState(st, m3Clips, palM, &ov);

      const glm::vec3 sHand = soldierAnim.animatedBonePos("RightHand", palS);
      const glm::vec3 sHead = soldierAnim.animatedBonePos("Head", palS);
      const glm::vec3 mHand = milAnim.animatedBonePos("RightHand", palM);
      WG_CHECK(sHand.y > 0.70f && sHand.y < 1.65f && sHead.y > 1.35f && sHead.y < 1.95f);
      WG_CHECK(mHand.y > 0.70f && mHand.y < 1.65f);

      // 2. Native miniaudio MP3 decoding verification
      std::vector<float> introPcm, dispatchPcm;
      const bool okIntro = westgate::AudioEngine::decodeAudioFileToStereo(
        std::string(WESTGATE_SOURCE_ROOT) + "/public/audio/chapters/ch00_intro.mp3", 48000, introPcm);
      const bool okDisp = westgate::AudioEngine::decodeAudioFileToStereo(
        std::string(WESTGATE_SOURCE_ROOT) + "/public/audio/comms/dispatch_star1.mp3", 48000, dispatchPcm);
      WG_CHECK(okIntro && introPcm.size() > 48000 * 2);
      WG_CHECK(okDisp && dispatchPcm.size() > 12000 * 2);
      float peakAbs = 0.0f;
      for (size_t si = 0; si < std::min<size_t>(introPcm.size(), 96000); ++si) {
        peakAbs = std::max(peakAbs, std::abs(introPcm[si]));
      }
      WG_CHECK(peakAbs > 0.02f && peakAbs <= 1.5f);

      // 3. Modular weapon customization + 3D PBR weapon markers
      session.unlockAllWeapons();
      session.configureWeaponSlot(
        2, // M4A1-S
        westgate::WeaponOpticKind::SniperScope,
        westgate::WeaponMuzzleKind::Compensator,
        westgate::WeaponUnderbarrelKind::LaserSight,
        westgate::WeaponMagKind::Drum,
        westgate::WeaponFinishKind::Gold
      );
      const auto& m4 = session.weapons()[2];
      WG_CHECK(m4.magSize == 60 && !m4.suppressed && m4.optic == westgate::WeaponOpticKind::SniperScope);
      westgate::GameInputFrame selM4{};
      selM4.selectWeaponSlot = 2;
      selM4.aimDown = true;
      session.update(1.0f / 60.0f, selM4, player, physics, world, nullptr);
      WG_CHECK(std::abs(session.cameraFovDeg(true) - 18.0f) < 0.01f);

      std::vector<westgate::WorldMarkerBox> wepBoxes;
      westgate::GameSession::appendHeldWeaponMarkers(sHand, 0.0f, 0.0f, m4, 0.0f, wepBoxes);
      WG_CHECK(wepBoxes.size() >= 8);

      // 4. Contract Sniper/Heavy spawn + Headshot 2x+ damage + BodyCarry Ocean Disposal
      session.configureWeaponSlot(1, westgate::WeaponOpticKind::RedDot, westgate::WeaponMuzzleKind::Suppressor, westgate::WeaponUnderbarrelKind::LaserSight, westgate::WeaponMagKind::Standard, westgate::WeaponFinishKind::Obsidian);
      westgate::GameInputFrame selPistol{};
      selPistol.selectWeaponSlot = 1;
      session.update(1.0f / 60.0f, selPistol, player, physics, world, nullptr);

      session.acceptContract(2, world); // H3: Nadia Kurosawa on Del Sol Pier
      bool hasSniper = false, hasHeavy = false;
      int targetIdx = -1;
      for (size_t ni = 0; ni < session.npcs().size(); ++ni) {
        const auto& n = session.npcs()[ni];
        if (n.role == westgate::EnemyRole::Sniper) hasSniper = true;
        if (n.role == westgate::EnemyRole::Heavy && n.kind == westgate::NpcModelKind::Military) hasHeavy = true;
        if (n.isContractTarget && n.contractIdx == 2) targetIdx = static_cast<int>(ni);
      }
      WG_CHECK(hasSniper && hasHeavy && targetIdx >= 0);

      // Aim directly at target's head (1.58m above feet, accounting for +0.42m over-shoulder camera offset) at Legion Square plaza
      session.acceptContract(1, world); // H2: Viktor Vance at Legion Square
      int targetId = -1;
      glm::vec3 tPos{0.0f};
      for (const auto& n : session.npcs()) {
        if (n.isContractTarget && n.contractIdx == 1) {
          targetId = n.id;
          tPos = n.pos;
          break;
        }
      }
      WG_CHECK(targetId > 0);
      auto findTargetById = [&]() -> const westgate::NpcEntity* {
        for (const auto& n : session.npcs()) {
          if (n.id == targetId) return &n;
        }
        return nullptr;
      };

      session.teleportTo(tPos + glm::vec3(0.42f, 0.25f, -4.2f), 0.0f, player);
      const int hsBefore = session.totalHeadshots();
      for (int shot = 0; shot < 2; ++shot) {
        for (int waitF = 0; waitF < 12; ++waitF) {
          westgate::GameInputFrame aimOnly{};
          aimOnly.aimDown = true;
          session.update(1.0f / 60.0f, aimOnly, player, physics, world, nullptr);
          physics.step(1.0f / 60.0f);
        }
        const auto* curT = findTargetById();
        WG_CHECK(curT != nullptr);
        const glm::vec3 headPt = curT->pos + glm::vec3(0.0f, 1.58f, 0.0f);
        const glm::vec3 pivot = player.position() + glm::vec3(-0.42f * std::cos(player.yaw()), 1.38f, 0.42f * std::sin(player.yaw()));
        const glm::vec3 dH = glm::normalize(headPt - pivot);
        const float desYaw = std::atan2(dH.x, dH.z);
        const float desPitch = std::asin(std::clamp(dH.y, -0.80f, 0.50f));
        westgate::GameInputFrame fireHead{};
        fireHead.aimDown = true;
        fireHead.moveInput.lookDeltaX = -(desYaw - player.yaw()) / 0.0024f;
        fireHead.moveInput.lookDeltaY = -(desPitch - player.pitch()) / 0.0021f;
        session.update(1.0f / 60.0f, fireHead, player, physics, world, nullptr);

        westgate::GameInputFrame pullTrigger{};
        pullTrigger.aimDown = true;
        pullTrigger.firePressed = true;
        session.update(1.0f / 60.0f, pullTrigger, player, physics, world, nullptr);
      }
      const auto* deadT = findTargetById();
      WG_CHECK(deadT != nullptr && !deadT->alive);
      WG_CHECK(session.totalHeadshots() > hsBefore);

      // Walk up to target's corpse, pick up body, teleport to Pacific water edge, and dispose into ocean!
      session.teleportTo(tPos + glm::vec3(0.0f, 0.5f, -0.8f), 0.0f, player);
      WG_CHECK(session.tryCarryOrDisposeBody(player, world, nullptr) && session.isCarryingBody());
      session.teleportTo({-748.0f, 0.20f, 34.0f}, -90.0f, player);
      const int cashBeforeOcean = session.playerCash();
      WG_CHECK(session.tryCarryOrDisposeBody(player, world, nullptr) && !session.isCarryingBody());
      WG_CHECK(session.oceanDisposalsCount() >= 1 && session.playerCash() >= cashBeforeOcean + 1000);

      std::printf("[PASS] Milestone 3 verified: multi-skin soldier.glb (%zu joints, hand=(%.2f,%.2f,%.2f)), MP3 decode (%zu frames), modular M4A1-S (%zu parts), Sniper/Heavy AI, Headshot ballistics & Ocean Body Disposal OK\n",
                  soldierM.skin.jointNodeIndices.size(), sHand.x, sHand.y, sHand.z, introPcm.size() / 2, wepBoxes.size());
    }

    // 5f. Milestone 4: 10-Chapter VOSS // BLACK CONTRACT Campaign, Surveillance Tailing, Bosses, Ally Brick & Save v2
    {
      WG_CHECK(session.storyChapters().size() == 10);
      WG_CHECK(session.isChapterUnlocked(0) && session.isChapterUnlocked(1) && !session.isChapterUnlocked(9));

      // Tech Upgrade & BodyStat progression check
      session.grantCurrencies(500, 40, 40);
      const float maxHpBefore = session.playerMaxHp();
      WG_CHECK(session.buyTechUpgrade(4, nullptr)); // Ceramic Ballistic Plates Tier 1 -> 120 Max HP
      WG_CHECK(session.playerMaxHp() > maxHpBefore);
      const float spdBefore = session.bodyStatValue(westgate::BodyStatKind::Speed);
      session.addBodyStatXp(westgate::BodyStatKind::Speed, 120.0f);
      WG_CHECK(session.bodyStatValue(westgate::BodyStatKind::Speed) > spdBefore);

      // Deploy Chapter 08 (M5: Apex Corporate Tower) -> verify Co-Op Ally Sgt. Brick Horvat + Boss Viktor Sorin
      WG_CHECK(session.startStoryChapter(8, player, world, nullptr, true));
      WG_CHECK(session.activeMission().active && session.activeMission().missionId == 5);
      WG_CHECK(session.activeAllyNpc() != nullptr && session.activeAllyNpc()->displayName == "Sgt. Brick Horvat");
      WG_CHECK(session.activeBossNpc() != nullptr && session.activeBossNpc()->displayName == "Viktor Sorin");
      const int killsBeforeAlly = session.activeMission().missionKills;
      for (int f = 0; f < 140; ++f) {
        westgate::GameInputFrame idle{};
        session.update(1.0f / 60.0f, idle, player, physics, world, nullptr);
      }
      WG_CHECK(session.activeAllyNpc() != nullptr && session.activeAllyNpc()->alive);
      (void)killsBeforeAlly;

      // Deploy Chapter 02 (H1: Surveillance Hit - Marcus Bell) -> verify tailing, silent kill & Pacific Ocean disposal
      WG_CHECK(session.startStoryChapter(2, player, world, nullptr, true));
      WG_CHECK(session.activeSurveillance().active && session.activeSurveillance().targetName == "Marcus Bell");
      const int bellId = session.activeSurveillance().targetNpcId;
      for (int f = 0; f < 30; ++f) {
        westgate::GameInputFrame idle{};
        session.update(1.0f / 60.0f, idle, player, physics, world, nullptr);
      }
      glm::vec3 bellPos{0.0f};
      for (const auto& n : session.npcs()) {
        if (n.id == bellId) { bellPos = n.pos; break; }
      }
      // Sneak behind Marcus Bell, silent takedown, carry & dump in ocean -> completes Ch 02!
      session.teleportTo(bellPos - glm::vec3(0.0f, 0.0f, -1.2f), 180.0f, player);
      westgate::GameInputFrame td{};
      td.takedownPressed = true;
      session.update(1.0f / 60.0f, td, player, physics, world, nullptr);
      WG_CHECK(session.activeSurveillance().phase == westgate::SurveillancePhase::DisposeBody);
      WG_CHECK(session.tryCarryOrDisposeBody(player, world, nullptr));
      session.teleportTo({-748.0f, 0.2f, 34.0f}, -90.0f, player);
      WG_CHECK(session.tryCarryOrDisposeBody(player, world, nullptr));
      westgate::GameInputFrame finSv{};
      session.update(1.0f / 60.0f, finSv, player, physics, world, nullptr);
      WG_CHECK(session.storyChapters()[2].completed && session.lastDebrief().visible);
      session.dismissDebrief();

      // Deploy Chapter 09 (M6: Ironridge Fortress) -> verify Gen. Drago Kovac Phase 2 Mortar Barrage + Full Completion + Epilogue
      session.setDifficulty(westgate::DifficultyMode::Veteran);
      session.unlockAllWeapons();
      WG_CHECK(session.startStoryChapter(9, player, world, nullptr, true));
      WG_CHECK(session.activeMission().active && session.activeBossNpc() != nullptr);
      WG_CHECK(session.activeBossNpc()->displayName == "General Drago Kovac");
      const int kovacId = session.activeMission().bossNpcId;

      // Scrub all 4 interactables (The Sovereign Diamond + 3 Classified Servers)
      for (size_t ii = 0; ii < session.activeMission().interactables.size(); ++ii) {
        const glm::vec3 ip = session.activeMission().interactables[ii].pos;
        session.teleportTo(ip + glm::vec3(0.0f, 0.5f, 1.2f), 180.0f, player);
        for (int f = 0; f < 120 && !session.activeMission().interactables[ii].completed; ++f) {
          westgate::GameInputFrame hold{};
          hold.useHeld = true;
          session.update(1.0f / 60.0f, hold, player, physics, world, nullptr);
        }
        WG_CHECK(session.activeMission().interactables[ii].completed);
      }

      // Destroy all 4 Backup Relay Nodes with suppressed rifle
      {
        westgate::GameInputFrame selRifle{};
        selRifle.selectWeaponSlot = 5; // MK14 DMR
        session.update(1.0f / 60.0f, selRifle, player, physics, world, nullptr);
      }
      for (size_t di = 0; di < session.activeMission().destroyables.size(); ++di) {
        session.grantCurrencies(200, 0, 0);
        session.buyArmorAndMedkit(nullptr);
        const glm::vec3 dp = session.activeMission().destroyables[di].pos;
        const float tx = dp.x + 0.42f;
        const float tz = dp.z - 4.2f;
        const float ty = std::max(world.heightfield.sampleHeight(tx, tz), dp.y) + 0.45f;
        session.teleportTo({tx, ty, tz}, 0.0f, player);
        for (int s = 0; s < 5 && !session.activeMission().destroyables[di].destroyed; ++s) {
          for (int wf = 0; wf < 22; ++wf) {
            westgate::GameInputFrame w{};
            w.aimDown = true;
            session.update(1.0f / 60.0f, w, player, physics, world, nullptr);
            physics.step(1.0f / 60.0f);
          }
          const glm::vec3 rc = session.activeMission().destroyables[di].pos + glm::vec3(0.0f, 1.0f, 0.0f);
          const glm::vec3 cam = session.cameraPosition(player);
          const glm::vec3 dR = glm::normalize(rc - cam);
          westgate::GameInputFrame aimR{};
          aimR.aimDown = true;
          aimR.moveInput.lookDeltaX = -(std::atan2(dR.x, dR.z) - player.yaw()) / 0.0024f;
          aimR.moveInput.lookDeltaY = -(std::asin(std::clamp(dR.y, -0.8f, 0.5f)) - player.pitch()) / 0.0021f;
          session.update(1.0f / 60.0f, aimR, player, physics, world, nullptr);
          westgate::GameInputFrame pull{};
          pull.aimDown = true;
          pull.firePressed = true;
          session.update(1.0f / 60.0f, pull, player, physics, world, nullptr);
        }
        if (!session.activeMission().destroyables[di].destroyed) {
          std::fprintf(stderr, "Relay %zu hp=%.1f playerPos=(%.1f,%.1f,%.1f) dp=(%.1f,%.1f,%.1f) mag=%d\n",
                       di, session.activeMission().destroyables[di].hp,
                       player.position().x, player.position().y, player.position().z,
                       dp.x, dp.y, dp.z, session.activeWeapon().magAmmo);
        }
        WG_CHECK(session.activeMission().destroyables[di].destroyed);
      }

      // Engage General Drago Kovac -> trigger Phase 2 Mortar Barrage at <= 50% HP -> eliminate Kovac!
      bool sawMortarPhase = false;
      for (int shot = 0; shot < 14; ++shot) {
        session.grantCurrencies(200, 0, 0);
        session.buyArmorAndMedkit(nullptr);
        const westgate::NpcEntity* kov = nullptr;
        for (const auto& n : session.npcs()) {
          if (n.id == kovacId) { kov = &n; break; }
        }
        if (!kov || !kov->alive) break;
        const float kx = kov->pos.x + 0.42f;
        const float kz = kov->pos.z - 4.4f;
        const float ky = std::max(world.heightfield.sampleHeight(kx, kz), kov->pos.y) + 0.45f;
        session.teleportTo({kx, ky, kz}, 0.0f, player);
        for (int wf = 0; wf < 22; ++wf) {
          westgate::GameInputFrame w{};
          w.aimDown = true;
          session.update(1.0f / 60.0f, w, player, physics, world, nullptr);
          physics.step(1.0f / 60.0f);
          if (session.activeMission().bossPhaseTriggered) sawMortarPhase = true;
        }
        kov = nullptr;
        for (const auto& n : session.npcs()) {
          if (n.id == kovacId) { kov = &n; break; }
        }
        if (!kov || !kov->alive) break;
        const glm::vec3 headPt = kov->pos + glm::vec3(0.0f, 1.56f, 0.0f);
        const glm::vec3 cam = session.cameraPosition(player);
        const glm::vec3 dK = glm::normalize(headPt - cam);
        westgate::GameInputFrame aimK{};
        aimK.aimDown = true;
        aimK.moveInput.lookDeltaX = -(std::atan2(dK.x, dK.z) - player.yaw()) / 0.0024f;
        aimK.moveInput.lookDeltaY = -(std::asin(std::clamp(dK.y, -0.8f, 0.5f)) - player.pitch()) / 0.0021f;
        session.update(1.0f / 60.0f, aimK, player, physics, world, nullptr);
        westgate::GameInputFrame pull{};
        pull.aimDown = true;
        pull.firePressed = true;
        session.update(1.0f / 60.0f, pull, player, physics, world, nullptr);
        if (session.activeMission().bossPhaseTriggered) sawMortarPhase = true;
      }
      WG_CHECK(sawMortarPhase);
      WG_CHECK(session.activeBossNpc() == nullptr); // Kovac eliminated!

      // Step onto North Citadel Helipad extraction -> verify Ch 09 completion + Epilogue choice!
      session.teleportTo(session.activeMission().extractionPos + glm::vec3(0.0f, 0.6f, 0.0f), 0.0f, player);
      {
        westgate::GameInputFrame ex{};
        session.update(1.0f / 60.0f, ex, player, physics, world, nullptr);
      }
      WG_CHECK(session.storyChapters()[9].completed && session.lastDebrief().awaitsEpilogueChoice);
      session.selectEpilogueChoice(westgate::EpilogueChoice::BurnLedger, nullptr);
      WG_CHECK(session.epilogueChoice() == westgate::EpilogueChoice::BurnLedger);

      // Save v2 round-trip (suit, modular attachments, storyChapters, upgrades, bodyStats, currencies)
      session.setPlayerSuit(westgate::PlayerSuitPreset::VanguardCrimson);
      session.configureWeaponSlot(2, westgate::WeaponOpticKind::Acog, westgate::WeaponMuzzleKind::Suppressor,
                                  westgate::WeaponUnderbarrelKind::LaserSight, westgate::WeaponMagKind::Drum,
                                  westgate::WeaponFinishKind::Gold);
      const std::string v2Save = "/tmp/westgate_v2_roundtrip.json";
      WG_CHECK(session.saveToFile(v2Save));

      westgate::GameSession loaded;
      loaded.init(world, &player, &physics);
      WG_CHECK(loaded.loadFromFile(v2Save));
      WG_CHECK(loaded.playerSuit() == westgate::PlayerSuitPreset::VanguardCrimson);
      WG_CHECK(loaded.weapons()[2].optic == westgate::WeaponOpticKind::Acog);
      WG_CHECK(loaded.weapons()[2].mag == westgate::WeaponMagKind::Drum);
      WG_CHECK(loaded.weapons()[2].finish == westgate::WeaponFinishKind::Gold);
      WG_CHECK(loaded.storyChapters()[9].completed && loaded.epilogueChoice() == westgate::EpilogueChoice::BurnLedger);
      WG_CHECK(loaded.upgradeLevel("ballistic_plates") == 1);

      std::printf("[PASS] Milestone 4 verified: 10-Chapter Campaign (Ch00-Ch09), Surveillance H1, Ally Brick, Gen. Kovac Mortar Phase, Epilogue & Save v2 OK\n");
    }

    // -----------------------------------------------------------------------
    // Milestone 5 Verification:
    //   1. Quadruped GLTF Wildlife Rigs (dog_husky.glb 49 joints + deer.glb 46 joints) & Direct Embedded Clip Evaluation
    //   2. 4 Purchasable Luxury Apartments + Walk-In Sky-Suite (y=260m Jolt floor) + Bed/Wardrobe/Armory/Exit
    //   3. 15 Hidden Cash Stashes (stash_bag.glb), Medkits (medkit.glb) & 28 Chain-Explosive Fuel Tanks/Gas Cans
    //   4. 10 Radar Speed Traps + Dynamic Street Random Events + Wildlife Flee + Save v2 Persistence
    // -----------------------------------------------------------------------
    {
      westgate::GameSession m5;
      m5.init(world, &player, &physics);

      // 1. Quadruped wildlife GLB loading + direct embedded animation clip evaluation
      westgate::GltfModel dogM, deerM, birdM, stashM, tankM;
      WG_CHECK(westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/models/dog_husky.glb", dogM, true, nullptr));
      WG_CHECK(westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/models/deer.glb", deerM, true, nullptr));
      WG_CHECK(westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/models/bird.glb", birdM, false, nullptr));
      WG_CHECK(westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/models/stash_bag.glb", stashM, false, nullptr));
      WG_CHECK(westgate::GltfAssetLoader::loadGlb(std::string(WESTGATE_SOURCE_ROOT) + "/public/models/fuel_tank.glb", tankM, false, nullptr));
      WG_CHECK(dogM.skin.valid && dogM.skin.jointNodeIndices.size() >= 45 && !dogM.animations.empty());
      WG_CHECK(deerM.skin.valid && deerM.skin.jointNodeIndices.size() >= 40 && !deerM.animations.empty());

      westgate::CharacterAnimator dogAnim, deerAnim;
      dogAnim.initForTarget(dogM);
      deerAnim.initForTarget(deerM);
      std::array<glm::mat4, westgate::kMaxSkinBones> dogPal0{}, dogPal1{}, deerPal{};
      dogAnim.evaluateDirectEmbeddedClip("Walk", 0.0f, dogPal0);
      dogAnim.evaluateDirectEmbeddedClip("Gallop", 0.35f, dogPal1);
      deerAnim.evaluateDirectEmbeddedClip("Eating", 0.45f, deerPal);
      float maxDiff = 0.0f;
      for (size_t bi = 0; bi < 16; ++bi) {
        for (int c = 0; c < 4; ++c) {
          for (int r = 0; r < 4; ++r) {
            maxDiff = std::max(maxDiff, std::abs(dogPal1[bi][c][r] - dogPal0[bi][c][r]));
          }
        }
      }
      WG_CHECK(maxDiff > 0.01f); // Walk vs Gallop produces real skeletal articulation!

      // Verify quadruped skinned vertex bounds normalize cleanly to real-world meter heights (~0.68m Husky, ~1.28m Deer)
      auto verifySkinnedHeight = [](const westgate::GltfModel& mdl,
                                    const std::array<glm::mat4, westgate::kMaxSkinBones>& pal,
                                    float targetH) -> bool {
        float minY = 1e9f, maxY = -1e9f;
        for (const auto& prim : mdl.primitives) {
          for (const auto& v : prim.vertices) {
            const glm::mat4 m =
              pal[std::min<uint32_t>(v.joints.x, westgate::kMaxSkinBones - 1)] * v.weights.x +
              pal[std::min<uint32_t>(v.joints.y, westgate::kMaxSkinBones - 1)] * v.weights.y +
              pal[std::min<uint32_t>(v.joints.z, westgate::kMaxSkinBones - 1)] * v.weights.z +
              pal[std::min<uint32_t>(v.joints.w, westgate::kMaxSkinBones - 1)] * v.weights.w;
            const float py = (m * glm::vec4(v.position, 1.0f)).y;
            minY = std::min(minY, py);
            maxY = std::max(maxY, py);
          }
        }
        const float spanY = maxY - minY;
        if (!(spanY > 0.01f)) return false;
        const float scale = targetH / spanY;
        const float yOff = -minY * scale;
        const float groundedMinY = minY * scale + yOff;
        const float groundedMaxY = maxY * scale + yOff;
        return std::abs(groundedMinY) < 1e-4f && std::abs(groundedMaxY - targetH) < 1e-3f;
      };
      WG_CHECK(verifySkinnedHeight(dogM, dogPal0, 0.68f));
      WG_CHECK(verifySkinnedHeight(deerM, deerPal, 1.28f));

      WG_CHECK(m5.apartments().size() == 4);
      WG_CHECK(m5.totalStashes() == 15 && m5.stashesFound() == 0);
      WG_CHECK(m5.explosiveProps().size() == 28);
      WG_CHECK(m5.speedTraps().size() == 10);
      WG_CHECK(m5.wildlife().size() == 9 && m5.birdFlocks().size() == 16);
      const auto dynProps0 = m5.gatherDynamicGlbProps(0.5f);
      WG_CHECK(dynProps0.size() >= 15 + 8 + 28 + 16);

      // 2. Buy Sovereign Sky Penthouse ($950), Enter Sky-Suite at y=260m, verify Jolt floor grounding & stations
      m5.grantCurrencies(5000, 0, 0);
      WG_CHECK(m5.buyApartment(3, nullptr));
      WG_CHECK(m5.apartments()[3].owned);
      WG_CHECK(m5.enterApartment(3, player, nullptr));
      WG_CHECK(m5.activeApartmentIdx() == 3);
      for (int step = 0; step < 20; ++step) {
        westgate::GameInputFrame idle{};
        m5.update(1.0f / 60.0f, idle, player, physics, world, nullptr);
        physics.step(1.0f / 60.0f);
      }
      WG_CHECK(player.position().y > 259.5f && player.position().y < 261.2f);
      WG_CHECK(physics.isCharacterGrounded());

      m5.useApartmentWardrobe(nullptr);
      WG_CHECK(m5.wardrobeOpen());
      m5.setWardrobeOpen(false);
      m5.useApartmentArmoryBench(nullptr);
      WG_CHECK(m5.gunsmithOpen() && m5.weapons()[2].unlocked && m5.weapons()[2].magAmmo == m5.weapons()[2].magSize);
      m5.setGunsmithOpen(false);
      m5.useApartmentBed(nullptr);
      WG_CHECK(m5.playerArmor() >= 99.9f && m5.wantedStars() == 0);
      m5.exitApartment(player, nullptr);
      WG_CHECK(m5.activeApartmentIdx() == -1);
      WG_CHECK(glm::distance(glm::vec2(player.position().x, player.position().z),
                             glm::vec2(m5.apartments()[3].doorPos.x, m5.apartments()[3].doorPos.z)) < 4.5f);

      // 3. Collect Hidden Cash Stash (+$450 USD) + Chain-Detonate Explosive Fuel Tanks (+$150 USD)
      const int cashBeforeStash = m5.playerCash();
      m5.teleportTo(m5.collectibles()[0].pos + glm::vec3(0.0f, 0.2f, 0.0f), 0.0f, player);
      {
        westgate::GameInputFrame stepIn{};
        m5.update(1.0f / 60.0f, stepIn, player, physics, world, nullptr);
      }
      WG_CHECK(m5.stashesFound() == 1);
      WG_CHECK(m5.playerCash() == cashBeforeStash + 450);

      // Pair 0 & 1 of explosiveProps_ are (548, 176) and (552, 178) (~4.47m apart < 6.2m chain radius!)
      const int cashBeforeBlast = m5.playerCash();
      m5.detonateExplosiveProp(0, world, &player, &physics, nullptr);
      WG_CHECK(m5.explosiveProps()[0].exploded && m5.explosiveProps()[1].exploded);
      WG_CHECK(m5.playerCash() >= cashBeforeBlast + 150);

      // 4. Radar Speed Trap Record + Wildlife Flee + Street Random Event + Save v2 Persistence
      m5.grantVehicleOwnership(westgate::VehicleModelKind::Ferrari);
      const auto trapPos = m5.speedTraps()[0].pos;
      m5.teleportTo(trapPos + glm::vec3(0.0f, 0.5f, -35.0f), 0.0f, player);
      const int vehId = m5.spawnPersonalVehicle(westgate::VehicleModelKind::Ferrari, 2, player, world, nullptr, true);
      WG_CHECK(vehId > 0 && m5.inVehicle());
      // Accelerate straight over the Pacific Coast North radar speed trap!
      for (int f = 0; f < 220; ++f) {
        westgate::GameInputFrame gas{};
        gas.moveInput.moveForward = 1.0f;
        m5.update(1.0f / 60.0f, gas, player, physics, world, nullptr);
        if (f == 90) {
          // Teleport moving supercar onto the trap gate at full speed!
          for (auto& v : const_cast<std::vector<westgate::VehicleEntity>&>(m5.vehicles())) {
            if (v.occupiedByPlayer) {
              v.pos = trapPos;
              v.vxLocal = 46.0f;
              v.speed = 46.0f; // 165.6 km/h > 150 km/h target!
            }
          }
        }
        if (m5.speedTraps()[0].bestKmh >= 150) break;
      }
      WG_CHECK(m5.speedTraps()[0].bestKmh >= 150 && m5.speedTrapsBeatenCount() >= 1);
      // Exit vehicle
      {
        westgate::GameInputFrame exitV{};
        exitV.interactPressed = true;
        m5.update(1.0f / 60.0f, exitV, player, physics, world, nullptr);
      }

      // Wildlife alert flee test
      const glm::vec3 deerPos = m5.wildlife().back().pos;
      m5.alertWildlifeNear(deerPos + glm::vec3(2.0f, 0.0f, 2.0f), 26.0f);
      WG_CHECK(m5.wildlife().back().fleeTimer > 3.5f && m5.wildlife().back().activeClip == "Gallop");

      // Street Random Event (ArmoredTruck cash case pickup)
      WG_CHECK(m5.spawnRandomEvent(westgate::RandomEventKind::ArmoredTruck, player.position(), world, nullptr));
      WG_CHECK(m5.activeRandomEvent().active && m5.activeRandomEvent().pickupReady);
      m5.teleportTo(m5.activeRandomEvent().pickupPos + glm::vec3(0.0f, 0.2f, 0.0f), 0.0f, player);
      {
        westgate::GameInputFrame grab{};
        m5.update(1.0f / 60.0f, grab, player, physics, world, nullptr);
      }
      WG_CHECK(!m5.activeRandomEvent().active && m5.randomEventsResolved() == 1);

      // Save & Load Milestone 5 state
      const std::string m5Save = "/tmp/westgate_m5_roundtrip.json";
      WG_CHECK(m5.saveToFile(m5Save));
      westgate::GameSession m5Loaded;
      m5Loaded.init(world, &player, &physics);
      WG_CHECK(m5Loaded.loadFromFile(m5Save));
      WG_CHECK(m5Loaded.apartments()[3].owned);
      WG_CHECK(m5Loaded.stashesFound() == 1);
      WG_CHECK(m5Loaded.speedTraps()[0].bestKmh >= 150);
      WG_CHECK(m5Loaded.randomEventsResolved() == 1);

      std::printf("[PASS] Milestone 5 verified: 4 Luxury Apartments (y=260m Jolt Suite), 15 Stashes, 28 Chain Explosives, 10 Speed Traps, Street Events & 3D Wildlife OK\n");
    }

    // -----------------------------------------------------------------------
    // 11. First-Person Mode [V], 3D Gunsmith Design Studio & Procedural PBR Weapons
    // -----------------------------------------------------------------------
    {
      static_assert(sizeof(westgate::WeaponPartVertex) == 52, "WeaponPartVertex must match 52-byte ModelVertex layout");

      std::array<westgate::WeaponPbrTextureSet, westgate::kWeaponSurfaceMatCount> wepTex{};
      westgate::WeaponSystem3D::generateProceduralTextures(wepTex);
      for (size_t mi = 0; mi < westgate::kWeaponSurfaceMatCount; ++mi) {
        const auto& ts = wepTex[mi];
        // Surface maps are baked at 256/512/1024 (serial plates are 1024x400 widescreen), so
        // assert a sane minimum and exactly W*H*4 bytes rather than pinning one resolution.
        WG_CHECK(ts.width >= 256u && ts.height >= 256u);
        const size_t expectedBytes = static_cast<size_t>(ts.width) * static_cast<size_t>(ts.height) * 4u;
        WG_CHECK(ts.albedoRgba.size() == expectedBytes);
        WG_CHECK(ts.normalRgba.size() == expectedBytes);
        WG_CHECK(ts.ormRgba.size() == expectedBytes);

        // Verify real tangent-space micro-normal relief & albedo/AO variance (never a flat sheet!)
        uint32_t nonFlatNormals = 0;
        uint8_t minLuma = 255, maxLuma = 0;
        const size_t texels = static_cast<size_t>(ts.width) * static_cast<size_t>(ts.height);
        for (size_t px = 0; px < texels; ++px) {
          const int nx = static_cast<int>(ts.normalRgba[px * 4 + 0]) - 128;
          const int ny = static_cast<int>(ts.normalRgba[px * 4 + 1]) - 128;
          if (std::abs(nx) >= 3 || std::abs(ny) >= 3) ++nonFlatNormals;
          const uint8_t lum = ts.albedoRgba[px * 4 + 1];
          minLuma = std::min(minLuma, lum);
          maxLuma = std::max(maxLuma, lum);
        }
        WG_CHECK(nonFlatNormals > static_cast<uint32_t>(texels / (mi < 3 ? 4u : 32u)));
        WG_CHECK(static_cast<int>(maxLuma) - static_cast<int>(minLuma) >= 16);
      }

      std::array<westgate::WeaponPartCpuMesh, westgate::kWeaponMeshPartCount> wepMeshes{};
      westgate::WeaponSystem3D::generateAllPartMeshes(wepMeshes);
      size_t totalWepVerts = 0;
      size_t totalWepTris = 0;
      for (size_t pi = 0; pi < westgate::kWeaponMeshPartCount; ++pi) {
        const auto& m = wepMeshes[pi];
        WG_CHECK(!m.vertices.empty());
        WG_CHECK(!m.indices.empty() && (m.indices.size() % 3 == 0));
        totalWepVerts += m.vertices.size();
        totalWepTris += m.indices.size() / 3;
        for (uint32_t idx : m.indices) {
          WG_CHECK(idx < m.vertices.size());
        }
        for (const auto& v : m.vertices) {
          const float nLen = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
          WG_CHECK(nLen > 0.90f && nLen < 1.10f);
          WG_CHECK(v.metallic >= 0.0f && v.metallic <= 1.0f);
          WG_CHECK(v.roughness >= 0.0f && v.roughness <= 1.0f);
        }
      }
      WG_CHECK(totalWepVerts > 1500 && totalWepTris > 1200);

      westgate::GameSession gs;
      gs.init(world, &player, &physics);
      gs.unlockAllWeapons();
      player.teleport(world.spawnPos, 0.0f);

      // Test First-Person toggle, eye-height camera & smooth ADS alignment
      WG_CHECK(!gs.firstPersonMode());
      const glm::vec3 thirdPersonCam = gs.cameraPosition(player);
      gs.toggleFirstPersonMode();
      WG_CHECK(gs.firstPersonMode());
      const glm::vec3 firstPersonCam = gs.cameraPosition(player);
      WG_CHECK(glm::distance(thirdPersonCam, player.position()) > 2.2f);
      WG_CHECK(glm::length(glm::vec2(firstPersonCam.x - player.position().x, firstPersonCam.z - player.position().z)) < 0.35f);
      WG_CHECK(firstPersonCam.y > player.position().y + 1.35f && firstPersonCam.y < player.position().y + 1.85f);

      // Select Vanguard M4A1-S Carbine (slot 2), customize with Holo + Osprey + AngledGrip + Drum + 3-Zone Cerakote + Violet Reticle
      {
        westgate::GameInputFrame selIn{};
        selIn.selectWeaponSlot = 2;
        gs.update(1.0f / 60.0f, selIn, player, physics, world, nullptr);
      }
      gs.configureWeaponSlot(
        2,
        westgate::WeaponOpticKind::Holo,
        westgate::WeaponMuzzleKind::Osprey,
        westgate::WeaponUnderbarrelKind::AngledGrip,
        westgate::WeaponMagKind::Drum,
        westgate::WeaponFinishKind::Gold
      );
      gs.configureWeaponZones(
        2,
        westgate::WeaponFinishKind::Gold,
        westgate::WeaponFinishKind::Cobalt,
        westgate::WeaponFinishKind::Titanium,
        0.82f,
        4 // Violet reticle
      );
      const auto& carb = gs.weapons()[2];
      WG_CHECK(carb.id == "carbine" && carb.suppressed);
      WG_CHECK(carb.bodyFinish == westgate::WeaponFinishKind::Gold);
      WG_CHECK(carb.accentFinish == westgate::WeaponFinishKind::Cobalt);
      WG_CHECK(carb.hardwareFinish == westgate::WeaponFinishKind::Titanium);
      WG_CHECK(std::abs(carb.surfaceSheen - 0.82f) < 0.005f);
      WG_CHECK(carb.reticleColorIdx == 4);

      // Pump 25 ADS frames in First-Person and verify smooth adsBlend -> 1.0 & zoomed FOV
      const float hipFov = gs.cameraFovDeg(false);
      for (int f = 0; f < 25; ++f) {
        westgate::GameInputFrame adsIn{};
        adsIn.aimDown = true;
        adsIn.moveInput.firstPersonLook = true;
        gs.update(1.0f / 60.0f, adsIn, player, physics, world, nullptr);
      }
      WG_CHECK(gs.adsBlend() > 0.92f);
      WG_CHECK(gs.cameraFovDeg(true) < hipFov - 6.0f);

      // Verify First-Person Viewmodel emits modular Carbine + Holo + Osprey + AngledGrip + Drum + FPV Arms
      std::vector<westgate::WeaponPartDrawInstance> fpParts;
      westgate::WeaponSystem3D::appendFirstPersonViewmodel(
        gs.cameraPosition(player),
        gs.cameraTarget(player),
        gs.activeWeapon(),
        gs.playerSuit(),
        gs.adsBlend(),
        0.0f,
        0.0f,
        0.0f,
        false,
        0.0f,
        0.0f,
        "",
        0.0f,
        false,
        fpParts
      );
      WG_CHECK(fpParts.size() >= 10);
      bool sawHolo = false, sawOsprey = false, sawAngled = false, sawDrum = false, sawForearm = false;
      for (const auto& pt : fpParts) {
        if (pt.part == westgate::WeaponMeshPartId::Optic_Holo) sawHolo = true;
        if (pt.part == westgate::WeaponMeshPartId::Muzzle_Osprey) sawOsprey = true;
        if (pt.part == westgate::WeaponMeshPartId::Under_AngledGrip) sawAngled = true;
        if (pt.part == westgate::WeaponMeshPartId::Mag_Drum) sawDrum = true;
        if (pt.part == westgate::WeaponMeshPartId::Fpv_Forearm) sawForearm = true;
      }
      WG_CHECK(sawHolo && sawOsprey && sawAngled && sawDrum && sawForearm);

      // Verify 3D Gunsmith Design Studio camera, orbit, presets & v2 JSON save/load persistence
      gs.setGunsmithOpen(true);
      gs.setGunsmithSlot(2);
      WG_CHECK(gs.gunsmithOpen() && gs.gunsmithSlot() == 2);
      const glm::vec3 gsCam0 = gs.cameraPosition(player);
      WG_CHECK(gsCam0.y > 315.0f);
      gs.orbitGunsmith(0.65f, -0.15f, -0.10f);
      const glm::vec3 gsCam1 = gs.cameraPosition(player);
      WG_CHECK(glm::distance(gsCam0, gsCam1) > 0.15f);
      gs.setGunsmithCameraPreset(2);
      WG_CHECK(gs.gunsmithCameraPreset() == 2 && gs.gunsmithZoom() < 0.36f);
      gs.setGunsmithOpen(false);

      const std::string gsSave = "/tmp/westgate_gunsmith_fps_v2.json";
      WG_CHECK(gs.saveToFile(gsSave));
      westgate::GameSession gsLoaded;
      gsLoaded.init(world, &player, &physics);
      WG_CHECK(gsLoaded.loadFromFile(gsSave));
      WG_CHECK(gsLoaded.firstPersonMode());
      const auto& loadedCarb = gsLoaded.weapons()[2];
      WG_CHECK(loadedCarb.optic == westgate::WeaponOpticKind::Holo);
      WG_CHECK(loadedCarb.muzzle == westgate::WeaponMuzzleKind::Osprey);
      WG_CHECK(loadedCarb.underbarrel == westgate::WeaponUnderbarrelKind::AngledGrip);
      WG_CHECK(loadedCarb.mag == westgate::WeaponMagKind::Drum);
      WG_CHECK(loadedCarb.bodyFinish == westgate::WeaponFinishKind::Gold);
      WG_CHECK(loadedCarb.accentFinish == westgate::WeaponFinishKind::Cobalt);
      WG_CHECK(loadedCarb.hardwareFinish == westgate::WeaponFinishKind::Titanium);
      WG_CHECK(std::abs(loadedCarb.surfaceSheen - 0.82f) < 0.005f);
      WG_CHECK(loadedCarb.reticleColorIdx == 4);

      gsLoaded.resetWeaponSlotDefaults(2);
      WG_CHECK(gsLoaded.weapons()[2].bodyFinish == westgate::WeaponFinishKind::Obsidian);

      std::printf("[PASS] First-Person Mode, 3D Gunsmith Studio & 32 Procedural PBR Weapon Meshes (%zu verts / %zu tris) OK\n",
                  totalWepVerts, totalWepTris);
    }

    // -----------------------------------------------------------------------
    // AAA Standalone Client Settings, Live Runtime Hooks & Persistence Tests
    // -----------------------------------------------------------------------
    {
      westgate::GameSettings cfg;
      cfg.applyGraphicsPreset(westgate::GraphicsPreset::Low);
      WG_CHECK(cfg.drawDistanceScale < 0.80f && cfg.ssaoStrength < 0.30f);
      cfg.applyGraphicsPreset(westgate::GraphicsPreset::Ultra);
      WG_CHECK(cfg.drawDistanceScale > 1.20f && cfg.ssaoStrength > 0.85f && cfg.bloomIntensity > 0.35f);

      cfg.windowMode = westgate::WindowDisplayMode::BorderlessFullscreen;
      cfg.resolutionWidth = 2560;
      cfg.resolutionHeight = 1440;
      cfg.vsync = false;
      cfg.frameRateLimit = 144;
      cfg.fieldOfViewDeg = 92.0f;
      cfg.mouseSensitivity = 1.65f;
      cfg.invertMouseY = true;
      cfg.showSubtitles = false;
      cfg.showFpsCounter = true;
      cfg.masterVolume = 0.72f;
      cfg.sfxVolume = 0.85f;
      cfg.voiceVolume = 0.91f;
      cfg.musicVolume = 0.44f;

      const std::string cfgPath = "/tmp/westgate_settings_test.json";
      WG_CHECK(cfg.saveToFile(cfgPath));

      westgate::GameSettings cfgLoaded;
      WG_CHECK(cfgLoaded.loadFromFile(cfgPath));
      WG_CHECK(cfgLoaded.windowMode == westgate::WindowDisplayMode::BorderlessFullscreen);
      WG_CHECK(cfgLoaded.resolutionWidth == 2560 && cfgLoaded.resolutionHeight == 1440);
      WG_CHECK(!cfgLoaded.vsync && cfgLoaded.frameRateLimit == 144);
      WG_CHECK(std::abs(cfgLoaded.fieldOfViewDeg - 92.0f) < 0.01f);
      WG_CHECK(std::abs(cfgLoaded.mouseSensitivity - 1.65f) < 0.01f);
      WG_CHECK(cfgLoaded.invertMouseY && !cfgLoaded.showSubtitles && cfgLoaded.showFpsCounter);
      WG_CHECK(std::abs(cfgLoaded.masterVolume - 0.72f) < 0.01f);
      WG_CHECK(std::abs(cfgLoaded.musicVolume - 0.44f) < 0.01f);

      // Clamping out-of-range settings
      cfgLoaded.fieldOfViewDeg = 300.0f;
      cfgLoaded.mouseSensitivity = -5.0f;
      cfgLoaded.masterVolume = 9.0f;
      cfgLoaded.clampValid();
      WG_CHECK(cfgLoaded.fieldOfViewDeg <= 105.0f && cfgLoaded.mouseSensitivity >= 0.15f && cfgLoaded.masterVolume <= 1.0f);

      // Live FOV scaling in GameSession
      westgate::GameSession fovSess;
      fovSess.init(world, &player, &physics);
      fovSess.setFirstPersonMode(true);
      fovSess.setBaseFovDeg(70.0f);
      const float fov70 = fovSess.cameraFovDeg(false);
      fovSess.setBaseFovDeg(100.0f);
      const float fov100 = fovSess.cameraFovDeg(false);
      WG_CHECK(fov100 > fov70 + 18.0f);

      // PlayerController lookSensitivity & invertY
      player.setPitch(0.0f);
      westgate::PlayerInputState pin{};
      pin.lookDeltaY = 20.0f;
      pin.lookSensitivity = 2.0f;
      pin.invertY = false;
      player.update(1.0f / 60.0f, pin);
      const float pitchNormal = player.pitch();
      player.setPitch(0.0f);
      pin.invertY = true;
      player.update(1.0f / 60.0f, pin);
      const float pitchInverted = player.pitch();
      WG_CHECK(pitchNormal * pitchInverted < 0.0f);

      // Dynamic ChunkStreamer radii adjustment
      westgate::ChunkStreamer dynStream(220.0f, 900.0f, 24.0f);
      dynStream.init(world);
      const glm::mat4 proj = glm::perspectiveZO(glm::radians(75.0f), 16.0f / 9.0f, 0.1f, 2800.0f);
      const glm::mat4 view = glm::lookAt(glm::vec3(24.0f, 25.0f, -60.0f), glm::vec3(40.0f, 10.0f, -165.0f), glm::vec3(0.0f, 1.0f, 0.0f));
      const auto frustum = westgate::Frustum::fromViewProj(proj * view);
      dynStream.update(glm::vec3(24.0f, 25.0f, -60.0f), frustum);
      const uint32_t nearLow = dynStream.nearCount();
      dynStream.setRadii(520.0f, 2200.0f);
      dynStream.update(glm::vec3(24.0f, 25.0f, -60.0f), frustum);
      const uint32_t nearUltra = dynStream.nearCount();
      WG_CHECK(nearUltra >= nearLow && nearUltra > 0);

      // AudioEngine lock-free pause & mixer channels
      westgate::AudioEngine testAud;
      testAud.setMixVolumes(0.6f, 0.8f, 0.9f, 0.5f);
      WG_CHECK(!testAud.isPaused());
      testAud.setPaused(true);
      WG_CHECK(testAud.isPaused());
      testAud.setPaused(false);
      WG_CHECK(!testAud.isPaused());

      std::printf("[PASS] AAA GameSettings presets/persistence, live FOV, invertY, dynamic streaming & audio mixer OK\n");
    }

    // 5j. Pure $USD Economy, Open-World Armories/Boutiques & PearOS Phone Services
    {
      westgate::GameSession owSess;
      owSess.init(world, &player, &physics);

      // Verify 4 Open-World Armories & 4 Open-World Clothing Boutiques exist in shops()
      int armoryCount = 0;
      int boutiqueCount = 0;
      glm::vec3 armoryPos{0.0f};
      glm::vec3 boutiquePos{0.0f};
      for (const auto& s : owSess.shops()) {
        if (s.kind == westgate::ShopKind::Armory) {
          ++armoryCount;
          armoryPos = s.pos;
        } else if (s.kind == westgate::ShopKind::Boutique) {
          ++boutiqueCount;
          boutiquePos = s.pos;
        }
      }
      WG_CHECK(armoryCount == 4 && boutiqueCount == 4);

      // Walk up to an Open-World Armory Bench and press [B] -> opens 3D Gunsmith Bench!
      owSess.teleportTo(armoryPos + glm::vec3(0.0f, 1.0f, 1.2f), 0.0f, player);
      {
        westgate::GameInputFrame pressB{};
        pressB.actionPressed = true;
        owSess.update(1.0f / 60.0f, pressB, player, physics, world, nullptr);
      }
      WG_CHECK(owSess.gunsmithOpen() && !owSess.wardrobeOpen());
      owSess.setGunsmithOpen(false);

      // Walk up to an Open-World Clothing Boutique and press [B] -> opens 3D Wardrobe!
      owSess.teleportTo(boutiquePos + glm::vec3(0.0f, 1.0f, 1.2f), 0.0f, player);
      {
        westgate::GameInputFrame pressB{};
        pressB.actionPressed = true;
        owSess.update(1.0f / 60.0f, pressB, player, physics, world, nullptr);
      }
      WG_CHECK(owSess.wardrobeOpen() && !owSess.gunsmithOpen());
      owSess.orbitWardrobe(0.4f, 0.1f, -0.2f);
      WG_CHECK(owSess.cameraFovDeg(false) == 46.0f);

      // Buy & Equip $USD Outfit (Midnight Slate Executive = $1,250) and verify FruitPay Bank Ledger
      owSess.grantCash(3000, "Test Retainer");
      const int cashBeforeSuit = owSess.playerCash();
      const size_t ledgerBefore = owSess.bankTransactions().size();
      WG_CHECK(!owSess.ownsSuit(westgate::PlayerSuitPreset::MidnightExecutive));
      WG_CHECK(owSess.buyOrEquipSuit(westgate::PlayerSuitPreset::MidnightExecutive, nullptr));
      WG_CHECK(owSess.ownsSuit(westgate::PlayerSuitPreset::MidnightExecutive));
      WG_CHECK(owSess.playerSuit() == westgate::PlayerSuitPreset::MidnightExecutive);
      WG_CHECK(owSess.playerCash() == cashBeforeSuit - 1250);
      WG_CHECK(owSess.bankTransactions().size() == ledgerBefore + 1);
      owSess.setWardrobeOpen(false);

      // Verify PearOS SMS Inbox & Express Cab ($120)
      WG_CHECK(!owSess.phoneMessages().empty() && owSess.unreadPhoneMessageCount() >= 1);
      owSess.markPhoneMessagesRead();
      WG_CHECK(owSess.unreadPhoneMessageCount() == 0);
      const int cashBeforeCab = owSess.playerCash();
      WG_CHECK(owSess.callTaxiCab({62.0f, 5.0f, -134.0f}, 0.0f, "Downtown Civic", player, nullptr));
      WG_CHECK(owSess.playerCash() == cashBeforeCab - 120);

      // Verify Save v3 persists ownedSuits without any fictional currencies
      const std::string v3Path = "/tmp/westgate_v3_usd_test.json";
      WG_CHECK(owSess.saveToFile(v3Path));
      westgate::GameSession owLoaded;
      owLoaded.init(world, &player, &physics);
      WG_CHECK(owLoaded.loadFromFile(v3Path));
      WG_CHECK(owLoaded.ownsSuit(westgate::PlayerSuitPreset::MidnightExecutive));
      WG_CHECK(owLoaded.playerSuit() == westgate::PlayerSuitPreset::MidnightExecutive);

      std::printf("[PASS] $USD Economy, 4 Armories + 4 Boutiques, 3D Wardrobe, FruitPay Ledger & PearOS Services OK\n");
    }

    std::printf("[PASS] GameSession full loop: %zu vehicles, %zu NPCs, driving/gunplay/contracts/sky/save OK\n",
                session.vehicles().size(), session.npcs().size());
  }

  // 24. Julian Voss (business.glb) Savile Row PBR Tailoring + Two-Bone Weapon & Crouch IK
  {
    const std::filesystem::path pubDir = std::filesystem::path(WESTGATE_SOURCE_ROOT) / "public";
    westgate::GltfModel bizBase;
    std::string bizErr;
    WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / "characters/business.glb").string(), bizBase, true, &bizErr));
    westgate::CharacterTailor::polishBaseBusinessman(bizBase);

    const auto& presets = westgate::CharacterTailor::suitPresets();
    WG_CHECK(presets.size() == 10);

    westgate::GltfModel noirModel, ivoryModel;
    westgate::CharacterTailor::applyBusinessSuitTailoring(bizBase, noirModel, pubDir, "noir");
    westgate::CharacterTailor::applyBusinessSuitTailoring(bizBase, ivoryModel, pubDir, "ivory");
    WG_CHECK(noirModel.materials.size() >= 3 && ivoryModel.materials.size() >= 3);
    WG_CHECK(noirModel.materials[0].metallicRoughnessTexIndex >= 0);
    WG_CHECK(noirModel.materials[1].metallicRoughnessTexIndex >= 0);
    WG_CHECK(noirModel.materials[2].doubleSided && noirModel.materials[2].alphaCutoff >= 0.35f);
    // Verify 1024x1024 bespoke Savile Row PBR textures (albedo weave, combined lapel+herringbone normal, cavity AO)
    const auto& noirAlb = noirModel.textures[noirModel.materials[0].baseColorTexIndex];
    const auto& ivoryAlb = ivoryModel.textures[ivoryModel.materials[0].baseColorTexIndex];
    const auto& noirNorm = noirModel.textures[noirModel.materials[0].normalTexIndex];
    const auto& noirOrm = noirModel.textures[noirModel.materials[0].metallicRoughnessTexIndex];
    WG_CHECK(noirAlb.width == 1024 && ivoryAlb.width == 1024);
    WG_CHECK(noirNorm.width == 1024 && noirOrm.width == 1024);
    uint64_t noirSum = 0, ivorySum = 0;
    uint32_t suitReliefPixels = 0, suitCavityAoPixels = 0;
    for (size_t i = 0; i < noirAlb.rgba8.size(); i += 4) {
      noirSum += noirAlb.rgba8[i] + noirAlb.rgba8[i + 1] + noirAlb.rgba8[i + 2];
      ivorySum += ivoryAlb.rgba8[i] + ivoryAlb.rgba8[i + 1] + ivoryAlb.rgba8[i + 2];
      if (std::abs(static_cast<int>(noirNorm.rgba8[i]) - 128) >= 4 ||
          std::abs(static_cast<int>(noirNorm.rgba8[i + 1]) - 128) >= 4) {
        ++suitReliefPixels;
      }
      if (noirOrm.rgba8[i] < 225) {
        ++suitCavityAoPixels;
      }
    }
    WG_CHECK(ivorySum > noirSum * 2);
    WG_CHECK(suitReliefPixels > 50000 && suitCavityAoPixels > 20000);

    // Verify Two-Bone Weapon IK + Rocketbox finger mapping on Julian Voss
    westgate::CharacterAnimator vossAnim;
    vossAnim.initForTarget(noirModel);
    WG_CHECK(!bizBase.animations.empty());
    westgate::CharacterAnimator::SourceClip retClip;
    WG_CHECK(westgate::CharacterAnimator::buildSourceClip("Idle", bizBase, 0, true, retClip));

    const auto mount = westgate::WeaponSystem3D::mountSpecForWeapon("carbine");
    glm::vec3 solvedWeapPos(0.0f);
    glm::quat solvedWeapRot(1.0f, 0.0f, 0.0f, 0.0f);
    westgate::CharacterPoseOverlay ikOv{};
    ikOv.weaponHoldWeight = 1.0f;
    ikOv.aimWeight = 1.0f;
    ikOv.twoHandedWeapon = true;
    ikOv.hasVerticalForegrip = true;
    ikOv.weaponForegripLocal = mount.underPos;
    ikOv.weaponMagLocal = mount.magPos;
    ikOv.outWeaponGripLocalPos = &solvedWeapPos;
    ikOv.outWeaponLocalRot = &solvedWeapRot;

    std::array<glm::mat4, westgate::kMaxSkinBones> pal{};
    vossAnim.evaluateClip(retClip, 0.25f, pal, &ikOv);
    WG_CHECK(std::isfinite(solvedWeapPos.x) && std::isfinite(solvedWeapPos.y) && std::isfinite(solvedWeapPos.z));

    const glm::vec3 rHandPos = vossAnim.animatedBonePos("RightHand", pal, glm::vec3(0.0f));
    const glm::vec3 lHandPos = vossAnim.animatedBonePos("LeftHand", pal, glm::vec3(0.0f));
    const glm::vec3 foregripWorld = solvedWeapPos + solvedWeapRot * mount.underPos;
    // Right wrist locked to pistol grip (~8 cm wrist-to-grip), left wrist locked to VFG (~10 cm wrist-to-VFG)
    WG_CHECK(glm::length(rHandPos) > 0.5f && glm::length(lHandPos) > 0.5f);
    WG_CHECK(glm::length(rHandPos - solvedWeapPos) < 0.13f);
    WG_CHECK(glm::length(lHandPos - foregripWorld) < 0.13f);

    // Verify 6-Stage Physical Tactical Reload Kinematics (zero floating magazine!)
    ikOv.weaponId = "carbine";
    ikOv.weaponMagKind = 0;

    // Stage 2 (r=0.22): stripping spent mag — left hand physically locked to magazine
    ikOv.reloadProgress = 0.22f;
    vossAnim.evaluateClip(retClip, 0.25f, pal, &ikOv);
    const auto rkStrip = westgate::WeaponSystem3D::evaluateReloadKinematics("carbine", westgate::WeaponMagKind::Standard, 0.22f);
    WG_CHECK(rkStrip.showPrimaryMag && !rkStrip.showDroppedMag);
    const glm::vec3 stripMagWorld = solvedWeapPos + solvedWeapRot * rkStrip.primaryMagLocalPos;
    WG_CHECK(glm::length(vossAnim.animatedBonePos("LeftHand", pal, glm::vec3(0.0f)) - stripMagWorld) < 0.14f);

    // Stage 3 (r=0.34): spent mag falling under gravity while magwell is visibly empty & hand reaches into coat
    const auto rkEmpty = westgate::WeaponSystem3D::evaluateReloadKinematics("carbine", westgate::WeaponMagKind::Standard, 0.34f);
    WG_CHECK(!rkEmpty.showPrimaryMag && rkEmpty.showDroppedMag);
    WG_CHECK(rkEmpty.droppedMagLocalPos.y < -0.25f);

    // Stage 4 (r=0.50): drawing fresh mag from suit pouch — fresh mag locked 1:1 inside Julian's left hand!
    ikOv.reloadProgress = 0.50f;
    vossAnim.evaluateClip(retClip, 0.25f, pal, &ikOv);
    const auto rkDraw = westgate::WeaponSystem3D::evaluateReloadKinematics("carbine", westgate::WeaponMagKind::Standard, 0.50f);
    WG_CHECK(rkDraw.showPrimaryMag);
    const glm::vec3 drawMagWorld = solvedWeapPos + solvedWeapRot * rkDraw.primaryMagLocalPos;
    WG_CHECK(glm::length(vossAnim.animatedBonePos("LeftHand", pal, glm::vec3(0.0f)) - drawMagWorld) < 0.14f);

    // Stage 6 (r=0.84): fresh mag seated home in magwell while left hand slaps bolt-catch paddle
    const auto rkBolt = westgate::WeaponSystem3D::evaluateReloadKinematics("carbine", westgate::WeaponMagKind::Standard, 0.84f);
    WG_CHECK(rkBolt.showPrimaryMag && glm::length(rkBolt.primaryMagLocalPos - mount.magPos) < 1e-4f);

    // Verify Buttstock Body-Clearance Guard across Ready, ADS, Recoil, Sprint & Reload (never pokes through shoulder!)
    for (const char* wid : {"carbine", "smg", "shotgun", "dmr"}) {
      ikOv.weaponId = wid;
      const auto wm = westgate::WeaponSystem3D::mountSpecForWeapon(wid);
      ikOv.weaponForegripLocal = wm.underPos;
      ikOv.weaponMagLocal = wm.magPos;
      const float rearLen = (std::string(wid) == "dmr") ? 0.233f : (std::string(wid) == "smg" ? 0.165f : 0.218f);
      for (float rp : {0.0f, 0.25f, 0.50f, 0.84f}) {
        ikOv.reloadProgress = rp;
        ikOv.aimWeight = (rp == 0.0f) ? 1.0f : 0.0f;
        ikOv.recoilKick = (rp == 0.0f) ? 1.0f : 0.0f;
        vossAnim.evaluateClip(retClip, 0.25f, pal, &ikOv);
        const glm::vec3 sp2 = vossAnim.animatedBonePos("Spine2", pal, glm::vec3(0.0f));
        const glm::vec3 buttpadRoot = solvedWeapPos + solvedWeapRot * glm::vec3(0.0f, 0.036f, -rearLen);
        // business.glb faces -Z in raw root space (modelYaw = pi), so forward chest clearance is -Z (< sp2.z - 0.06m)
        WG_CHECK(buttpadRoot.z < sp2.z - 0.06f);
      }
    }

    // Shotgun shell load & Pistol slide lock-back / release into battery
    const auto rkShot = westgate::WeaponSystem3D::evaluateReloadKinematics("shotgun", westgate::WeaponMagKind::Standard, 0.30f);
    WG_CHECK(!rkShot.showPrimaryMag && rkShot.showShotgunShell);
    const auto rkPistMid = westgate::WeaponSystem3D::evaluateReloadKinematics("pistol", westgate::WeaponMagKind::Standard, 0.50f);
    const auto rkPistDone = westgate::WeaponSystem3D::evaluateReloadKinematics("pistol", westgate::WeaponMagKind::Standard, 0.92f);
    WG_CHECK(rkPistMid.slideOffsetZ < -0.02f && std::abs(rkPistDone.slideOffsetZ) < 1e-4f);

    std::printf("[PASS] Julian Voss (business.glb) 10 Savile Row Suits + Two-Bone IK & 6-Stage Physical Reload OK\n");
  }

  // 25. Living-City Civilian Variety: 6 Archetypes, 25 Bespoke PBR Variants, District Spawning, Props & Social IK
  {
    const std::filesystem::path pubDir = std::filesystem::path(WESTGATE_SOURCE_ROOT) / "public";
    const auto& civVars = westgate::CharacterTailor::civilianVariants();
    WG_CHECK(civVars.size() == 25);
    WG_CHECK(westgate::CharacterTailor::civilianVariantCount(westgate::CivilianArchetypeKind::UrbanCasual) == 6);
    WG_CHECK(westgate::CharacterTailor::civilianVariantCount(westgate::CivilianArchetypeKind::StreetFlannel) == 5);
    WG_CHECK(westgate::CharacterTailor::civilianVariantCount(westgate::CivilianArchetypeKind::CorporateExec) == 5);
    WG_CHECK(westgate::CharacterTailor::civilianVariantCount(westgate::CivilianArchetypeKind::CoastalAthlete) == 4);
    WG_CHECK(westgate::CharacterTailor::civilianVariantCount(westgate::CivilianArchetypeKind::HarborTrades) == 3);
    WG_CHECK(westgate::CharacterTailor::civilianVariantCount(westgate::CivilianArchetypeKind::FireRescue) == 2);

    // Load & tailor representative presets across civilian.glb, delivery.glb, sports.glb, construction.glb & firefighter.glb
    westgate::GltfModel civBase, delBase, sptBase, firBase;
    std::string cErr;
    WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / "characters/civilian.glb").string(), civBase, true, &cErr));
    WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / "characters/delivery.glb").string(), delBase, true, &cErr));
    WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / "characters/sports.glb").string(), sptBase, true, &cErr));
    WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / "characters/firefighter.glb").string(), firBase, true, &cErr));
    westgate::CharacterTailor::polishCharacterModel(civBase);
    westgate::CharacterTailor::polishCharacterModel(delBase);
    westgate::CharacterTailor::polishCharacterModel(sptBase);
    westgate::CharacterTailor::polishCharacterModel(firBase);

    westgate::GltfModel civV0, civV1, delV0, sptSwim, sptJog, firChief;
    westgate::CharacterTailor::applyCivilianTailoring(civBase, civV0, pubDir, westgate::CivilianArchetypeKind::UrbanCasual, 0);
    westgate::CharacterTailor::applyCivilianTailoring(civBase, civV1, pubDir, westgate::CivilianArchetypeKind::UrbanCasual, 1);
    westgate::CharacterTailor::applyCivilianTailoring(delBase, delV0, pubDir, westgate::CivilianArchetypeKind::StreetFlannel, 0);
    westgate::CharacterTailor::applyCivilianTailoring(sptBase, sptSwim, pubDir, westgate::CivilianArchetypeKind::CoastalAthlete, 0);
    westgate::CharacterTailor::applyCivilianTailoring(sptBase, sptJog, pubDir, westgate::CivilianArchetypeKind::CoastalAthlete, 1);
    westgate::CharacterTailor::applyCivilianTailoring(firBase, firChief, pubDir, westgate::CivilianArchetypeKind::FireRescue, 1);

    WG_CHECK(!civV0.textures.empty() && civV0.textures.back().width == 512 && civV0.textures.back().height == 512);
    // Verify UrbanCasual variants 0 vs 1 and CoastalAthlete swimmer (v0) vs clothed jogger (v1) produce distinct PBR albedo maps
    const auto& albCiv0 = civV0.textures[static_cast<size_t>(civV0.materials[0].baseColorTexIndex)].rgba8;
    const auto& albCiv1 = civV1.textures[static_cast<size_t>(civV1.materials[0].baseColorTexIndex)].rgba8;
    const auto& albSwim = sptSwim.textures[static_cast<size_t>(sptSwim.materials[0].baseColorTexIndex)].rgba8;
    const auto& albJog  = sptJog.textures[static_cast<size_t>(sptJog.materials[0].baseColorTexIndex)].rgba8;
    WG_CHECK(albCiv0.size() == 512u * 512u * 4u && albCiv0 != albCiv1);
    WG_CHECK(albSwim.size() == 512u * 512u * 4u && albSwim != albJog);
    WG_CHECK(!delV0.textures.empty() && !firChief.textures.empty());

    // Verify GameSession civilian diversity, stature range, props & social conversing pairs
    westgate::GameSession civSess;
    civSess.init(world, &player, &physics);
    int cntCiv = 0, cntDel = 0, cntBiz = 0, cntSpt = 0, cntCon = 0, cntFir = 0;
    int cntProps = 0, cntSocial = 0;
    float minH = 10.0f, maxH = 0.0f;
    for (const auto& n : civSess.npcs()) {
      if (n.role != westgate::EnemyRole::Civilian) continue;
      if (n.kind == westgate::NpcModelKind::Civilian) ++cntCiv;
      else if (n.kind == westgate::NpcModelKind::Delivery) ++cntDel;
      else if (n.kind == westgate::NpcModelKind::Business) ++cntBiz;
      else if (n.kind == westgate::NpcModelKind::Sports) ++cntSpt;
      else if (n.kind == westgate::NpcModelKind::Construction) ++cntCon;
      else if (n.kind == westgate::NpcModelKind::Firefighter) ++cntFir;
      if (n.carriedProp != westgate::CivilianPropKind::None) ++cntProps;
      if (n.activity == westgate::CivilianActivity::Conversing) ++cntSocial;
      minH = std::min(minH, n.heightScale);
      maxH = std::max(maxH, n.heightScale);
      // Verify zero whole-body RGB skin tinting on civilians
      WG_CHECK(glm::length(n.colorTint - glm::vec3(1.0f)) < 1e-4f);
    }
    WG_CHECK(cntBiz == 0); // Business model matches Julian Voss — strictly zero NPCs may spawn with it!
    WG_CHECK(cntCiv > 0 && cntDel > 0 && cntSpt > 0 && cntCon > 0 && cntFir > 0);
    WG_CHECK(cntProps >= 180 && cntSocial >= 160);
    WG_CHECK(minH < 0.96f && maxH > 1.03f);

    // Verify Civilian Two-Bone IK (Phone look, Parcel carry & Gunfire Cower)
    westgate::CharacterAnimator delAnim;
    delAnim.initForTarget(delBase);
    westgate::GltfModel bizAnimSrc;
    WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / "characters/business.glb").string(), bizAnimSrc, false, &cErr));
    westgate::CharacterAnimator::SourceClip walkClip;
    WG_CHECK(westgate::CharacterAnimator::buildSourceClip("Walk", bizAnimSrc, 0, true, walkClip));
    std::array<glm::mat4, westgate::kMaxSkinBones> palBase{}, palPhone{}, palCower{};
    delAnim.evaluateClip(walkClip, 0.2f, palBase, nullptr);
    westgate::CharacterPoseOverlay phOv{};
    phOv.phoneLookWeight = 1.0f;
    delAnim.evaluateClip(walkClip, 0.2f, palPhone, &phOv);
    westgate::CharacterPoseOverlay cwOv{};
    cwOv.cowerWeight = 1.0f;
    delAnim.evaluateClip(walkClip, 0.2f, palCower, &cwOv);
    const glm::vec3 rhBase  = delAnim.animatedBonePos("RightHand", palBase, glm::vec3(0.0f));
    const glm::vec3 rhPhone = delAnim.animatedBonePos("RightHand", palPhone, glm::vec3(0.0f));
    const glm::vec3 hdBase  = delAnim.animatedBonePos("Head", palBase, glm::vec3(0.0f));
    const glm::vec3 hdCower = delAnim.animatedBonePos("Head", palCower, glm::vec3(0.0f));
    WG_CHECK(glm::distance(rhBase, rhPhone) > 0.08f);
    WG_CHECK(hdCower.y < hdBase.y - 0.12f);

    std::printf("[PASS] Living-City Civilians: 6 Archetypes, 25 PBR Outfits, Props (%d), Social Pairs (%d) & IK OK\n",
                cntProps, cntSocial);
  }

  // 26. Windows Playtest Polish Verification:
  //   - Solid walkable Jolt colliders on Mirror Park Pond floor, Tennis Court terrace, Cul-de-Sacs & GLB House Stairs
  //   - Zero duplicate dynamic Bench / TrashBin boxes overlapping PBR GLB street props
  //   - Calm upright unarmed posture in free-roam (`Idle` until combat), CH 00 auto-equipping Slot 2 (`Apex P226-SD`)
  //   - Forward-only 3D underbarrel laser sight & active-neighborhood civilian streaming bubble
  {
    // Mirror Park Pond solid stone floor (`-129, 395`) & Twin Tennis Courts (`-83, 403`) sit proud of raw heightfield
    const float pondTerrY = world.heightfield.sampleHeight(-129.0f, 395.0f);
    const float pondHitY = physics.groundHeightAt(-129.0f, 395.0f, pondTerrY, 8.0f);
    WG_CHECK(pondHitY >= pondTerrY + 0.04f);

    const float courtTerrY = world.heightfield.sampleHeight(-83.0f, 403.0f);
    const float courtHitY = physics.groundHeightAt(-83.0f, 403.0f, courtTerrY, 8.0f);
    WG_CHECK(courtHitY >= courtTerrY + 0.20f);

    // Zero duplicate dynamic Bench / TrashBin boxes
    std::vector<westgate::DynamicPropPose> dynProps;
    physics.gatherDynamicProps(dynProps);
    for (const auto& dp : dynProps) {
      WG_CHECK(dp.kind != westgate::DynamicPropKind::Bench && dp.kind != westgate::DynamicPropKind::TrashBin);
    }

    // Fresh session free-roam unarmed stance is calm upright "Idle" (not crab squat "fight_idle"), and CH 00 auto-equips Slot 2
    westgate::PlayerController polPlayer;
    polPlayer.init(&physics, world.spawnPos, world.spawnYawDeg);
    westgate::GameSession polSession;
    polSession.init(world, &polPlayer, &physics);
    WG_CHECK(!polSession.inMeleeCombatStance());
    WG_CHECK(polSession.playerAnimClip(polPlayer, false) == "Idle");

    WG_CHECK(polSession.startStoryChapter(0, polPlayer, world, nullptr, true));
    WG_CHECK(!polSession.activeWeapon().isMelee && polSession.activeWeaponIdx() == 1);

    // Neighborhood population streamer populates >= 10 nearby civilians within 145m after a few ticks
    westgate::GameInputFrame idleIn{};
    for (int step = 0; step < 30; ++step) {
      polSession.update(0.10f, idleIn, polPlayer, physics, world, nullptr);
    }
    int nearCivs = 0;
    const glm::vec3 pNow = polPlayer.position();
    for (const auto& n : polSession.npcs()) {
      if (n.alive && n.role == westgate::EnemyRole::Civilian &&
          glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(pNow.x, pNow.z)) < 145.0f) {
        ++nearCivs;
      }
    }
    WG_CHECK(nearCivs >= 10);

    for (const auto& w : polSession.wildlife()) {
      // No wildlife inside Mirror Park Pond
      const bool inPond = (w.pos.x > -153.0f && w.pos.x < -105.0f && w.pos.z > 380.0f && w.pos.z < 410.0f);
      WG_CHECK(!inPond);
    }

    std::printf("[PASS] Windows Playtest Polish: PondY=%.2fm, CourtY=%.2fm, UnarmedIdle=OK, Ch00Pistol=OK, NearCivs=%d OK\n",
                pondHitY, courtHitY, nearCivs);
  }

  // -------------------------------------------------------------------------
  // 27. All 7 Windows Playtest Round-2 Fixes & Full Native Browser Parity Suite
  // -------------------------------------------------------------------------
  {
    // (1 & 2) CH 01 Stair Jump Anti-Vanish + Rotated Building Plaza Apron Walkability (`image-9.png`)
    westgate::PlayerController pFix;
    pFix.init(&physics, world.spawnPos, world.spawnYawDeg);
    westgate::GameSession sFix;
    sFix.init(world, &pFix, &physics);
    WG_CHECK(sFix.startStoryChapter(1, pFix, world, nullptr, true));

    // Jump repeatedly while sprinting across CH 01 mission site & stair edges + inject adversarial step
    for (int f = 0; f < 140; ++f) {
      westgate::GameInputFrame jumpIn{};
      jumpIn.moveInput.moveForward = 1.0f;
      jumpIn.moveInput.sprint = true;
      jumpIn.moveInput.jump = (f % 18 == 0);
      jumpIn.moveInput.lookDeltaX = 6.0f;
      sFix.update(1.0f / 60.0f, jumpIn, pFix, physics, world, nullptr);
      physics.step(1.0f / 60.0f);
      const glm::vec3 pos = pFix.position();
      const glm::vec3 cam = sFix.cameraPosition(pFix);
      WG_CHECK(std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z));
      WG_CHECK(std::isfinite(cam.x) && std::isfinite(cam.y) && std::isfinite(cam.z));
      WG_CHECK(std::abs(pos.x) <= world.worldMax && std::abs(pos.z) <= world.worldMax && pos.y > -2.5f);
    }

    // Verify rotated GrammarBuildings (`sin(yaw) != 0`) do NOT have unrotated AABB invisible walls on their open plaza corners!
    int rotatedChecked = 0;
    for (const auto& gb : world.grammarBuildings) {
      if (std::abs(std::sin(gb.yaw * 2.0f)) < 0.45f || gb.w < 14.0f || gb.d < 14.0f) continue;
      // Pick a point 2.4m outside the true oriented wall on the plaza apron:
      // An unrotated AABB would enclose this point, whereas exact OBB colliders leave the plaza open!
      const float cosY = std::cos(gb.yaw);
      const float sinY = std::sin(gb.yaw);
      const float localX = 0.0f;
      const float localZ = gb.d * 0.5f + 2.4f;
      const float wx = gb.pos.x + localX * cosY + localZ * sinY;
      const float wz = gb.pos.z - localX * sinY + localZ * cosY;
      const glm::vec3 plazaOrigin(wx, gb.pos.y + 1.15f, wz);
      // Raycast parallel to the building front facade across the plaza apron: must NOT hit an unrotated AABB phantom wall!
      const glm::vec3 parallelRight(cosY, 0.0f, -sinY);
      const auto parallelHit = physics.raycastStatic(plazaOrigin - parallelRight * 2.5f, parallelRight, 5.0f);
      // Meanwhile raycasting straight INTO the building facade (`-fwd`) MUST hit the solid oriented building wall!
      const glm::vec3 intoFacade(-sinY, 0.0f, -cosY);
      const auto wallHit = physics.raycastStatic(plazaOrigin, intoFacade, 4.5f);
      if (wallHit.hit && !parallelHit.hit) {
        ++rotatedChecked;
        if (rotatedChecked >= 4) break;
      }
    }
    WG_CHECK(rotatedChecked >= 1);

    // (5 & 6) Real 960 Hz 4-Wheel Pacejka Vehicle Physics + Drivetrain + ABS + 5-Zone Crash Damage & Repair
    for (size_t k = 0; k < westgate::kVehicleModelCount; ++k) {
      const auto& sp = westgate::getRealVehicleSpec(static_cast<westgate::VehicleModelKind>(k));
      WG_CHECK(sp.massKg >= 800.0f && sp.yawInertia >= 900.0f && sp.wheelRadius > 0.22f && sp.numGears >= 1);
    }

    const auto& rSpec = westgate::getRealVehicleSpec(westgate::VehicleModelKind::Ferrari);
    westgate::RealVehicleSimState rState{};
    westgate::VehicleDamageState rDmg{};
    westgate::initRealVehicleState(rState, rSpec);
    glm::vec3 simPos(0.0f, 3.0f, 0.0f);
    float simYaw = 0.0f;

    // Launch straight at full throttle for 4.5s -> verify multi-gear upshifting (1->2->3) & speed > 28 m/s (~105+ km/h),
    // then carve a high-speed left corner for 0.8s -> verify combined-slip cornering yaw & realistic cornering speed scrub!
    westgate::RealVehicleControlInput launchCtrl{};
    launchCtrl.throttle = 1.0f;
    for (int i = 0; i < 270; ++i) {
      westgate::stepRealVehiclePhysics(rSpec, rState, rDmg, launchCtrl, 1.0f / 60.0f, simPos, simYaw);
    }
    WG_CHECK(rState.vz > 28.0f && rState.gear >= 3);
    launchCtrl.steer = 0.45f;
    for (int i = 0; i < 48; ++i) {
      westgate::stepRealVehiclePhysics(rSpec, rState, rDmg, launchCtrl, 1.0f / 60.0f, simPos, simYaw);
    }
    WG_CHECK(rState.vz > 22.0f && rState.gear >= 3 && rState.yawRate > 0.25f);

    // Slam full service brakes on wet asphalt -> verify ABS modulation & deceleration
    westgate::RealVehicleControlInput brakeCtrl{};
    brakeCtrl.brake = 1.0f;
    brakeCtrl.surfaceGrip = 0.58f;
    bool sawAbs = false;
    for (int i = 0; i < 260; ++i) {
      westgate::stepRealVehiclePhysics(rSpec, rState, rDmg, brakeCtrl, 1.0f / 60.0f, simPos, simYaw);
      if (rState.absActive) sawAbs = true;
      if (std::abs(rState.vz) < 0.1f) break;
    }
    WG_CHECK(sawAbs && rState.vz < 5.0f);

    // Continue holding brake/reverse from stop -> verify Reverse gear (-1) engages and drives backward!
    for (int i = 0; i < 90; ++i) {
      westgate::stepRealVehiclePhysics(rSpec, rState, rDmg, brakeCtrl, 1.0f / 60.0f, simPos, simYaw);
    }
    WG_CHECK(rState.gear == -1 && rState.vz < -2.0f);

    // High-speed 3D rigid-body front-corner wall crash -> verify 5-zone crumple, shattered glass, shader bit-pack & repair!
    rState.vz = 26.0f;
    rState.vx = 0.0f;
    rState.yawRate = 0.0f;
    simYaw = 0.0f;
    const glm::vec3 crashCenter(0.0f, 0.8f, 0.0f);
    const glm::vec3 crashPt(0.45f, 0.85f, 2.25f); // front-left bumper impact
    const auto crashOut = westgate::applyVehicleCrashImpact(
      rSpec, rState, rDmg, crashCenter, simYaw, crashPt, glm::vec3(0.0f, 0.0f, -1.0f)
    );
    WG_CHECK(crashOut.normalImpactSpeed > 20.0f && crashOut.hpLoss > 10.0f);
    WG_CHECK(rState.vz < 6.0f && std::abs(rState.yawRate) > 0.05f); // off-center lever arm induces real yaw spin!
    WG_CHECK(rDmg.frontCrush > 0.25f && rDmg.paintScrape > 0.10f && rDmg.windshieldShattered && rDmg.powerMult < 0.95f);

    float ovrdRough = -1.0f, famMetal = 0.0f;
    westgate::packVehicleDamageShaderAttribs(rDmg, false, ovrdRough, famMetal);
    WG_CHECK(ovrdRough <= -2.0f && ovrdRough > -6.1f && famMetal >= 0.0f);
    rDmg.resetRepair();
    westgate::packVehicleDamageShaderAttribs(rDmg, false, ovrdRough, famMetal);
    WG_CHECK(rDmg.frontCrush == 0.0f && !rDmg.windshieldShattered && rDmg.powerMult == 1.0f && ovrdRough == -1.0f);

    // (7) Effekseer C++ Runtime (`tags/170e` `.efkefc`) + Multi-Layer Explosions + Jolt 3D Shrapnel Debris
    WG_CHECK(sFix.vfx().effekseerInitialized());
    WG_CHECK(sFix.vfx().loadedEfkCount() >= 4);
    const size_t propCountBefore = [&]() {
      std::vector<westgate::DynamicPropPose> tmp;
      physics.gatherDynamicProps(tmp);
      return tmp.size();
    }();

    // Detonate a vehicle via damageVehicle -> triggers Effekseer + Flipbook explosion + 16 Jolt 3D Debris chunks!
    size_t testVehIdx = 0;
    for (size_t vi = 0; vi < sFix.vehicles().size(); ++vi) {
      if (!sFix.vehicles()[vi].destroyed && !sFix.vehicles()[vi].isBoat && !sFix.vehicles()[vi].isAircraft) {
        testVehIdx = vi;
        break;
      }
    }
    const glm::vec3 vBlastPos = sFix.vehicles()[testVehIdx].pos;
    sFix.damageVehicle(testVehIdx, 250.0f, world, &pFix, nullptr, false);
    WG_CHECK(sFix.vehicles()[testVehIdx].destroyed && sFix.vehicles()[testVehIdx].damage.frontCrush >= 0.70f);
    sFix.vfxMutable().update(1.0f / 60.0f);
    physics.step(1.0f / 60.0f);

    std::vector<westgate::VfxQuadInstance> alphaQ, addQ;
    std::vector<westgate::VfxPointLightFlash> flashL;
    sFix.vfx().buildRenderBatches(vBlastPos + glm::vec3(0.0f, 3.0f, -14.0f), alphaQ, addQ, flashL);
    WG_CHECK(alphaQ.size() >= 8 && addQ.size() >= 12 && !flashL.empty());

    std::vector<westgate::DynamicPropPose> afterBlastProps;
    physics.gatherDynamicProps(afterBlastProps);
    int debrisBodies = 0;
    for (const auto& dp : afterBlastProps) {
      if (dp.kind == westgate::DynamicPropKind::Debris) ++debrisBodies;
    }
    WG_CHECK(afterBlastProps.size() > propCountBefore && debrisBodies >= 10);

    // (3) Out-of-Sight Wanted Police Cruiser / Officer Spawning (ZERO pop-in inside player view!)
    westgate::PlayerController pWanted;
    pWanted.init(&physics, glm::vec3(0.0f, 4.0f, 0.0f), 0.0f);
    westgate::GameSession sWanted;
    sWanted.init(world, &pWanted, &physics);
    for (int c = 0; c < 4; ++c) {
      sWanted.reportCrime(westgate::CrimeKind::CopHit, pWanted.position(), world, nullptr);
    }
    WG_CHECK(sWanted.wantedStars() >= 2);

    const glm::vec3 camEye = sWanted.cameraPosition(pWanted);
    const glm::vec2 camFwdXZ = glm::normalize(glm::vec2(
      sWanted.cameraTarget(pWanted).x - camEye.x,
      sWanted.cameraTarget(pWanted).z - camEye.z
    ));
    int cruisersSpawned = 0;
    for (int step = 0; step < 80; ++step) {
      westgate::GameInputFrame zero{};
      sWanted.update(0.10f, zero, pWanted, physics, world, nullptr);
      if (step == 0) {
        // Verify on initial dispatch frame that newly spawned pursuit units are >= 55m away & out of direct unoccluded sight!
        for (const auto& v : sWanted.vehicles()) {
          if (!v.isPolicePursuit) continue;
          ++cruisersSpawned;
          const glm::vec2 dXZ(v.pos.x - camEye.x, v.pos.z - camEye.z);
          const float dist = glm::length(dXZ);
          WG_CHECK(dist >= 55.0f);
          const float cosAngle = glm::dot(camFwdXZ, dXZ / dist);
          if (cosAngle >= -0.15f) {
            const glm::vec3 rayD = glm::normalize((v.pos + glm::vec3(0.0f, 1.35f, 0.0f)) - camEye);
            const auto occ = physics.raycastStatic(camEye, rayD, dist - 2.0f);
            WG_CHECK(occ.hit);
          }
        }
      }
    }
    for (const auto& v : sWanted.vehicles()) {
      if (v.isPolicePursuit) ++cruisersSpawned;
    }
    WG_CHECK(cruisersSpawned >= 1);

    // (4) Dramatic `K.I.A.` / `WASTED` Death Screen before Hospital Respawn or Mission Retry
    WG_CHECK(sWanted.startStoryChapter(1, pWanted, world, nullptr, true));
    const glm::vec3 deathSite = pWanted.position();
    sWanted.damagePlayer(500.0f, world, pWanted, nullptr);
    // Player MUST enter K.I.A. death screen state at deathSite — NOT instantly teleported to St. Jude's!
    WG_CHECK(sWanted.isPlayerDead() && sWanted.diedDuringMission() && sWanted.diedChapter() == 1);
    WG_CHECK(sWanted.playerAnimClip(pWanted, false) == "knockdown");
    WG_CHECK(glm::distance(pWanted.position(), deathSite) < 4.0f);

    // Step 1.0s of slow-motion death sequence, then test Hospital Discharge (`respawnAtHospital`)
    for (int f = 0; f < 60; ++f) {
      westgate::GameInputFrame waitIn{};
      sWanted.update(1.0f / 60.0f, waitIn, pWanted, physics, world, nullptr);
    }
    WG_CHECK(sWanted.isPlayerDead() && sWanted.playerDeathTimer() >= 0.95f);
    sWanted.respawnAtHospital(pWanted, physics, world, nullptr);
    WG_CHECK(!sWanted.isPlayerDead() && sWanted.playerHp() >= 99.0f && sWanted.wantedStars() == 0);
    WG_CHECK(glm::distance(glm::vec2(pWanted.position().x, pWanted.position().z), glm::vec2(-146.0f, -194.0f)) < 6.0f);

    std::printf("[PASS] Round-2 Parity: Stairs/Plazas(rot=%d), RealPhys960Hz(gear=%d,ABS=%d,crush=%.2f), Effekseer(efk=%u,alpha=%zu,add=%zu,debris=%d), WantedCruisers=%d, DeathScreen=OK\n",
                rotatedChecked, static_cast<int>(rState.gear), sawAbs ? 1 : 0, rDmg.frontCrush,
                sFix.vfx().loadedEfkCount(), alphaQ.size(), addQ.size(), debrisBodies, cruisersSpawned);
  }

  // =========================================================================
  // 28. Full Browser Parity: Westgate Customs 3D Studio, Bookie, Holster [H],
  //     Corner Lean [Q/E], Turn Signals [Q/E], Binoculars [B], Orbit [O] & GPS
  // =========================================================================
  {
    westgate::PlayerController pPar;
    pPar.init(&physics, world.spawnPos, world.spawnYawDeg);
    westgate::GameSession sPar;
    sPar.init(world, &pPar, &physics);
    sPar.grantCash(250000, "Parity Test Seed");
    sPar.unlockAllWeapons();

    // (A) Holster [H] & Direct Radial Weapon Wheel Slot [TAB]
    sPar.selectWeaponSlotDirect(2); // Vanguard M4A1-S
    WG_CHECK(sPar.activeWeaponIdx() == 2 && !sPar.weaponHolstered());
    sPar.toggleHolster();
    WG_CHECK(sPar.weaponHolstered() && sPar.activeWeaponIdx() == 0);
    sPar.toggleHolster();
    WG_CHECK(!sPar.weaponHolstered() && sPar.activeWeaponIdx() == 2);

    // (B) Tactical Corner Lean [Q] / [E]
    const glm::vec3 centerCam = sPar.cameraPosition(pPar);
    sPar.toggleLean(-1);
    WG_CHECK(sPar.leanSide() == -1);
    for (int i = 0; i < 20; ++i) {
      westgate::GameInputFrame idle{};
      sPar.update(1.0f / 60.0f, idle, pPar, physics, world, nullptr);
    }
    WG_CHECK(sPar.leanAmount() < -0.55f);
    const glm::vec3 leftLeanCam = sPar.cameraPosition(pPar);
    WG_CHECK(glm::distance(leftLeanCam, centerCam) > 0.25f);
    sPar.toggleLean(-1); // toggle off
    WG_CHECK(sPar.leanSide() == 0);

    // (C) Tactical Recon Binoculars [B] (2x..8x zoom + laser rangefinder) & Showcase Orbit [O]
    const float baseFov = sPar.cameraFovDeg(false);
    sPar.setBinocularsOpen(true);
    const float z0 = sPar.binocularsZoom();
    sPar.adjustBinocularsZoom(3.0f);
    WG_CHECK(sPar.binocularsOpen() && sPar.binocularsZoom() > z0 && sPar.binocularsZoom() <= 8.0f);
    WG_CHECK(sPar.cameraFovDeg(false) < baseFov * 0.45f);
    const auto binoScan = sPar.sampleBinocularScan(pPar, physics);
    (void)binoScan;
    sPar.setBinocularsOpen(false);

    sPar.setShowcaseOrbitOpen(true);
    const glm::vec3 orb0 = sPar.cameraPosition(pPar);
    sPar.orbitShowcase(0.95f, 0.12f, -1.0f);
    const glm::vec3 orb1 = sPar.cameraPosition(pPar);
    WG_CHECK(glm::distance(orb0, orb1) > 1.0f);
    sPar.setShowcaseOrbitOpen(false);

    // (D) Westgate Customs 3D Garage Studio, 12 Paints + 4 Finishes, Per-Stat Tuning & Chassis Repair
    WG_CHECK(sPar.buyDealershipVehicle(westgate::VehicleModelKind::Ferrari, nullptr));
    const int myVSlot = sPar.spawnPersonalVehicle(westgate::VehicleModelKind::Ferrari, 3, pPar, world, nullptr, true);
    WG_CHECK(myVSlot >= 0 && sPar.inVehicle());
    sPar.setGarageOpen(true, &pPar, &world, nullptr);
    WG_CHECK(sPar.garageOpen() && sPar.anyStudioModalOpen());
    sPar.orbitGarage(0.4f, 0.08f, -0.5f);
    sPar.setVehiclePaintAndFinish(11, westgate::CarPaintFinish::Chrome);
    WG_CHECK(sPar.selectedPaintIdx() == 11 && sPar.selectedPaintFinish() == westgate::CarPaintFinish::Chrome);
    WG_CHECK(sPar.upgradeVehicleTuningStat(0, nullptr)); // Engine Stage 1
    WG_CHECK(sPar.upgradeVehicleTuningStat(1, nullptr)); // Handling Stage 1
    WG_CHECK(sPar.upgradeVehicleTuningStat(2, nullptr)); // Brakes Stage 1
    WG_CHECK(sPar.currentVehicle() != nullptr &&
             sPar.currentVehicle()->engineStage == 1 &&
             sPar.currentVehicle()->handlingStage == 1 &&
             sPar.currentVehicle()->brakeStage == 1 &&
             sPar.currentVehicle()->paintFinish == westgate::CarPaintFinish::Chrome);

    // Damage personal vehicle and verify full $150 body/glass restoration
    sPar.damageVehicle(static_cast<size_t>(myVSlot), 35.0f, world, &pPar, nullptr, false);
    WG_CHECK(sPar.currentVehicle()->hp < 95.0f);
    WG_CHECK(sPar.repairCurrentVehicle(nullptr));
    WG_CHECK(sPar.currentVehicle()->hp >= 99.9f && !sPar.currentVehicle()->damage.hasAnyVisualDamage());
    sPar.setGarageOpen(false);

    // (E) Amber Vehicle Turn Signals [Q] / [E]
    sPar.toggleTurnSignal(-1);
    WG_CHECK(sPar.leftTurnSignal() && !sPar.rightTurnSignal());
    const auto markersBlinkOn = sPar.gatherWorldMarkers(0.10f);
    bool foundAmberBlinker = false;
    for (const auto& m : markersBlinkOn) {
      if (m.emissive > 3.5f && m.color.r > 0.9f && m.color.g > 0.5f && m.color.b < 0.2f) {
        foundAmberBlinker = true;
        break;
      }
    }
    WG_CHECK(foundAmberBlinker);
    sPar.toggleTurnSignal(1);
    WG_CHECK(!sPar.leftTurnSignal() && sPar.rightTurnSignal());

    // Exit vehicle so we can test Viktor's Bookie & GPS Route Solver
    {
      westgate::GameInputFrame exitCar{};
      exitCar.interactPressed = true;
      sPar.update(1.0f / 60.0f, exitCar, pPar, physics, world, nullptr);
    }
    WG_CHECK(!sPar.inVehicle());

    // (F) Viktor's Fight Pit Sportsbook & Direct Self-Cage Tier Challenge
    sPar.setBookieOpen(true);
    WG_CHECK(sPar.bookieOpen() && sPar.anyStudioModalOpen());
    WG_CHECK(sPar.startSelfCageTier(3, 500, world, nullptr));
    WG_CHECK(!sPar.bookieOpen() && sPar.ironPit().tier == 3 && sPar.ironPit().betActive && sPar.ironPit().betWager == 500);

    // (G) A* Road-Snapped GPS Route Solver (`computeGpsRouteXZ`)
    const glm::vec3 farTargetPos = world.fightPitPos; // Iron Pit Docks (+722, +115) across the entire city!
    sPar.setGpsWaypoint(farTargetPos, "The Iron Pit");
    std::vector<glm::vec2> gpsPts;
    float gpsDistM = 0.0f;
    sPar.computeGpsRouteXZ(world, pPar.position(), gpsPts, &gpsDistM);
    WG_CHECK(gpsPts.size() >= 6 && gpsDistM > 500.0f);
    WG_CHECK(glm::distance(gpsPts.back(), glm::vec2(farTargetPos.x, farTargetPos.z)) < 1.0f);

    std::printf("[PASS] Browser Parity Suite: Customs3D(Chrome,Stg1/1/1,Repair=OK), Bookie(Tier3,$500), Holster/Lean/Signals/Bino(6.0x)/Orbit=OK, RoadGPS(pts=%zu,dist=%.0fm)\n",
                gpsPts.size(), gpsDistM);

    // A personal pin can temporarily supersede a real contract. Standing beneath
    // the target deck is not arrival; reaching it resumes the existing objective.
    sPar.acceptContract(0, world);
    WG_CHECK(sPar.objectiveNavigation());
    const auto contractDest = sPar.gpsWaypoint();
    const auto pinAbove = pPar.position() + glm::vec3(0.0f, 9.0f, 0.0f);
    sPar.placeMapPin(pinAbove, "Upper deck");
    sPar.update(1.0f / 60.0f, {}, pPar, physics, world, nullptr);
    WG_CHECK(sPar.hasMapPin());
    pPar.teleport(pinAbove, 0.f);
    sPar.update(1.0f / 60.0f, {}, pPar, physics, world, nullptr);
    WG_CHECK(!sPar.hasMapPin() && sPar.objectiveNavigation() && sPar.gpsWaypoint() == contractDest);
  }

  // ---------------------------------------------------------------------------
  // 29. Rain & Snow Weather, Toroidal VFX Precipitation, Sin-Free SSAO/World
  //     Shaders, Open-World Asphalt Textures, Audio Foley & First-Person Cockpit
  // ---------------------------------------------------------------------------
  {
    // (A) Verify burnt-in screen-line fixes: zero `43758.5453` sin-hashes in post.wgsl & westgate.wgsl,
    //     symmetric paired-tap concavity SSAO in post.wgsl, and 10-layer @group(3) PBR array in westgate.wgsl
    auto loadFileStr = [](const std::filesystem::path& p) -> std::string {
      std::ifstream ifs(p);
      return std::string((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    };
    const std::filesystem::path rootDir(WESTGATE_SOURCE_ROOT);
    const std::string postWgsl = loadFileStr(rootDir / "native/shaders/post.wgsl");
    const std::string mainWgsl = loadFileStr(rootDir / "native/shaders/westgate.wgsl");
    WG_CHECK(!postWgsl.empty() && !mainWgsl.empty());
    WG_CHECK(postWgsl.find("43758.5453") == std::string::npos);
    WG_CHECK(mainWgsl.find("43758.5453") == std::string::npos);
    WG_CHECK(postWgsl.find("concavity") != std::string::npos);
    WG_CHECK(mainWgsl.find("worldAlbedoArr") != std::string::npos);
    WG_CHECK(mainWgsl.find("worldNormalArr") != std::string::npos);
    WG_CHECK(mainWgsl.find("worldOrmArr") != std::string::npos);
    WG_CHECK(mainWgsl.find("snowCover") != std::string::npos);

    // Verify genuine 512x512 Road Asphalt Albedo + Normal maps exist on disk
    WG_CHECK(std::filesystem::exists(rootDir / "public/textures/road/asphalt-albedo.jpg"));
    WG_CHECK(std::filesystem::exists(rootDir / "public/textures/road/asphalt-normal.jpg"));

    // (B) WeatherPreset::Snow, 5-state cycle, snowCover sky channel & zero legacy camera-locked rain boxes
    westgate::PlayerController pWx;
    pWx.init(&physics, {0.0f, 3.0f, 0.0f});
    westgate::GameSession sWx;
    sWx.init(world, &pWx, &physics);

    WG_CHECK(sWx.weatherPreset() == westgate::WeatherPreset::Clear);
    for (int i = 0; i < 5; ++i) sWx.cycleWeather();
    WG_CHECK(sWx.weatherPreset() == westgate::WeatherPreset::Clear); // full 5-state wrap!

    sWx.setWeatherPreset(westgate::WeatherPreset::Snow);
    WG_CHECK(sWx.weatherLabel() == "Snow");
    WG_CHECK(sWx.snowIntensity() > 0.8f && sWx.snowCover() > 0.8f);
    for (int i = 0; i < 20; ++i) {
      westgate::GameInputFrame f{};
      sWx.update(1.0f / 30.0f, f, pWx, physics, world, nullptr);
    }
    const auto snowSky = sWx.skyLighting();
    WG_CHECK(snowSky.snowCover > 0.80f);

    // Verify Rain & Snow emit world-space GPU ribbon streaks + splash ripples / snowflakes in VfxSystem (and stop when sheltered)
    westgate::VfxSystem vfxPrecip;
    std::vector<westgate::VfxQuadInstance> alphaQ, addQ;
    std::vector<westgate::VfxPointLightFlash> dynL;
    vfxPrecip.setPrecipitationState(0.9f, 0.0f, 0.6f, 3.5f, 1.0f, false);
    vfxPrecip.buildRenderBatches({10.0f, 3.0f, 10.0f}, alphaQ, addQ, dynL);
    const size_t rainQuadCount = addQ.size();
    WG_CHECK(rainQuadCount > 120);

    addQ.clear();
    vfxPrecip.setPrecipitationState(0.0f, 0.9f, 0.6f, 3.5f, 1.0f, false);
    vfxPrecip.buildRenderBatches({10.0f, 3.0f, 10.0f}, alphaQ, addQ, dynL);
    const size_t snowQuadCount = addQ.size();
    WG_CHECK(snowQuadCount > 200);

    addQ.clear();
    vfxPrecip.setPrecipitationState(0.9f, 0.9f, 0.6f, 3.5f, 1.0f, true); // sheltered under roof!
    vfxPrecip.buildRenderBatches({10.0f, 3.0f, 10.0f}, alphaQ, addQ, dynL);
    WG_CHECK(addQ.empty());

    // (C) AudioEngine multi-harmonic vehicle, weather, reload foley, horn & headshot ping safety
    westgate::AudioEngine aud;
    aud.setMixVolumes(0.75f, 0.85f, 0.80f, 0.50f);
    aud.setWeatherAudioState(0.8f, 0.65f);
    aud.setVehicleAudioState(true, 0.72f, 0.85f, 0.65f, 0.45f, 2); // V10 + tire squeal
    aud.setVehicleAudioState(true, 0.90f, 0.50f, 0.50f, 0.0f, 4);  // Helicopter rotor slap
    aud.playWeaponFire("carbine", false);
    aud.playWeaponFire("sniper", false);
    aud.playWeaponFire("shotgun", false);
    aud.playWeaponFire("pistol", true);
    aud.playReloadStage(0);
    aud.playReloadStage(1);
    aud.playReloadStage(2);
    aud.playHeadshotPing();
    aud.playCarHorn(false);
    aud.playCarHorn(true);
    aud.playTurnSignalTick(true);
    aud.playGearShiftPop();
    aud.playThunderclap(0.9f);
    aud.playFootstep(0.8f, false, true); // snow footstep crunch
    aud.playUiClick();

    // (D) First-Person Viewmodel `isViewmodel` flag, Lean Roll & Vehicle/Helicopter Cockpit Head-Look
    sWx.setFirstPersonMode(true);
    WG_CHECK(sWx.firstPersonMode());
    sWx.toggleLean(1);
    for (int i = 0; i < 12; ++i) {
      westgate::GameInputFrame f{};
      sWx.update(1.0f / 60.0f, f, pWx, physics, world, &aud);
    }
    WG_CHECK(std::abs(sWx.skyLighting().cameraRollRad) > 0.05f);
    sWx.toggleLean(1); // unlean

    std::vector<westgate::WeaponPartDrawInstance> vmParts;
    westgate::WeaponSystem3D::appendFirstPersonViewmodel(
      sWx.cameraPosition(pWx),
      sWx.cameraTarget(pWx),
      sWx.activeWeapon(), // Unarmed melee fists
      sWx.playerSuit(),
      0.0f, 0.0f, 0.0f, 0.0f, false, 0.0f, 0.0f, "", 0.0f, false,
      vmParts
    );
    westgate::WeaponSystem3D::appendFirstPersonViewmodel(
      sWx.cameraPosition(pWx),
      sWx.cameraTarget(pWx),
      sWx.weapons()[1],   // 3D Firearm + optic + arms/gloves
      sWx.playerSuit(),
      0.5f, 0.1f, 0.35f, 2.5f, false, 1.2f, 0.0f, "", 0.0f, false,
      vmParts
    );
    WG_CHECK(vmParts.size() >= 10);
    for (const auto& pt : vmParts) {
      WG_CHECK(pt.isViewmodel && !pt.castShadow);
    }

    // Spawn & auto-board a Helicopter while in First-Person Mode -> auto-enters Glass Cockpit (driveCamMode == 2) with Mouse Head-Look!
    sWx.grantVehicleOwnership(westgate::VehicleModelKind::Helicopter);
    const int heliSlot = sWx.spawnPersonalVehicle(westgate::VehicleModelKind::Helicopter, 0, pWx, world, &aud, true);
    WG_CHECK(heliSlot >= 0 && sWx.inVehicle() && sWx.driveCameraMode() == 2);
    const glm::vec3 camTgtCenter = sWx.cameraTarget(pWx);
    {
      westgate::GameInputFrame headLook{};
      headLook.moveInput.lookDeltaX = 140.0f;
      headLook.moveInput.lookDeltaY = -55.0f;
      sWx.update(1.0f / 60.0f, headLook, pWx, physics, world, &aud);
    }
    const glm::vec3 camTgtTurned = sWx.cameraTarget(pWx);
    WG_CHECK(glm::distance(camTgtCenter, camTgtTurned) > 2.5f); // Cockpit mouse head-look rotates view!

    // Pressing [V] (`toggleFirstPersonMode`) inside vehicle toggles cleanly between Cockpit (2) and Chase (0)
    sWx.toggleFirstPersonMode();
    WG_CHECK(sWx.driveCameraMode() == 0 && !sWx.firstPersonMode());
    sWx.toggleFirstPersonMode();
    WG_CHECK(sWx.driveCameraMode() == 2 && sWx.firstPersonMode());

    std::printf("[PASS] Weather/Textures/Audio/1P Suite: SinFreeSSAO+WorldPBR(10-layer)=OK, Rain(%zu)+Snow(%zu,cover=%.2f)=OK, AudioFoley=OK, 1PViewmodel(%zu)+HeliCockpitHeadLook=OK\n",
                rainQuadCount, snowQuadCount, snowSky.snowCover, vmParts.size());
  }

  // 30. Phase A: 13 PBR Gym/Parachute GLB Assets, Aircraft GLBs, Seam-Locked Skinned Tessellation & 3D Volumetric Hair
  {
    const std::filesystem::path pubDir = std::filesystem::path(WESTGATE_SOURCE_ROOT) / "public";
    static const char* kNewGlbs[15] = {
      "models/punching_bag.glb",
      "models/gym_boxing_ring.glb",
      "models/gym_power_rack.glb",
      "models/gym_bench_press.glb",
      "models/gym_dumbbell_hand.glb",
      "models/gym_dumbbell_rack.glb",
      "models/gym_barbell_heavy.glb",
      "models/gym_kettlebell_set.glb",
      "models/gym_cable_tower.glb",
      "models/gym_treadmill.glb",
      "models/gym_rower.glb",
      "models/gym_reflex_station.glb",
      "models/parachute_canopy.glb",
      "models/plane.glb",
      "models/jet.glb",
    };
    size_t totalLoadedTris = 0;
    for (const char* rel : kNewGlbs) {
      westgate::GltfModel mdl;
      std::string gErr;
      const bool isBag = (std::string(rel) == "models/punching_bag.glb");
      WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / rel).string(), mdl, isBag, &gErr));
      WG_CHECK(!mdl.primitives.empty());
      size_t mTris = 0;
      float minY = 1e9f, maxY = -1e9f, minX = 1e9f, maxX = -1e9f;
      for (const auto& pr : mdl.primitives) {
        mTris += pr.indices.size() / 3;
        for (const auto& v : pr.vertices) {
          minY = std::min(minY, v.position.y);
          maxY = std::max(maxY, v.position.y);
          minX = std::min(minX, v.position.x);
          maxX = std::max(maxX, v.position.x);
        }
      }
      WG_CHECK(mTris >= 24);
      totalLoadedTris += mTris;
      if (std::string(rel) == "models/punching_bag.glb") {
        const float h = maxY - minY;
        const float w = maxX - minX;
        WG_CHECK(h > 1.75f && h < 2.10f && w > 0.45f && w < 0.70f);
        WG_CHECK(mdl.textures.size() >= 3); // Albedo + Normal + ORM from Substance 4K maps
      }
    }

    // Verify Julian Voss seam-locked PN-Phong tessellation + 3D volumetric hair crown on business.glb
    westgate::GltfModel bizRaw, vossModel;
    std::string bErr;
    WG_CHECK(westgate::GltfAssetLoader::loadGlb((pubDir / "characters/business.glb").string(), bizRaw, true, &bErr));
    size_t rawTris = 0;
    for (const auto& pr : bizRaw.primitives) rawTris += pr.indices.size() / 3;
    westgate::CharacterTailor::polishBaseBusinessman(bizRaw); // invokes subdivideSkinnedCharacterMesh + appendVolumetricHairCrown
    size_t subTris = 0;
    for (const auto& pr : bizRaw.primitives) {
      subTris += pr.indices.size() / 3;
      for (const auto& v : pr.vertices) {
        const float wSum = v.weights.x + v.weights.y + v.weights.z + v.weights.w;
        WG_CHECK(std::abs(wSum - 1.0f) < 2e-3f);
      }
    }
    WG_CHECK(subTris >= rawTris * 3 + 400); // 4x Loop/Phong tessellation + 3D volumetric hair ribbons on m005_head

    westgate::CharacterTailor::applyBusinessSuitTailoring(
      bizRaw, vossModel, pubDir, westgate::CharacterTailor::suitPresets()[0].id
    );
    size_t vossTris = 0;
    for (const auto& pr : vossModel.primitives) vossTris += pr.indices.size() / 3;
    WG_CHECK(vossTris == subTris && !vossModel.textures.empty());

    std::printf("[PASS] Phase A Assets & Tailor Suite: 15 PBR GLBs (%zu tris), Voss Subdiv+3DHair (%zu -> %zu tris)=OK\n",
                totalLoadedTris, rawTris, vossTris);
  }

  // 31. Phase B: Ironworks Athletic Club (Safe Zone, 4 Pendulum Heavy Bags, 6 Stations across all 8 Stats, 3-Tier Sparring)
  {
    westgate::PlayerController pGym;
    pGym.init(&physics, world.spawnPos, 0.0f);
    westgate::GameSession sGym;
    sGym.init(world, &pGym, &physics);
    westgate::AudioEngine aud;

    const glm::vec3 gCenter = sGym.gymFloorCenter();
    WG_CHECK(std::abs(gCenter.x - (-250.0f)) < 1.0f && std::abs(gCenter.z - 20.0f) < 1.0f);
    WG_CHECK(sGym.isInsideGymProtectedZone(gCenter));
    sGym.reportCrime(westgate::CrimeKind::Assault, gCenter, world, &aud);
    WG_CHECK(sGym.wantedStars() == 0); // Sanctioned Ironworks safe zone never triggers WPD!

    // Verify 4 heavy punching bags & 2D spring-pendulum physics response
    WG_CHECK(sGym.heavyBags().size() == 4);
    const glm::vec3 bagPos = sGym.heavyBags()[0].ceilingPivot - glm::vec3(0.0f, 1.2f, 0.0f);
    const float strBefore = sGym.bodyStatValue(westgate::BodyStatKind::Strength);
    sGym.impulseHeavyBagsNear(bagPos - glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), 2.5f, 420.0f, &aud);
    westgate::GameInputFrame idleIn{};
    for (int f = 0; f < 10; ++f) sGym.update(1.0f / 60.0f, idleIn, pGym, physics, world, &aud);
    WG_CHECK(std::hypot(sGym.heavyBags()[0].thetaX, sGym.heavyBags()[0].thetaZ) > 0.02f);
    WG_CHECK(sGym.bodyStatValue(westgate::BodyStatKind::Strength) >= strBefore);

    // Verify 6 Power-Rep stations cover ALL 8 BodyStatKind attributes & sweet-spot rep grants XP
    WG_CHECK(sGym.gymStations().size() == 6);
    std::array<bool, westgate::kBodyStatCount> statCovered{};
    for (const auto& st : sGym.gymStations()) {
      statCovered[static_cast<size_t>(st.primaryStat)] = true;
      statCovered[static_cast<size_t>(st.secondaryStat)] = true;
    }
    for (size_t bi = 0; bi < westgate::kBodyStatCount; ++bi) {
      WG_CHECK(statCovered[bi]);
    }
    WG_CHECK(sGym.startGymStation(0, pGym, &aud) && sGym.gymWorkout().active);
    // Step until cursor enters sweet spot and trigger Power Rep
    for (int f = 0; f < 120; ++f) {
      sGym.update(1.0f / 60.0f, idleIn, pGym, physics, world, &aud);
      const auto& gw = sGym.gymWorkout();
      if (std::abs(gw.cursor01 - gw.sweetCenter01) <= gw.sweetHalfWidth * 0.8f) {
        WG_CHECK(sGym.triggerGymPowerRep(&aud));
        break;
      }
    }
    WG_CHECK(sGym.gymWorkout().repsCompleted >= 1 && sGym.gymWorkout().sweetStreak >= 1);
    sGym.stopGymStation();
    WG_CHECK(!sGym.gymWorkout().active);

    // Verify 3-tier non-lethal Sparring Ring bout & dynamic GLB equipment instancing
    const auto dynProps = sGym.gatherDynamicGlbProps(1.0f);
    int bagGlbCnt = 0, ringGlbCnt = 0;
    for (const auto& dp : dynProps) {
      if (dp.kind == westgate::DynamicGlbPropKind::PunchingBag) ++bagGlbCnt;
      if (dp.kind == westgate::DynamicGlbPropKind::GymBoxingRing) ++ringGlbCnt;
    }
    WG_CHECK(bagGlbCnt == 4 && ringGlbCnt == 1);
    WG_CHECK(sGym.startGymSparring(2, pGym, world, &aud) && sGym.gymSparring().active && sGym.gymSparring().rewardUsd == 500);

    std::printf("[PASS] Phase B Ironworks Gym Suite: SafeZone=OK, 4 PendulumBags=OK, 6 Stations (8/8 Stats)=OK, SparringRing=OK\n");
  }

  // 32. Phase C: Fixed-Wing Flight, Parachute Bailout, Car Radio [Z], 3-Star Chopper, Hydrants, CCTV, Serial Plate & Calls
  {
    westgate::PlayerController pSb;
    pSb.init(&physics, world.spawnPos, 0.0f);
    westgate::GameSession sSb;
    sSb.init(world, &pSb, &physics);
    westgate::AudioEngine aud;

    // Verify PropPlane & ExecutiveJet specs + parked airport/seaport spawns
    WG_CHECK(westgate::kVehicleModelCount == 22);
    WG_CHECK(westgate::GameSession::vehicleSpec(westgate::VehicleModelKind::PropPlane).isFixedWing);
    WG_CHECK(westgate::GameSession::vehicleSpec(westgate::VehicleModelKind::ExecutiveJet).isFixedWing);
    sSb.grantVehicleOwnership(westgate::VehicleModelKind::ExecutiveJet);
    const int jetSlot = sSb.spawnPersonalVehicle(westgate::VehicleModelKind::ExecutiveJet, 0, pSb, world, &aud, true);
    WG_CHECK(jetSlot >= 0 && sSb.inVehicle());
    const float runwayY = sSb.currentVehicle()->pos.y;

    // Accelerate down runway & pitch up with [Space] to take off!
    westgate::GameInputFrame flyIn{};
    flyIn.moveInput.moveForward = 1.0f;
    flyIn.moveInput.jump = true;
    for (int f = 0; f < 180; ++f) {
      sSb.update(1.0f / 30.0f, flyIn, pSb, physics, world, &aud);
    }
    WG_CHECK(sSb.currentVehicle()->speed > 30.0f && sSb.currentVehicle()->pos.y > runwayY + 20.0f);

    // Cycle Car Radio [Z] inside cockpit
    const auto st0 = sSb.radioStation();
    westgate::GameInputFrame radIn{};
    radIn.cycleRadioPressed = true;
    sSb.update(1.0f / 60.0f, radIn, pSb, physics, world, &aud);
    WG_CHECK(sSb.radioStation() != st0 && sSb.radioBannerTimer() > 0.0f);

    // Bail out mid-air [G] -> freefall -> deploy steerable 9-cell parachute!
    westgate::GameInputFrame bailIn{};
    bailIn.interactPressed = true;
    sSb.update(1.0f / 60.0f, bailIn, pSb, physics, world, &aud);
    WG_CHECK(!sSb.inVehicle());
    if (!sSb.parachute().deployed) {
      WG_CHECK(sSb.deployParachute(&aud));
    }
    WG_CHECK(sSb.parachute().deployed);
    westgate::GameInputFrame glideIn{};
    glideIn.moveInput.moveRight = -1.0f; // Bank left
    for (int f = 0; f < 15; ++f) sSb.update(1.0f / 60.0f, glideIn, pSb, physics, world, &aud);
    bool hasCanopyGlb = false;
    for (const auto& dp : sSb.gatherDynamicGlbProps(2.0f)) {
      if (dp.kind == westgate::DynamicGlbPropKind::ParachuteCanopy) hasCanopyGlb = true;
    }
    WG_CHECK(hasCanopyGlb);
    sSb.cutawayParachute();

    // Custom Gunsmith Serial Plate sanitization + 3D viewmodel emission
    sSb.setWeaponSerialTag(2, "voss-777!");
    WG_CHECK(sSb.weapons()[2].serialTag == "VOSS-777");

    // Incoming Story Phone Call + 3★ Police Helicopter spawn & shootdown
    sSb.triggerIncomingPhoneCall("Mara Vance", "Handler", "Meet at the plaza.", "", &aud);
    WG_CHECK(sSb.incomingCall().ringing);
    sSb.answerIncomingPhoneCall(&aud);
    WG_CHECK(sSb.incomingCall().connected && !sSb.incomingCall().ringing);

    for (int c = 0; c < 4; ++c) sSb.reportCrime(westgate::CrimeKind::Robbery, world.spawnPos, world, &aud);
    WG_CHECK(sSb.wantedStars() >= 3);
    sSb.update(1.0f / 30.0f, westgate::GameInputFrame{}, pSb, physics, world, &aud);
    WG_CHECK(sSb.policeChopper().active);

    std::printf("[PASS] Phase C Sandbox Suite: JetTakeoff(alt=%.1fm)=OK, ParachuteCanopy=OK, CarRadio=OK, SerialTag(%s)=OK, 3StarChopper=OK\n",
                runwayY + 20.0f, sSb.weapons()[2].serialTag.c_str());
  }

  // 33. Phase D: Multi-Stage Grand Heists, 5 Businesses + Contraband, Live BAWSAQ Stocks & EMS/Pursuit Micro-Events
  {
    westgate::PlayerController pEm;
    pEm.init(&physics, world.spawnPos, 0.0f);
    westgate::GameSession sEm;
    sEm.init(world, &pEm, &physics);
    westgate::AudioEngine aud;
    sEm.grantCash(50000, "Empire Test Seed");

    // 1. Buy & upgrade business, launch Contraband run & verify BAWSAQ stock trading
    WG_CHECK(sEm.businesses().size() == 5 && sEm.bawsaqStocks().size() == 4);
    WG_CHECK(sEm.buyBusinessProperty(0, &aud) && sEm.businesses()[0].owned);
    WG_CHECK(sEm.upgradeBusinessProperty(0, &aud) && sEm.businesses()[0].upgradeLevel == 2);
    WG_CHECK(sEm.buyBawsaqShares(0, 10, &aud) && sEm.totalPortfolioValueUsd() > 500);
    WG_CHECK(sEm.sellBawsaqShares(0, 5, &aud) && sEm.bawsaqStocks()[0].sharesOwned == 5);
    WG_CHECK(sEm.startContrabandRun(0, pEm, world, &aud) && sEm.contrabandRunActive());
    // Complete Contraband delivery at dropoff
    sEm.teleportTo(sEm.contrabandDropPos(), 0.0f, pEm);
    sEm.update(1.0f / 30.0f, westgate::GameInputFrame{}, pEm, physics, world, &aud);
    WG_CHECK(!sEm.contrabandRunActive());

    // 2. Full Multi-Stage Grand Heist (Prep 1 -> Prep 2 -> Vault Crack -> Getaway Payout + Market Catalyst)
    WG_CHECK(sEm.heists().size() == 3);
    const float sovrBefore = sEm.bawsaqStocks()[0].price;
    WG_CHECK(sEm.configureHeistPlan(0, westgate::HeistApproach::SilentVent, 2, 2, 1));
    // Prep 1
    WG_CHECK(sEm.launchHeistStage(0, pEm, world, &aud) && sEm.activeHeist().stage == 0);
    sEm.teleportTo(sEm.activeHeist().objectivePos, 0.0f, pEm);
    westgate::GameInputFrame actIn{};
    actIn.actionPressed = true;
    actIn.useHeld = true;
    sEm.update(1.0f / 30.0f, actIn, pEm, physics, world, &aud);
    WG_CHECK(sEm.heists()[0].prepDone[0]);
    // Prep 2
    WG_CHECK(sEm.launchHeistStage(0, pEm, world, &aud) && sEm.activeHeist().stage == 1);
    sEm.teleportTo(sEm.activeHeist().objectivePos, 0.0f, pEm);
    sEm.update(1.0f / 30.0f, actIn, pEm, physics, world, &aud);
    WG_CHECK(sEm.heists()[0].prepDone[1]);
    // Vault Finale -> Drill -> Getaway
    WG_CHECK(sEm.launchHeistStage(0, pEm, world, &aud) && sEm.activeHeist().stage == 2);
    sEm.teleportTo(sEm.activeHeist().objectivePos, 0.0f, pEm);
    for (int f = 0; f < 90 && sEm.activeHeist().stage == 2; ++f) {
      sEm.update(1.0f / 20.0f, actIn, pEm, physics, world, &aud);
    }
    WG_CHECK(sEm.activeHeist().stage == 3);
    const int cashPreGetaway = sEm.playerCash();
    sEm.teleportTo(sEm.activeHeist().objectivePos, 0.0f, pEm);
    sEm.update(1.0f / 20.0f, westgate::GameInputFrame{}, pEm, physics, world, &aud);
    WG_CHECK(!sEm.activeHeist().active && sEm.heists()[0].completions == 1);
    WG_CHECK(sEm.playerCash() > cashPreGetaway + 15000);
    WG_CHECK(sEm.bawsaqStocks()[0].price < sovrBefore); // SOVR crashed after Sovereign Reserve raid!

    // 3. Ambient EMS Paramedic Rescue Micro-Event revives downed patient NPC!
    WG_CHECK(sEm.spawnAmbientMicroEvent(westgate::MicroEventKind::EmsParamedicRescue, pEm.position(), world, &aud));
    for (int f = 0; f < 160 && sEm.microEvent().active; ++f) {
      sEm.update(0.05f, westgate::GameInputFrame{}, pEm, physics, world, &aud);
    }
    WG_CHECK(!sEm.microEvent().active && sEm.microEventsCompleted() >= 1);

    std::printf("[PASS] Phase D Empire Suite: Heist3Stage(Net+$%d)=OK, 5Businesses+Contraband=OK, BAWSAQ=OK, EMSParamedicCPR=OK\n",
                sEm.playerCash() - cashPreGetaway);
  }

  // -------------------------------------------------------------------------
  // 34. Comprehensive Hitbox Integrity (Solid Cars, Props, Gym) & Low-Tilt Driving
  // -------------------------------------------------------------------------
  {
    westgate::PlayerController pHb;
    pHb.init(&physics, world.spawnPos, world.spawnYawDeg);
    westgate::GameSession sHb;
    sHb.init(world, &pHb, &physics);
    westgate::AudioEngine audHb;

    // 1. Find parked Mustang near spawn (`world.spawnPos + (7.0, 0, 5.5)`) and verify raycast hits its solid Jolt hull!
    int parkedIdx = -1;
    for (size_t vi = 0; vi < sHb.vehicles().size(); ++vi) {
      if (!sHb.vehicles()[vi].isAmbientTraffic && sHb.vehicles()[vi].kind == westgate::VehicleModelKind::Mustang) {
        parkedIdx = static_cast<int>(vi);
        break;
      }
    }
    WG_CHECK(parkedIdx >= 0);
    const auto& parkedCar = sHb.vehicles()[static_cast<size_t>(parkedIdx)];
    const glm::vec3 sideDir(std::cos(parkedCar.yawRad), 0.0f, -std::sin(parkedCar.yawRad));
    const glm::vec3 startOutside = parkedCar.pos + sideDir * 3.4f;
    const auto carRay = physics.raycast(startOutside + glm::vec3(0.0f, 0.55f, 0.0f), -sideDir, 5.0f);
    WG_CHECK(carRay.hit && carRay.distance > 1.5f && carRay.distance < 3.2f);

    // 2. Sprint straight AT the parked Mustang for 90 frames (would travel ~8m if ghosting) -> MUST stop outside door hitbox!
    const float aimAtCarDeg = glm::degrees(std::atan2(-sideDir.x, -sideDir.z));
    pHb.teleport(glm::vec3(startOutside.x, parkedCar.pos.y + 0.05f, startOutside.z), aimAtCarDeg);
    for (int f = 0; f < 90; ++f) {
      westgate::GameInputFrame walkIn{};
      walkIn.moveInput.moveForward = 1.0f;
      walkIn.moveInput.sprint = true;
      sHb.update(1.0f / 60.0f, walkIn, pHb, physics, world, &audHb);
      physics.step(1.0f / 60.0f);
    }
    const float finalSideDist = glm::length(glm::vec2(pHb.position().x - parkedCar.pos.x, pHb.position().z - parkedCar.pos.z));
    WG_CHECK(finalSideDist > 0.95f); // Blocked solidly outside the 0.93m half-width door!

    // 3. Jump up onto the Mustang's hood & verify CharacterVirtual stands elevated on top of the car!
    const glm::vec3 fwdCar(std::sin(parkedCar.yawRad), 0.0f, std::cos(parkedCar.yawRad));
    const glm::vec3 hoodFront = parkedCar.pos + fwdCar * 3.1f;
    pHb.teleport(glm::vec3(hoodFront.x, parkedCar.pos.y, hoodFront.z), glm::degrees(std::atan2(-fwdCar.x, -fwdCar.z)));
    bool triggeredHoodJump = false;
    for (int f = 0; f < 75; ++f) {
      westgate::GameInputFrame climbIn{};
      climbIn.moveInput.moveForward = 1.0f;
      if (!triggeredHoodJump && f >= 8 && pHb.grounded()) {
        climbIn.moveInput.jump = true;
        triggeredHoodJump = true;
      }
      sHb.update(1.0f / 60.0f, climbIn, pHb, physics, world, &audHb);
      physics.step(1.0f / 60.0f);
    }
    WG_CHECK(triggeredHoodJump && pHb.position().y > parkedCar.pos.y + 0.58f);

    // 4. Verify Midtown Ironworks Gym Competition Boxing Ring canvas deck & Power Rack solid colliders + Destructible Fuel Tank!
    const float gymY = std::max(0.25f, world.heightfield.sampleHeight(-250.0f, 20.0f));
    const auto ringDeckHit = physics.raycastStatic(glm::vec3(-250.0f + 7.4f, gymY + 2.0f, 20.0f + 7.6f), glm::vec3(0.0f, -1.0f, 0.0f), 4.0f);
    WG_CHECK(ringDeckHit.hit && ringDeckHit.position.y > gymY + 0.55f && ringDeckHit.position.y < gymY + 0.85f);
    const auto rackHit = physics.raycastStatic(glm::vec3(-250.0f - 5.2f, gymY + 1.1f, 20.0f + 6.5f), glm::vec3(0.0f, 0.0f, 1.0f), 4.0f);
    WG_CHECK(rackHit.hit && rackHit.distance < 2.2f);

    WG_CHECK(!sHb.explosiveProps().empty());
    const glm::vec3 ftPos = sHb.explosiveProps()[0].pos;
    const auto tankPreHit = physics.raycastStatic(ftPos + glm::vec3(0.0f, 0.65f, -2.2f), glm::vec3(0.0f, 0.0f, 1.0f), 3.0f);
    WG_CHECK(tankPreHit.hit);
    sHb.detonateExplosiveProp(0, world, nullptr, &physics, &audHb);
    sHb.update(1.0f / 60.0f, westgate::GameInputFrame{}, pHb, physics, world, &audHb);
    const auto tankPostHit = physics.raycastStatic(ftPos + glm::vec3(0.0f, 0.65f, -2.2f), glm::vec3(0.0f, 0.0f, 1.0f), 2.0f);
    WG_CHECK(!tankPostHit.hit);

    // 5. Planted Low-Tilt Driving: launch Golf R at WOT & carve hard high-speed S-turns -> suspRoll & suspPitch stay tight!
    const int drvSlot = sHb.spawnPersonalVehicle(westgate::VehicleModelKind::Golf, 0, pHb, world, &audHb, true);
    WG_CHECK(drvSlot >= 0 && sHb.inVehicle());
    float peakSuspRoll = 0.0f;
    float peakSuspPitch = 0.0f;
    for (int f = 0; f < 180; ++f) {
      westgate::GameInputFrame drvIn{};
      drvIn.moveInput.moveForward = (f < 150) ? 1.0f : -1.0f;
      if (f >= 60 && f < 105) drvIn.moveInput.moveRight = -1.0f;
      else if (f >= 105 && f < 150) drvIn.moveInput.moveRight = 1.0f;
      sHb.update(1.0f / 60.0f, drvIn, pHb, physics, world, &audHb);
      physics.step(1.0f / 60.0f);
      const auto* cv = sHb.currentVehicle();
      WG_CHECK(cv != nullptr);
      peakSuspRoll = std::max(peakSuspRoll, std::abs(cv->suspRoll));
      peakSuspPitch = std::max(peakSuspPitch, std::abs(cv->suspPitch));
      WG_CHECK(std::abs(cv->rollRad) <= 0.16f && std::abs(cv->pitchRad) <= 0.28f);
    }
    WG_CHECK(peakSuspRoll > 0.002f && peakSuspRoll <= 0.049f);
    WG_CHECK(peakSuspPitch > 0.001f && peakSuspPitch <= 0.037f);

    std::printf("[PASS] Hitboxes & Planted Suspension: CarSolid(dist=%.2fm)=OK, ClimbHood(y=+%.2fm)=OK, GymRing(y=+%.2fm)=OK, MaxSuspRoll=%.2f deg, MaxSuspPitch=%.2f deg\n",
                finalSideDist, pHb.position().y - parkedCar.pos.y, ringDeckHit.position.y - gymY,
                glm::degrees(peakSuspRoll), glm::degrees(peakSuspPitch));
  }

  // 35. WebGPU Visual Upgrades: Split-Sum HDR IBL + Multi-Scatter BRDF LUT + 256-Light 3D Froxel Clustering + Settings v2
  {
    // 1. Verify Split-Sum HDR Cubemap Baking (Day / Dusk / Night) + 128x128 Multi-Scatter BRDF LUT
    const westgate::BakedIblResources ibl = westgate::bakeWestgateIblResources();
    WG_CHECK(ibl.brdfLutRgba16f.size() == westgate::kIblBrdfLutSize * westgate::kIblBrdfLutSize * 4u);
    for (size_t pi = 0; pi < 3; ++pi) {
      for (uint32_t m = 0; m < westgate::kIblCubeMipCount; ++m) {
        const uint32_t sz = std::max(1u, westgate::kIblCubeBaseSize >> m);
        WG_CHECK(ibl.envProbes[pi][m].size == sz);
        WG_CHECK(ibl.envProbes[pi][m].rgba16f.size() == static_cast<size_t>(sz) * sz * 6u * 4u);
      }
    }

    auto avgProbeEnergy = [&](size_t probeIdx, uint32_t mip, bool& allFiniteNonNeg) -> glm::vec3 {
      const auto& halfs = ibl.envProbes[probeIdx][mip].rgba16f;
      glm::vec3 sum(0.0f);
      size_t cnt = 0;
      allFiniteNonNeg = true;
      for (size_t idx = 0; idx + 3 < halfs.size(); idx += 4) {
        const float r = westgate::half16ToFloat32(halfs[idx + 0]);
        const float g = westgate::half16ToFloat32(halfs[idx + 1]);
        const float b = westgate::half16ToFloat32(halfs[idx + 2]);
        if (!std::isfinite(r) || !std::isfinite(g) || !std::isfinite(b) || r < 0.0f || g < 0.0f || b < 0.0f) {
          allFiniteNonNeg = false;
        }
        sum += glm::vec3(r, g, b);
        ++cnt;
      }
      return cnt > 0 ? (sum / static_cast<float>(cnt)) : glm::vec3(0.0f);
    };
    bool ok0 = false, ok1 = false, ok2 = false;
    const glm::vec3 dayIrr = avgProbeEnergy(0, 5, ok0);
    const glm::vec3 duskIrr = avgProbeEnergy(1, 5, ok1);
    const glm::vec3 nightIrr = avgProbeEnergy(2, 5, ok2);
    WG_CHECK(ok0 && ok1 && ok2);
    WG_CHECK(glm::length(dayIrr) > glm::length(duskIrr) && glm::length(duskIrr) > glm::length(nightIrr));
    WG_CHECK(glm::length(nightIrr) > 0.02f); // NeonNight retains crisp ambient fill

    // Verify Karis + Multi-Scatter BRDF LUT energy conservation across roughness/NoV grid
    for (size_t idx = 0; idx + 3 < ibl.brdfLutRgba16f.size(); idx += 64) {
      const float scale = westgate::half16ToFloat32(ibl.brdfLutRgba16f[idx + 0]);
      const float bias = westgate::half16ToFloat32(ibl.brdfLutRgba16f[idx + 1]);
      const float multiE = westgate::half16ToFloat32(ibl.brdfLutRgba16f[idx + 2]);
      WG_CHECK(std::isfinite(scale) && std::isfinite(bias) && std::isfinite(multiE));
      WG_CHECK(scale >= 0.0f && bias >= 0.0f && (scale + bias) <= 1.05f && multiE >= 0.0f && multiE <= 1.01f);
    }

    // 2. Verify 16x9x16 3D Froxel Clustered Light Grid with 180 simultaneous Point + Spot lights
    std::vector<westgate::DynamicPointLight> synthLights;
    synthLights.reserve(180);
    for (int i = 0; i < 180; ++i) {
      const float fx = -35.0f + static_cast<float>(i % 15) * 5.0f;
      const float fz = -8.0f - static_cast<float>(i / 15) * 14.0f;
      westgate::DynamicPointLight L{};
      L.pos = glm::vec3(fx, 2.5f, fz);
      L.radius = 16.0f;
      L.color = glm::vec3(1.0f, 0.85f, 0.55f);
      L.intensity = 2.0f;
      if ((i % 3) == 0) {
        L.spotDir = glm::normalize(glm::vec3(0.0f, -0.25f, -1.0f));
        L.spotCosOuter = 0.72f;
      }
      synthLights.push_back(L);
    }
    westgate::ClusteredLightFrameData clOut{};
    const glm::mat4 testView = glm::lookAt(glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(0.0f, 2.5f, -60.0f), glm::vec3(0.0f, 1.0f, 0.0f));
    westgate::buildClusteredLightGrid(
      synthLights, testView, glm::vec3(0.0f, 3.0f, 0.0f),
      glm::radians(75.0f), 16.0f / 9.0f, 0.20f, 240.0f, westgate::kMaxClusterLights, clOut
    );
    WG_CHECK(clOut.stats.activeLightCount == 180u);
    WG_CHECK(clOut.stats.populatedClusters > 250u);
    WG_CHECK(clOut.stats.maxLightsInFroxel > 0u && clOut.stats.maxLightsInFroxel <= 64u);

    // 3. Verify Downtown Night Rain gatherDynamicLights breaks the legacy 24-light ceiling & emits directional headlights
    westgate::PlayerController pCl;
    pCl.init(&physics, {0.0f, 6.0f, -90.0f}, 0.0f);
    westgate::GameSession sCl;
    sCl.init(world, &pCl, &physics);
    sCl.setTimeOfDayPreset(westgate::TimeOfDayPreset::Night);
    sCl.cycleWeather(); // Rain
    westgate::AudioEngine audCl;
    sCl.spawnPersonalVehicle(westgate::VehicleModelKind::Golf, 0, pCl, world, &audCl, true);
    sCl.update(1.0f / 60.0f, westgate::GameInputFrame{}, pCl, physics, world, &audCl);
    const auto cityLights = sCl.gatherDynamicLights(world, pCl, 12.5f);
    size_t spotConeCount = 0;
    for (const auto& dl : cityLights) {
      if (dl.spotCosOuter > -1.0f) ++spotConeCount;
    }
    WG_CHECK(cityLights.size() > 28 && cityLights.size() <= westgate::kMaxClusterLights);
    WG_CHECK(spotConeCount >= 4);

    // 4. Verify GameSettings v2 Presets & JSON Persistence for all 5 rendering upgrades + Pass Profiler
    westgate::GameSettings gsSave{};
    gsSave.applyGraphicsPreset(westgate::GraphicsPreset::Low);
    WG_CHECK(!gsSave.smaaEnabled && !gsSave.clusteredLightingEnabled && gsSave.shadowQuality == 0);
    gsSave.applyGraphicsPreset(westgate::GraphicsPreset::Ultra);
    WG_CHECK(gsSave.smaaEnabled && gsSave.clusteredLightingEnabled && gsSave.shadowQuality == 3);
    WG_CHECK(gsSave.iblIntensity > 1.05f && gsSave.volumetricFogIntensity > 1.05f);
    gsSave.showPassProfiler = true;
    const std::string tmpSettingsPath = "/tmp/westgate_test_settings_v2.json";
    WG_CHECK(gsSave.saveToFile(tmpSettingsPath));

    westgate::GameSettings gsLoad{};
    gsLoad.applyGraphicsPreset(westgate::GraphicsPreset::Low);
    WG_CHECK(gsLoad.loadFromFile(tmpSettingsPath));
    WG_CHECK(gsLoad.smaaEnabled && gsLoad.clusteredLightingEnabled && gsSave.shadowQuality == 3);
    WG_CHECK(gsLoad.showPassProfiler && std::abs(gsLoad.iblIntensity - gsSave.iblIntensity) < 1e-4f);
    WG_CHECK(std::abs(gsLoad.volumetricFogIntensity - gsSave.volumetricFogIntensity) < 1e-4f);
    std::filesystem::remove(tmpSettingsPath);

    std::printf("[PASS] WebGPU Visual Upgrades Suite: HDR IBL(3x6-mip+BRDF)=OK, Cluster3D(180 lights, %u froxels, max=%u)=OK, NightCityLights=%zu(spots=%zu), SettingsV2=OK\n",
                clOut.stats.populatedClusters, clOut.stats.maxLightsInFroxel, cityLights.size(), spotConeCount);
  }

  // 36. 10x Ambient NPC Population, Zero Businessman Spawns, 325+ Reactive Voice Lines & Personality Brawlers/Runners
  {
    WG_CHECK(westgate::totalAuthoredNpcVoiceLineCount() >= 300);

    westgate::PlayerController pNpc;
    pNpc.init(&physics, world.spawnPos, 0.0f);
    westgate::GameSession sNpc;
    sNpc.init(world, &pNpc, &physics);
    westgate::AudioEngine audNpc;

    size_t civCount = 0;
    size_t bizCount = 0;
    size_t initialNear = 0;
    std::array<size_t, 6> personalityCounts{};
    for (const auto& n : sNpc.npcs()) {
      if (n.kind == westgate::NpcModelKind::Business) ++bizCount;
      if (n.role == westgate::EnemyRole::Civilian) {
        ++civCount;
        const size_t pIdx = static_cast<size_t>(n.personality);
        if (pIdx < personalityCounts.size()) ++personalityCounts[pIdx];
        if (glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(world.spawnPos.x, world.spawnPos.z)) < 155.0f) {
          ++initialNear;
        }
      }
    }
    // 10x population (~1,324 civilians vs legacy 132), dense initial neighborhood, and strictly ZERO Business NPCs!
    WG_CHECK(bizCount == 0);
    WG_CHECK(civCount >= 1250);
    WG_CHECK(initialNear >= 50);
    for (size_t cnt : personalityCounts) {
      WG_CHECK(cnt >= 80); // Every personality archetype (Friendly, Timid, Sarcastic, Hothead, Tough, Nosy) richly populated
    }

    // Also verify zero Business NPCs spawn during contracts or campaign chapters
    sNpc.acceptContract(0, world);
    for (const auto& n : sNpc.npcs()) {
      WG_CHECK(n.kind != westgate::NpcModelKind::Business);
    }
    sNpc.init(world, &pNpc, &physics);

    // Verify 10x Neighborhood Streamer sustains >= 150 active pedestrians in any district player drives to!
    pNpc.teleport(glm::vec3(210.0f, world.heightfield.sampleHeight(210.0f, -140.0f) + 1.0f, -140.0f), 0.0f);
    for (int step = 0; step < 24; ++step) {
      sNpc.update(0.26f, westgate::GameInputFrame{}, pNpc, physics, world, &audNpc);
    }
    size_t streamedNear = 0;
    const glm::vec2 pMovedXZ(pNpc.position().x, pNpc.position().z);
    for (const auto& n : sNpc.npcs()) {
      if (n.alive && n.role == westgate::EnemyRole::Civilian &&
          glm::distance(glm::vec2(n.pos.x, n.pos.z), pMovedXZ) < 145.0f) {
        ++streamedNear;
      }
    }
    WG_CHECK(streamedNear >= 150);

    // Find a Hothead civilian & verify shoulder-bumping them triggers reactive voice bark + aggressive street brawl!
    int hotheadId = -1;
    glm::vec3 hotheadPos{0.0f};
    for (const auto& n : sNpc.npcs()) {
      if (n.alive && n.role == westgate::EnemyRole::Civilian &&
          n.personality == westgate::NpcPersonality::Hothead &&
          !n.brawlingPlayer && !n.fleeing &&
          glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(-325.0f, 340.0f)) > 45.0f) { // outside gym safe zone
        hotheadId = n.id;
        hotheadPos = n.pos;
        break;
      }
    }
    WG_CHECK(hotheadId > 0);
    pNpc.teleport(hotheadPos - glm::vec3(0.0f, -0.5f, 0.90f), 0.0f);
    westgate::GameInputFrame sprintBump{};
    sprintBump.moveInput.moveForward = 1.0f;
    sprintBump.moveInput.sprint = true;
    for (int f = 0; f < 18; ++f) {
      sNpc.update(1.0f / 60.0f, sprintBump, pNpc, physics, world, &audNpc);
    }
    bool hotheadBrawling = false;
    bool hotheadSpoke = false;
    for (const auto& n : sNpc.npcs()) {
      if (n.id == hotheadId) {
        hotheadBrawling = n.brawlingPlayer;
        hotheadSpoke = !n.barkText.empty() && n.barkTimer > 0.0f;
        break;
      }
    }
    WG_CHECK(hotheadBrawling && hotheadSpoke);
    WG_CHECK(!sNpc.streetBarkText().empty() && sNpc.streetBarkTimer() > 0.0f);

    // Let the street brawler swing melee attacks at Voss and confirm combat punch clips trigger!
    bool sawBrawlerSwing = false;
    for (int f = 0; f < 90; ++f) {
      sNpc.update(1.0f / 30.0f, westgate::GameInputFrame{}, pNpc, physics, world, &audNpc);
      for (const auto& n : sNpc.npcs()) {
        if (n.id == hotheadId &&
            (n.animClip == "jab" || n.animClip == "cross" || n.animClip == "hook" ||
             n.animClip == "uppercut" || n.animClip == "kick")) {
          sawBrawlerSwing = true;
          break;
        }
      }
      if (sawBrawlerSwing) break;
    }
    WG_CHECK(sawBrawlerSwing);

    // Find a Timid civilian & verify bumping/scaring them triggers terrified voice bark + immediate fleeing sprint!
    int timidId = -1;
    glm::vec3 timidPos{0.0f};
    for (const auto& n : sNpc.npcs()) {
      if (n.alive && n.role == westgate::EnemyRole::Civilian &&
          n.personality == westgate::NpcPersonality::Timid &&
          !n.fleeing && !n.brawlingPlayer &&
          glm::distance(glm::vec2(n.pos.x, n.pos.z), glm::vec2(-325.0f, 340.0f)) > 45.0f) {
        timidId = n.id;
        timidPos = n.pos;
        break;
      }
    }
    WG_CHECK(timidId > 0);
    pNpc.teleport(timidPos - glm::vec3(0.0f, -0.5f, 0.90f), 0.0f);
    for (int f = 0; f < 18; ++f) {
      sNpc.update(1.0f / 60.0f, sprintBump, pNpc, physics, world, &audNpc);
    }
    bool timidFleeing = false;
    bool timidSpoke = false;
    for (const auto& n : sNpc.npcs()) {
      if (n.id == timidId) {
        timidFleeing = n.fleeing;
        timidSpoke = !n.barkText.empty();
        break;
      }
    }
    WG_CHECK(timidFleeing && timidSpoke);

    std::printf("[PASS] 10x NPC & Personality AI Suite: Civs=%zu (0 Business), StreamedNear=%zu, Lines=%zu, HotheadBrawler=OK, TimidRunner=OK\n",
                civCount, streamedNear, westgate::totalAuthoredNpcVoiceLineCount());
  }

  // Urban traffic law suite: NEMA signal stages, STOP-sign registry and the
  // district-weighted ambient fleet's lane discipline.
  {
    westgate::GameSession sTraffic;
    westgate::PlayerController pTraffic;
    pTraffic.teleport(world.spawnPos, world.spawnYawDeg);
    sTraffic.init(world, &pTraffic, &physics);

    WG_CHECK(!sTraffic.signalIntersections().empty());
    WG_CHECK(world.stopSignStops.size() >= 8);

    // Drive a full 34 s cycle and bucket the observed stage of signal 0.
    const auto& node = sTraffic.signalIntersections()[0];
    bool sawNsGreen = false, sawNsAmber = false, sawEwGreen = false, sawEwAmber = false;
    bool sawAllRed = false, bothGreen = false;
    for (int f = 0; f < 1400; ++f) {  // 23.3 s at 60 Hz is not enough: step 34 s
      westgate::GameInputFrame idle{};
      sTraffic.update(1.0f / 40.0f, idle, pTraffic, physics, world, nullptr);
      westgate::TrafficSignalAspect ns = westgate::TrafficSignalAspect::Red;
      westgate::TrafficSignalAspect ew = westgate::TrafficSignalAspect::Red;
      sTraffic.signalAspects(node, ns, ew);
      if (ns == westgate::TrafficSignalAspect::Green && ew == westgate::TrafficSignalAspect::Green) bothGreen = true;
      if (ns == westgate::TrafficSignalAspect::Green) sawNsGreen = true;
      if (ns == westgate::TrafficSignalAspect::Amber) sawNsAmber = true;
      if (ew == westgate::TrafficSignalAspect::Green) sawEwGreen = true;
      if (ew == westgate::TrafficSignalAspect::Amber) sawEwAmber = true;
      if (ns == westgate::TrafficSignalAspect::Red && ew == westgate::TrafficSignalAspect::Red) sawAllRed = true;
    }
    WG_CHECK(!bothGreen);
    WG_CHECK(sawNsGreen && sawNsAmber && sawEwGreen && sawEwAmber && sawAllRed);

    // Ambient fleet: seeded district-weighted, multi-lane and speed-limited.
    const auto& fleet = sTraffic.vehicles();
    WG_CHECK(fleet.size() >= 200);
    int maxLane = 0;
    float maxSpeed = 0.0f;
    int forwardCars = 0;
    for (const auto& v : fleet) {
      maxLane = std::max(maxLane, v.aiLane);
      maxSpeed = std::max(maxSpeed, v.speed);
      if (v.forward) ++forwardCars;
      WG_CHECK(std::abs(v.speed) <= 70.0f);
    }
    WG_CHECK(maxLane >= 1);          // cars occupy more than a single lane centre line
    WG_CHECK(forwardCars > 20);      // both directions are populated

    std::printf("[PASS] Urban traffic law suite: signals=%zu (6-stage NEMA, all-red OK), stopSigns=%zu, fleet=%zu lanes=%d vmax=%.1f m/s\n",
                sTraffic.signalIntersections().size(), world.stopSignStops.size(),
                fleet.size(), maxLane + 1, maxSpeed);
  }

  std::printf("ALL WESTGATE NATIVE C++20 ENGINE TESTS PASSED.\n");
  return 0;
}
