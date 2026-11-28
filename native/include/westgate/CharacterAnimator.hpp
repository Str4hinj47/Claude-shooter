#pragma once

#include "westgate/GltfAssetLoader.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace westgate {

constexpr uint32_t kMaxSkinBones = 96;

/**
 * Procedural anatomical overlay applied in character space on top of retargeted clips
 * (breathing, idle sway, sprint lean, head-look, firearm aiming, recoil kick & reload).
 */
struct CharacterPoseOverlay {
  float timeSec = 0.0f;
  float seed = 0.0f;
  float idleWeight = 0.0f;
  float sprintLean = 0.0f;
  float turnBank = 0.0f;
  float headLookYaw = 0.0f;
  float headLookPitch = 0.0f;
  float weaponHoldWeight = 0.0f;
  bool twoHandedWeapon = false;
  float aimWeight = 0.0f;
  float recoilKick = 0.0f;
  float reloadProgress = 0.0f;
  float fistWeight = 0.0f;
  float koProgress = 0.0f;
  float crouchWeight = 0.0f;
  float airWeight = 0.0f;
  bool hasVerticalForegrip = false;
  std::string weaponId;
  int weaponMagKind = 0; // 0 = Standard, 1 = Extended, 2 = Drum
  glm::vec3 weaponForegripLocal{0.00f, 0.018f, 0.315f};
  glm::vec3 weaponMagLocal{0.00f, -0.055f, 0.130f};
  glm::vec3* outWeaponGripLocalPos = nullptr;
  glm::quat* outWeaponLocalRot = nullptr;

  // Living-City Civilian IK & Upper-Body Activity Overlays
  float phoneLookWeight = 0.0f;    // Right hand holds PearPhone in front of chest + head looks down
  float carryCupWeight = 0.0f;     // Right hand holds takeout coffee cup level in front of ribs
  float carrySideWeight = 0.0f;    // Right hand clears hip slightly for briefcase / shopping bag
  float carryParcelWeight = 0.0f;  // Two-handed waist cradle for Westgate Express parcel box
  float talkGestureWeight = 0.0f;  // Animated sidewalk conversation hand gestures & head nods
  float cowerWeight = 0.0f;        // Defensive crouch + both hands shielding head during gunfire
};

/**
 * Per-character animation crossfade & upper-body layer state machine.
 */
struct CharacterAnimState {
  std::string prevClip = "Idle";
  float prevTime = 0.0f;
  std::string currClip = "Idle";
  float currTime = 0.0f;
  float blend = 1.0f;
  float blendDuration = 0.16f;

  std::string prevUpperClip;
  float prevUpperTime = 0.0f;
  std::string upperClip;
  float upperTime = 0.0f;
  float upperWeight = 0.0f;
  float upperBlend = 1.0f;
};

/**
 * Evaluates glTF skeletal animations and Mixamo-to-UE/CC4 bone retargeting
 * into a 96-bone GPU skinning matrix palette (mat4x4<f32>).
 */
class CharacterAnimator {
 public:
  struct SourceClip {
    std::string id;
    float duration = 0.0f;
    float rawDuration = 0.0f;
    float tStart = 0.0f;
    float tEnd = 0.0f;
    bool loop = true;
    bool pingPong = false;
    float srcFacingYaw = 0.0f;
    std::vector<GltfNodeInfo> srcNodes;
    std::vector<int32_t> srcTopoOrder;
    std::vector<glm::quat> srcRestWorldQ;
    std::vector<glm::vec3> srcRestWorldPos;
    std::unordered_map<std::string, int32_t> canonicalToSrcNode;
    glm::vec3 srcRestHipPos{0.0f, 0.95f, 0.0f};
    glm::vec3 srcRestHipWorldPos{0.0f, 0.95f, 0.0f};
    GltfAnimationClip clip;
  };

  /** Build a canonical Mixamo-compatible SourceClip from an animation GLB (or embedded clip). */
  static bool buildSourceClip(
    const std::string& id,
    const GltfModel& animModel,
    size_t clipIndex,
    bool loop,
    SourceClip& outClip,
    float tStart = 0.0f,
    float tEnd = -1.0f,
    bool pingPong = false
  );

  /** Bind this animator to a skinned target model (e.g. base_body.glb, clothing_shorts.glb, business.glb). */
  void initForTarget(const GltfModel& targetModel);

  /** Compute GPU skinning palette at rest pose (no clip active). */
  void evaluateRest(std::array<glm::mat4, kMaxSkinBones>& outPalette) const;

  /**
   * Evaluate a SourceClip at `timeSec` onto the target skeleton using world-space
   * bind-pose delta retargeting (works seamlessly across Mixamo <-> UE/CC4 skeletons).
   */
  void evaluateClip(
    const SourceClip& src,
    float timeSec,
    std::array<glm::mat4, kMaxSkinBones>& outPalette,
    const CharacterPoseOverlay* overlay = nullptr
  ) const;

  /**
   * Evaluate a blended transition between two clips (`blend` in [0..1], 1 = 100% clipB).
   */
  void evaluateBlended(
    const SourceClip& clipA,
    float timeA,
    const SourceClip& clipB,
    float timeB,
    float blend,
    std::array<glm::mat4, kMaxSkinBones>& outPalette,
    const CharacterPoseOverlay* overlay = nullptr
  ) const;

  /**
   * Upper/lower-body skeletal layering:
   * Lower body (hips & legs) plays `lowerClip`, while upper body (spine, torso, arms, head)
   * smoothly blends toward `upperClip` by `upperWeight` in [0..1].
   */
  void evaluateLayered(
    const SourceClip& lowerClip,
    float lowerTime,
    const SourceClip& upperClip,
    float upperTime,
    float upperWeight,
    std::array<glm::mat4, kMaxSkinBones>& outPalette,
    const CharacterPoseOverlay* overlay = nullptr
  ) const;

  /** Advance a per-character crossfade + upper-body overlay state machine. */
  static void advanceAnimState(
    CharacterAnimState& state,
    const std::string& desiredClip,
    float desiredTime,
    const std::string& desiredUpperClip,
    float desiredUpperTime,
    float dt,
    float crossfadeSec = 0.16f
  );

  /** Evaluate a CharacterAnimState against a clip bank with smooth crossfades + optional pose overlay. */
  void evaluateState(
    const CharacterAnimState& state,
    const std::unordered_map<std::string, SourceClip>& clips,
    std::array<glm::mat4, kMaxSkinBones>& outPalette,
    const CharacterPoseOverlay* overlay = nullptr
  ) const;

  /** Evaluate an embedded GLTF animation clip directly on target_'s own node hierarchy (e.g. quadruped wildlife). */
  void evaluateDirectEmbeddedClip(
    const std::string& nameSubstr,
    float timeSec,
    std::array<glm::mat4, kMaxSkinBones>& outPalette
  ) const;

  /** Return the animated meter-space character-local position of a canonical bone (e.g. "RightHand", "Head"). */
  glm::vec3 animatedBonePos(
    const std::string& canonicalName,
    const std::array<glm::mat4, kMaxSkinBones>& palette,
    const glm::vec3& fallback = glm::vec3(0.0f, 1.15f, 0.25f)
  ) const;

  static std::string canonicalizeBoneName(const std::string& rawName);
  float targetFacingYaw() const { return targetFacingYaw_; }

  struct AlignedTargetBind {
    std::vector<glm::quat> worldQ;
  };

  struct FingerCurlInfo {
    glm::vec3 localAxis{1.0f, 0.0f, 0.0f};
    float curlScale = 1.0f;
    int side = 0;       // 0 = Left, 1 = Right
    int fingerKind = 0; // 0 = Thumb, 1 = Index, 2 = Middle, 3 = Ring, 4 = Pinky
    int segIdx = 0;     // 0 = MCP, 1 = PIP, 2 = DIP
  };

  struct HandBindBasis {
    bool valid = false;
    glm::mat3 restBasisRoot{1.0f};
    glm::quat restWorldQ{1.0f, 0.0f, 0.0f, 0.0f};
  };

 private:
  const AlignedTargetBind& getOrBuildAlignedBind(const SourceClip& src) const;
  std::string mapTargetCanonToSrc(const SourceClip& src, const std::string& targetCanon) const;

  void applyProceduralIK(
    std::vector<glm::vec3>& localT,
    std::vector<glm::quat>& localR,
    const std::vector<glm::vec3>& localS,
    const CharacterPoseOverlay* overlay
  ) const;

  void evaluateLayeredBlended(
    const SourceClip& lowerClip,
    float lowerTime,
    const SourceClip& prevUpperClip,
    float prevUpperTime,
    const SourceClip& upperClip,
    float upperTime,
    float upperBlend,
    float upperWeight,
    std::array<glm::mat4, kMaxSkinBones>& outPalette,
    const CharacterPoseOverlay* overlay
  ) const;

  void sampleSourcePose(
    const SourceClip& src,
    float timeSec,
    std::vector<glm::quat>& outSrcWorldQ,
    glm::vec3& outSrcHipWorldPos
  ) const;

  glm::quat computeOverlayDeltaWorld(
    const std::string& canon,
    const CharacterPoseOverlay& overlay
  ) const;

  void buildPaletteFromTargetLocals(
    const std::vector<glm::vec3>& localT,
    const std::vector<glm::quat>& localR,
    const std::vector<glm::vec3>& localS,
    std::array<glm::mat4, kMaxSkinBones>& outPalette
  ) const;

  const GltfModel* target_ = nullptr;
  std::vector<int32_t> targetTopoOrder_;
  std::vector<glm::quat> targetRestWorldQ_;
  std::vector<glm::vec3> targetRestWorldPos_;
  std::vector<std::string> targetCanonicalNames_;
  std::unordered_map<std::string, int32_t> canonicalToTargetNode_;
  std::unordered_map<std::string, uint32_t> canonicalToSkinJoint_;
  std::vector<glm::vec4> skinJointBindOriginMesh_;
  std::unordered_map<int32_t, FingerCurlInfo> fingerCurlByNode_;
  std::array<HandBindBasis, 2> handBind_{};
  bool hasRocketboxFingerBases_ = false;
  mutable std::unordered_map<std::string, AlignedTargetBind> alignedBindCache_;
  int32_t targetHipsNode_ = -1;
  float targetHipHeight_ = 0.95f;
  float targetFacingYaw_ = 0.0f;
  glm::mat3 targetHipsParentInvRotScale_{1.0f};
};

} // namespace westgate
