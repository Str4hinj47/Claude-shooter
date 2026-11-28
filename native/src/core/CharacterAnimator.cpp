#include "westgate/CharacterAnimator.hpp"
#include "westgate/WeaponSystem3D.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace westgate {

namespace {

constexpr float kPi = 3.14159265358979323846f;

const std::unordered_map<std::string, std::string>& ueToMixamoMap() {
  static const std::unordered_map<std::string, std::string> m = {
    {"pelvis", "Hips"},
    {"spine_01", "Spine"},
    {"spine_02", "Spine1"},
    {"spine_03", "Spine2"},
    {"neck_01", "Neck"},
    {"head", "Head"},
    {"clavicle_l", "LeftShoulder"},
    {"upperarm_l", "LeftArm"},
    {"lowerarm_l", "LeftForeArm"},
    {"hand_l", "LeftHand"},
    {"thumb_01_l", "LeftHandThumb1"},
    {"thumb_02_l", "LeftHandThumb2"},
    {"thumb_03_l", "LeftHandThumb3"},
    {"index_01_l", "LeftHandIndex1"},
    {"index_02_l", "LeftHandIndex2"},
    {"index_03_l", "LeftHandIndex3"},
    {"middle_01_l", "LeftHandMiddle1"},
    {"middle_02_l", "LeftHandMiddle2"},
    {"middle_03_l", "LeftHandMiddle3"},
    {"ring_01_l", "LeftHandRing1"},
    {"ring_02_l", "LeftHandRing2"},
    {"ring_03_l", "LeftHandRing3"},
    {"pinky_01_l", "LeftHandPinky1"},
    {"pinky_02_l", "LeftHandPinky2"},
    {"pinky_03_l", "LeftHandPinky3"},
    {"clavicle_r", "RightShoulder"},
    {"upperarm_r", "RightArm"},
    {"lowerarm_r", "RightForeArm"},
    {"hand_r", "RightHand"},
    {"thumb_01_r", "RightHandThumb1"},
    {"thumb_02_r", "RightHandThumb2"},
    {"thumb_03_r", "RightHandThumb3"},
    {"index_01_r", "RightHandIndex1"},
    {"index_02_r", "RightHandIndex2"},
    {"index_03_r", "RightHandIndex3"},
    {"middle_01_r", "RightHandMiddle1"},
    {"middle_02_r", "RightHandMiddle2"},
    {"middle_03_r", "RightHandMiddle3"},
    {"ring_01_r", "RightHandRing1"},
    {"ring_02_r", "RightHandRing2"},
    {"ring_03_r", "RightHandRing3"},
    {"pinky_01_r", "RightHandPinky1"},
    {"pinky_02_r", "RightHandPinky2"},
    {"pinky_03_r", "RightHandPinky3"},
    {"thigh_l", "LeftUpLeg"},
    {"calf_l", "LeftLeg"},
    {"foot_l", "LeftFoot"},
    {"ball_l", "LeftToeBase"},
    {"thigh_r", "RightUpLeg"},
    {"calf_r", "RightLeg"},
    {"foot_r", "RightFoot"},
    {"ball_r", "RightToeBase"},
  };
  return m;
}

std::vector<int32_t> buildTopologicalOrder(const std::vector<GltfNodeInfo>& nodes) {
  std::vector<int32_t> order;
  order.reserve(nodes.size());
  std::vector<uint8_t> visited(nodes.size(), 0);
  auto dfs = [&](auto& self, int32_t idx) -> void {
    if (idx < 0 || static_cast<size_t>(idx) >= nodes.size() || visited[idx]) return;
    visited[idx] = 1;
    if (nodes[idx].parent >= 0) self(self, nodes[idx].parent);
    order.push_back(idx);
  };
  for (int32_t i = 0; i < static_cast<int32_t>(nodes.size()); ++i) dfs(dfs, i);
  return order;
}

void computeWorldTransforms(
  const std::vector<GltfNodeInfo>& nodes,
  const std::vector<int32_t>& topo,
  const std::vector<glm::vec3>& localT,
  const std::vector<glm::quat>& localR,
  const std::vector<glm::vec3>& localS,
  std::vector<glm::quat>& outWorldQ,
  std::vector<glm::vec3>& outWorldPos,
  std::vector<glm::mat4>* outWorldMat = nullptr
) {
  const size_t n = nodes.size();
  outWorldQ.resize(n, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
  outWorldPos.resize(n, glm::vec3(0.0f));
  std::vector<glm::mat4> worldMat(n, glm::mat4(1.0f));

  for (int32_t idx : topo) {
    const int32_t p = nodes[idx].parent;
    const glm::mat4 localM =
      glm::translate(glm::mat4(1.0f), localT[idx]) *
      glm::mat4_cast(localR[idx]) *
      glm::scale(glm::mat4(1.0f), localS[idx]);
    if (p >= 0) {
      outWorldQ[idx] = glm::normalize(outWorldQ[p] * localR[idx]);
      worldMat[idx] = worldMat[p] * localM;
    } else {
      outWorldQ[idx] = glm::normalize(localR[idx]);
      worldMat[idx] = localM;
    }
    outWorldPos[idx] = glm::vec3(worldMat[idx][3]);
  }
  if (outWorldMat) *outWorldMat = std::move(worldMat);
}

glm::quat rotationBetweenUnitVecs(const glm::vec3& from, const glm::vec3& to) {
  const float d = glm::clamp(glm::dot(from, to), -1.0f, 1.0f);
  if (d > 0.99995f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  if (d < -0.99995f) {
    glm::vec3 ortho = glm::cross(glm::vec3(1.0f, 0.0f, 0.0f), from);
    if (glm::dot(ortho, ortho) < 1e-5f) {
      ortho = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), from);
    }
    return glm::angleAxis(kPi, glm::normalize(ortho));
  }
  const glm::vec3 c = glm::cross(from, to);
  return glm::normalize(glm::quat(1.0f + d, c.x, c.y, c.z));
}

float detectFacingYaw(
  const std::unordered_map<std::string, int32_t>& canonToNode,
  const std::vector<glm::vec3>& worldPos
) {
  auto findPair = [&](const char* lName, const char* rName, float& outDx) -> bool {
    auto itL = canonToNode.find(lName);
    auto itR = canonToNode.find(rName);
    if (itL == canonToNode.end() || itR == canonToNode.end()) return false;
    outDx = worldPos[itL->second].x - worldPos[itR->second].x;
    return std::abs(outDx) > 0.02f;
  };
  float dx = 0.0f;
  if (findPair("LeftArm", "RightArm", dx) || findPair("LeftUpLeg", "RightUpLeg", dx)) {
    return (dx < 0.0f) ? kPi : 0.0f;
  }
  return 0.0f;
}

void sampleChannelVec3(const GltfAnimChannel& ch, float t, glm::vec3& out) {
  const size_t n = ch.times.size();
  if (n == 0) return;
  if (n == 1 || t <= ch.times.front()) {
    out = glm::vec3(ch.values[0], ch.values[1], ch.values[2]);
    return;
  }
  if (t >= ch.times.back()) {
    const size_t k = (n - 1) * 3;
    out = glm::vec3(ch.values[k], ch.values[k + 1], ch.values[k + 2]);
    return;
  }
  auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
  const size_t i1 = static_cast<size_t>(it - ch.times.begin());
  const size_t i0 = i1 - 1;
  const float span = std::max(1e-6f, ch.times[i1] - ch.times[i0]);
  const float a = std::clamp((t - ch.times[i0]) / span, 0.0f, 1.0f);
  const glm::vec3 v0(ch.values[i0 * 3], ch.values[i0 * 3 + 1], ch.values[i0 * 3 + 2]);
  const glm::vec3 v1(ch.values[i1 * 3], ch.values[i1 * 3 + 1], ch.values[i1 * 3 + 2]);
  out = glm::mix(v0, v1, a);
}

void sampleChannelQuat(const GltfAnimChannel& ch, float t, glm::quat& out) {
  const size_t n = ch.times.size();
  if (n == 0) return;
  auto readQ = [&](size_t idx) {
    const size_t k = idx * 4;
    return glm::normalize(glm::quat(ch.values[k + 3], ch.values[k], ch.values[k + 1], ch.values[k + 2]));
  };
  if (n == 1 || t <= ch.times.front()) {
    out = readQ(0);
    return;
  }
  if (t >= ch.times.back()) {
    out = readQ(n - 1);
    return;
  }
  auto it = std::upper_bound(ch.times.begin(), ch.times.end(), t);
  const size_t i1 = static_cast<size_t>(it - ch.times.begin());
  const size_t i0 = i1 - 1;
  const float span = std::max(1e-6f, ch.times[i1] - ch.times[i0]);
  const float a = std::clamp((t - ch.times[i0]) / span, 0.0f, 1.0f);
  glm::quat q0 = readQ(i0);
  glm::quat q1 = readQ(i1);
  if (glm::dot(q0, q1) < 0.0f) q1 = -q1;

  if (n < 4) {
    const float s = a * a * (3.0f - 2.0f * a);
    out = glm::normalize(glm::slerp(q0, q1, s));
    return;
  }
  const size_t im1 = (i0 > 0) ? (i0 - 1) : 0;
  const size_t i2 = (i1 + 1 < n) ? (i1 + 1) : (n - 1);
  glm::quat qm1 = readQ(im1);
  glm::quat q2 = readQ(i2);
  if (glm::dot(qm1, q0) < 0.0f) qm1 = -qm1;
  if (glm::dot(q2, q1) < 0.0f) q2 = -q2;

  const glm::quat tA = glm::normalize(glm::slerp(qm1, q1, 0.5f));
  const glm::quat tB = glm::normalize(glm::slerp(q0, q2, 0.5f));
  const float s = a * a * (3.0f - 2.0f * a);
  const glm::quat lin = glm::normalize(glm::slerp(q0, q1, s));
  const glm::quat tan = glm::normalize(glm::slerp(tA, tB, s));
  out = glm::normalize(glm::slerp(lin, tan, 2.0f * a * (1.0f - a) * 0.32f));
}

} // namespace

std::string CharacterAnimator::canonicalizeBoneName(const std::string& rawName) {
  if (rawName.rfind("mixamorig:", 0) == 0) return rawName.substr(10);
  if (rawName.rfind("mixamorig", 0) == 0) return rawName.substr(9);
  const auto& m = ueToMixamoMap();
  auto it = m.find(rawName);
  return it != m.end() ? it->second : std::string();
}

bool CharacterAnimator::buildSourceClip(
  const std::string& id,
  const GltfModel& animModel,
  size_t clipIndex,
  bool loop,
  SourceClip& outClip,
  float tStart,
  float tEnd,
  bool pingPong
) {
  if (clipIndex >= animModel.animations.size()) return false;
  outClip = SourceClip{};
  outClip.id = id;
  outClip.loop = loop;
  outClip.pingPong = pingPong;
  outClip.srcNodes = animModel.nodes;
  outClip.clip = animModel.animations[clipIndex];
  outClip.rawDuration = std::max(0.01f, outClip.clip.duration);
  outClip.tStart = std::clamp(tStart, 0.0f, outClip.rawDuration);
  const float endVal = (tEnd > outClip.tStart) ? std::min(tEnd, outClip.rawDuration) : outClip.rawDuration;
  outClip.tEnd = endVal;
  outClip.duration = std::max(0.01f, outClip.tEnd - outClip.tStart);

  outClip.srcTopoOrder = buildTopologicalOrder(outClip.srcNodes);
  const size_t n = outClip.srcNodes.size();
  std::vector<glm::vec3> restT(n);
  std::vector<glm::quat> restR(n);
  std::vector<glm::vec3> restS(n);
  for (size_t i = 0; i < n; ++i) {
    restT[i] = outClip.srcNodes[i].restT;
    restR[i] = outClip.srcNodes[i].restR;
    restS[i] = outClip.srcNodes[i].restS;
    const std::string canon = canonicalizeBoneName(outClip.srcNodes[i].name);
    if (!canon.empty()) {
      outClip.canonicalToSrcNode[canon] = static_cast<int32_t>(i);
    }
  }
  computeWorldTransforms(
    outClip.srcNodes,
    outClip.srcTopoOrder,
    restT,
    restR,
    restS,
    outClip.srcRestWorldQ,
    outClip.srcRestWorldPos
  );
  outClip.srcFacingYaw = detectFacingYaw(outClip.canonicalToSrcNode, outClip.srcRestWorldPos);

  auto hipIt = outClip.canonicalToSrcNode.find("Hips");
  if (hipIt != outClip.canonicalToSrcNode.end()) {
    outClip.srcRestHipPos = outClip.srcNodes[hipIt->second].restT;
    outClip.srcRestHipWorldPos = outClip.srcRestWorldPos[hipIt->second];
  }
  return !outClip.canonicalToSrcNode.empty();
}

void CharacterAnimator::initForTarget(const GltfModel& targetModel) {
  target_ = &targetModel;
  alignedBindCache_.clear();
  canonicalToTargetNode_.clear();
  fingerCurlByNode_.clear();
  targetTopoOrder_ = buildTopologicalOrder(targetModel.nodes);
  targetCanonicalNames_.resize(targetModel.nodes.size());
  targetHipsNode_ = -1;
  targetHipHeight_ = 0.95f;
  targetFacingYaw_ = 0.0f;
  targetHipsParentInvRotScale_ = glm::mat3(1.0f);

  const size_t n = targetModel.nodes.size();
  std::vector<glm::vec3> restT(n);
  std::vector<glm::quat> restR(n);
  std::vector<glm::vec3> restS(n);
  for (size_t i = 0; i < n; ++i) {
    restT[i] = targetModel.nodes[i].restT;
    restR[i] = targetModel.nodes[i].restR;
    restS[i] = targetModel.nodes[i].restS;
    targetCanonicalNames_[i] = canonicalizeBoneName(targetModel.nodes[i].name);
    if (!targetCanonicalNames_[i].empty()) {
      canonicalToTargetNode_[targetCanonicalNames_[i]] = static_cast<int32_t>(i);
    }
    if (targetCanonicalNames_[i] == "Hips") {
      targetHipsNode_ = static_cast<int32_t>(i);
    }
  }
  std::vector<glm::mat4> worldMats;
  computeWorldTransforms(
    targetModel.nodes,
    targetTopoOrder_,
    restT,
    restR,
    restS,
    targetRestWorldQ_,
    targetRestWorldPos_,
    &worldMats
  );
  targetFacingYaw_ = detectFacingYaw(canonicalToTargetNode_, targetRestWorldPos_);
  if (targetHipsNode_ >= 0) {
    targetHipHeight_ = std::max(0.45f, std::abs(targetRestWorldPos_[targetHipsNode_].y));
    const int32_t p = targetModel.nodes[targetHipsNode_].parent;
    if (p >= 0) {
      const glm::mat3 pMat(worldMats[p]);
      if (std::abs(glm::determinant(pMat)) > 1e-8f) {
        targetHipsParentInvRotScale_ = glm::inverse(pMat);
      }
    }
  }

  // Precompute skin joint index + mesh-space bind origin per canonical bone for socket queries
  canonicalToSkinJoint_.clear();
  skinJointBindOriginMesh_.assign(targetModel.skin.jointNodeIndices.size(), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
  for (size_t ji = 0; ji < targetModel.skin.jointNodeIndices.size(); ++ji) {
    const int32_t jn = targetModel.skin.jointNodeIndices[ji];
    if (jn >= 0 && static_cast<size_t>(jn) < targetCanonicalNames_.size() && !targetCanonicalNames_[jn].empty()) {
      canonicalToSkinJoint_.emplace(targetCanonicalNames_[jn], static_cast<uint32_t>(ji));
    }
    if (ji < targetModel.skin.inverseBindMatrices.size()) {
      const glm::mat4& ibm = targetModel.skin.inverseBindMatrices[ji];
      if (std::abs(glm::determinant(ibm)) > 1e-12f) {
        skinJointBindOriginMesh_[ji] = glm::inverse(ibm) * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
      }
    }
  }

  // Build automatic per-finger inward curl axes & hand palm rest bases
  handBind_[0] = HandBindBasis{};
  handBind_[1] = HandBindBasis{};
  hasRocketboxFingerBases_ = (canonicalToTargetNode_.count("RightHandIndex") > 0 ||
                              canonicalToTargetNode_.count("LeftHandIndex") > 0);

  for (int sideIdx = 0; sideIdx < 2; ++sideIdx) {
    const std::string side = (sideIdx == 0) ? "Left" : "Right";
    auto findNode = [&](const std::string& c) -> int32_t {
      auto it = canonicalToTargetNode_.find(c);
      return (it != canonicalToTargetNode_.end()) ? it->second : -1;
    };
    const int32_t handN = findNode(side + "Hand");
    int32_t midN = findNode(side + "HandMiddle");
    if (midN < 0) midN = findNode(side + "HandMiddle1");
    int32_t idxN = findNode(side + "HandIndex");
    if (idxN < 0) idxN = findNode(side + "HandIndex1");
    int32_t pnkN = findNode(side + "HandPinky");
    if (pnkN < 0) pnkN = findNode(side + "HandPinky1");
    if (handN < 0 || midN < 0 || idxN < 0 || pnkN < 0) continue;

    const glm::vec3 hp = targetRestWorldPos_[handN];
    const glm::vec3 rawFwd = targetRestWorldPos_[midN] - hp;
    if (glm::dot(rawFwd, rawFwd) < 1e-6f) continue;
    const glm::vec3 fwd = glm::normalize(rawFwd);
    const glm::vec3 across = targetRestWorldPos_[idxN] - targetRestWorldPos_[pnkN];
    glm::vec3 palmIn = glm::cross(fwd, across);
    if (sideIdx == 1) palmIn = -palmIn;
    palmIn -= fwd * glm::dot(palmIn, fwd);
    if (glm::dot(palmIn, palmIn) < 1e-6f) continue;
    palmIn = glm::normalize(palmIn);
    const glm::vec3 sideVec = glm::normalize(glm::cross(fwd, palmIn));

    handBind_[sideIdx].valid = true;
    handBind_[sideIdx].restBasisRoot = glm::mat3(fwd, palmIn, sideVec);
    handBind_[sideIdx].restWorldQ = targetRestWorldQ_[handN];

    // fingerKind: 0 = Thumb, 1 = Index, 2 = Middle, 3 = Ring, 4 = Pinky
    const char* fingerNames[] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
    for (int f = 0; f < 5; ++f) {
      const std::string fn = fingerNames[f];
      const bool hasUnnumberedBase = (findNode(side + "Hand" + fn) >= 0);
      const std::array<std::string, 3> chain = hasUnnumberedBase
        ? std::array<std::string, 3>{side + "Hand" + fn, side + "Hand" + fn + "1", side + "Hand" + fn + "2"}
        : std::array<std::string, 3>{side + "Hand" + fn + "1", side + "Hand" + fn + "2", side + "Hand" + fn + "3"};

      for (int seg = 0; seg < 3; ++seg) {
        const int32_t bn = findNode(chain[seg]);
        if (bn < 0) continue;
        glm::vec3 boneDir(0.0f);
        if (seg < 2) {
          const int32_t nextN = findNode(chain[seg + 1]);
          if (nextN >= 0) boneDir = targetRestWorldPos_[nextN] - targetRestWorldPos_[bn];
        } else {
          const int32_t prevN = findNode(chain[seg - 1]);
          if (prevN >= 0) boneDir = targetRestWorldPos_[bn] - targetRestWorldPos_[prevN];
        }
        if (glm::dot(boneDir, boneDir) < 1e-6f) continue;
        boneDir = glm::normalize(boneDir);
        glm::vec3 axisWorld = glm::cross(boneDir, palmIn);
        if (glm::dot(axisWorld, axisWorld) < 1e-6f) continue;
        axisWorld = glm::normalize(axisWorld);
        const glm::vec3 localAxis = glm::normalize(glm::inverse(targetRestWorldQ_[bn]) * axisWorld);
        FingerCurlInfo info;
        info.localAxis = localAxis;
        info.side = sideIdx;
        info.fingerKind = f;
        info.segIdx = seg;
        if (f == 0) {
          info.curlScale = (seg == 0) ? 0.50f : (seg == 1 ? 0.68f : 0.80f);
        } else {
          info.curlScale = (seg == 0) ? 1.05f : (seg == 1 ? 1.18f : 0.90f);
        }
        fingerCurlByNode_[bn] = info;
      }
    }
  }
}

std::string CharacterAnimator::mapTargetCanonToSrc(
  const SourceClip& src,
  const std::string& targetCanon
) const {
  if (src.canonicalToSrcNode.count(targetCanon)) return targetCanon;
  if (!hasRocketboxFingerBases_) return targetCanon;
  // Map Rocketbox [Hand<F>, Hand<F>1, Hand<F>2] -> UE5/Mixamo [Hand<F>1, Hand<F>2, Hand<F>3]
  static const char* kPrefixes[] = {
    "LeftHandThumb", "LeftHandIndex", "LeftHandMiddle", "LeftHandRing", "LeftHandPinky",
    "RightHandThumb", "RightHandIndex", "RightHandMiddle", "RightHandRing", "RightHandPinky"
  };
  for (const char* pref : kPrefixes) {
    const std::string p(pref);
    if (targetCanon == p) return p + "1";
    if (targetCanon == p + "1") return p + "2";
    if (targetCanon == p + "2") return p + "3";
  }
  return targetCanon;
}

const CharacterAnimator::AlignedTargetBind& CharacterAnimator::getOrBuildAlignedBind(
  const SourceClip& src
) const {
  auto it = alignedBindCache_.find(src.id);
  if (it != alignedBindCache_.end()) return it->second;

  AlignedTargetBind out;
  const size_t n = target_->nodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = target_->nodes[i].restT;
    localR[i] = target_->nodes[i].restR;
    localS[i] = target_->nodes[i].restS;
  }

  std::vector<glm::quat> worldQ = targetRestWorldQ_;
  std::vector<glm::vec3> worldPos = targetRestWorldPos_;

  const float relYaw = targetFacingYaw_ - src.srcFacingYaw;
  const glm::quat relFacingQ = glm::angleAxis(relYaw, glm::vec3(0.0f, 1.0f, 0.0f));

  const char* lMidTarget = hasRocketboxFingerBases_ ? "LeftHandMiddle" : "LeftHandMiddle1";
  const char* rMidTarget = hasRocketboxFingerBases_ ? "RightHandMiddle" : "RightHandMiddle1";
  const std::pair<const char*, const char*> kAlignPairs[] = {
    {"LeftShoulder", "LeftArm"},
    {"LeftArm", "LeftForeArm"},
    {"LeftForeArm", "LeftHand"},
    {"LeftHand", lMidTarget},
    {"RightShoulder", "RightArm"},
    {"RightArm", "RightForeArm"},
    {"RightForeArm", "RightHand"},
    {"RightHand", rMidTarget},
    {"LeftUpLeg", "LeftLeg"},
    {"LeftLeg", "LeftFoot"},
    {"RightUpLeg", "RightLeg"},
    {"RightLeg", "RightFoot"},
  };

  for (const auto& pair : kAlignPairs) {
    auto itB = canonicalToTargetNode_.find(pair.first);
    auto itC = canonicalToTargetNode_.find(pair.second);
    if (itB == canonicalToTargetNode_.end() || itC == canonicalToTargetNode_.end()) continue;
    auto itSB = src.canonicalToSrcNode.find(mapTargetCanonToSrc(src, pair.first));
    auto itSC = src.canonicalToSrcNode.find(mapTargetCanonToSrc(src, pair.second));
    if (itSB == src.canonicalToSrcNode.end() || itSC == src.canonicalToSrcNode.end()) continue;

    const int32_t b = itB->second;
    const int32_t c = itC->second;
    const int32_t sb = itSB->second;
    const int32_t sc = itSC->second;

    const glm::vec3 tVec = worldPos[c] - worldPos[b];
    const glm::vec3 sVec = relFacingQ * (src.srcRestWorldPos[sc] - src.srcRestWorldPos[sb]);
    if (glm::dot(tVec, tVec) < 1e-6f || glm::dot(sVec, sVec) < 1e-6f) continue;

    const glm::quat fix = rotationBetweenUnitVecs(glm::normalize(tVec), glm::normalize(sVec));
    const int32_t p = target_->nodes[b].parent;
    const glm::quat parentQ = (p >= 0) ? worldQ[p] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const glm::quat alignedWorld = glm::normalize(fix * worldQ[b]);
    localR[b] = glm::normalize(glm::inverse(parentQ) * alignedWorld);

    computeWorldTransforms(target_->nodes, targetTopoOrder_, localT, localR, localS, worldQ, worldPos);
  }

  out.worldQ = std::move(worldQ);
  auto [insIt, _] = alignedBindCache_.emplace(src.id, std::move(out));
  return insIt->second;
}

void CharacterAnimator::evaluateRest(std::array<glm::mat4, kMaxSkinBones>& outPalette) const {
  outPalette.fill(glm::mat4(1.0f));
  if (!target_ || !target_->skin.valid) return;
  const size_t n = target_->nodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = target_->nodes[i].restT;
    localR[i] = target_->nodes[i].restR;
    localS[i] = target_->nodes[i].restS;
  }
  buildPaletteFromTargetLocals(localT, localR, localS, outPalette);
}

void CharacterAnimator::evaluateDirectEmbeddedClip(
  const std::string& nameSubstr,
  float timeSec,
  std::array<glm::mat4, kMaxSkinBones>& outPalette
) const {
  outPalette.fill(glm::mat4(1.0f));
  if (!target_ || !target_->skin.valid || target_->nodes.empty()) return;
  const size_t n = target_->nodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = target_->nodes[i].restT;
    localR[i] = target_->nodes[i].restR;
    localS[i] = target_->nodes[i].restS;
  }

  const GltfAnimationClip* chosen = nullptr;
  for (const auto& anim : target_->animations) {
    if (anim.name.find(nameSubstr) != std::string::npos) {
      chosen = &anim;
      break;
    }
  }
  if (!chosen && !target_->animations.empty()) {
    chosen = &target_->animations.front();
  }
  if (chosen) {
    const float t = (chosen->duration > 1e-4f) ? std::fmod(std::max(0.0f, timeSec), chosen->duration) : 0.0f;
    for (const auto& ch : chosen->channels) {
      if (ch.targetNode < 0 || static_cast<size_t>(ch.targetNode) >= n) continue;
      if (ch.path == GltfAnimPath::Rotation) {
        sampleChannelQuat(ch, t, localR[ch.targetNode]);
      } else if (ch.path == GltfAnimPath::Translation) {
        sampleChannelVec3(ch, t, localT[ch.targetNode]);
      } else if (ch.path == GltfAnimPath::Scale) {
        sampleChannelVec3(ch, t, localS[ch.targetNode]);
      }
    }
  }
  buildPaletteFromTargetLocals(localT, localR, localS, outPalette);
}

void CharacterAnimator::sampleSourcePose(
  const SourceClip& src,
  float timeSec,
  std::vector<glm::quat>& outSrcWorldQ,
  glm::vec3& outSrcHipWorldPos
) const {
  const size_t n = src.srcNodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = src.srcNodes[i].restT;
    localR[i] = src.srcNodes[i].restR;
    localS[i] = src.srcNodes[i].restS;
  }

  float t = src.tStart;
  if (src.duration > 1e-4f) {
    if (src.loop) {
      if (src.pingPong) {
        const float cyc = std::fmod(std::max(0.0f, timeSec), src.duration * 2.0f);
        const float u = (cyc <= src.duration) ? cyc : (src.duration * 2.0f - cyc);
        t = src.tStart + u;
      } else {
        t = src.tStart + std::fmod(std::max(0.0f, timeSec), src.duration);
      }
    } else {
      t = src.tStart + std::clamp(timeSec, 0.0f, src.duration);
    }
  }

  for (const auto& ch : src.clip.channels) {
    if (ch.targetNode < 0 || static_cast<size_t>(ch.targetNode) >= n) continue;
    if (ch.path == GltfAnimPath::Rotation) {
      sampleChannelQuat(ch, t, localR[ch.targetNode]);
    } else if (ch.path == GltfAnimPath::Translation) {
      sampleChannelVec3(ch, t, localT[ch.targetNode]);
    }
  }

  std::vector<glm::vec3> worldPos;
  computeWorldTransforms(src.srcNodes, src.srcTopoOrder, localT, localR, localS, outSrcWorldQ, worldPos);
  auto it = src.canonicalToSrcNode.find("Hips");
  if (it != src.canonicalToSrcNode.end()) {
    outSrcHipWorldPos = worldPos[it->second];
  } else {
    outSrcHipWorldPos = glm::vec3(0.0f);
  }
}

void CharacterAnimator::evaluateClip(
  const SourceClip& src,
  float timeSec,
  std::array<glm::mat4, kMaxSkinBones>& outPalette,
  const CharacterPoseOverlay* overlay
) const {
  outPalette.fill(glm::mat4(1.0f));
  if (!target_ || !target_->skin.valid) return;

  std::vector<glm::quat> srcWorldQ;
  glm::vec3 srcHipWorldPos(0.0f);
  sampleSourcePose(src, timeSec, srcWorldQ, srcHipWorldPos);

  const AlignedTargetBind& aligned = getOrBuildAlignedBind(src);
  const float relYaw = targetFacingYaw_ - src.srcFacingYaw;
  const glm::quat relFacingQ = glm::angleAxis(relYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelFacingQ = glm::inverse(relFacingQ);

  const size_t n = target_->nodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = target_->nodes[i].restT;
    localR[i] = target_->nodes[i].restR;
    localS[i] = target_->nodes[i].restS;
  }

  if (targetHipsNode_ >= 0) {
    const float srcH = std::abs(src.srcRestHipWorldPos.y) > 0.1f ? std::abs(src.srcRestHipWorldPos.y) : targetHipHeight_;
    const float hipScale = std::clamp(targetHipHeight_ / srcH, 0.25f, 4.0f);
    glm::vec3 dWorld = relFacingQ * (srcHipWorldPos - src.srcRestHipWorldPos) * hipScale;
    const float unitScale = targetHipHeight_ / 0.95f;
    if (overlay && overlay->koProgress > 0.001f) {
      const float k = std::clamp(overlay->koProgress, 0.0f, 1.0f);
      const float ks = k * k * (3.0f - 2.0f * k);
      const float koAngle = ks * 1.48f;
      dWorld.y -= 0.78f * std::sin(koAngle) * unitScale;
    } else if (overlay) {
      dWorld.y += 0.06f * std::clamp(overlay->airWeight, 0.0f, 1.0f) * unitScale;
    }
    dWorld.y = std::clamp(dWorld.y, -1.10f * unitScale, 0.35f * unitScale);
    dWorld.x = std::clamp(dWorld.x * 0.45f, -0.25f * unitScale, 0.25f * unitScale);
    dWorld.z = std::clamp(dWorld.z * 0.45f, -0.35f * unitScale, 0.35f * unitScale);
    localT[targetHipsNode_] += targetHipsParentInvRotScale_ * dWorld;
  }

  glm::quat koFallWorldQ(1.0f, 0.0f, 0.0f, 0.0f);
  bool hasKoFall = false;
  if (overlay && overlay->koProgress > 0.001f) {
    const float k = std::clamp(overlay->koProgress, 0.0f, 1.0f);
    const float ks = k * k * (3.0f - 2.0f * k);
    const float koAngle = ks * 1.48f;
    const float fSign = (std::abs(targetFacingYaw_) > 1.5f) ? -1.0f : 1.0f;
    koFallWorldQ = glm::normalize(
      glm::angleAxis(-koAngle * fSign, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(0.14f * ks * fSign, glm::vec3(0.0f, 0.0f, 1.0f))
    );
    hasKoFall = true;
  }

  std::vector<glm::quat> targetWorldQ = targetRestWorldQ_;
  for (int32_t idx : targetTopoOrder_) {
    const int32_t p = target_->nodes[idx].parent;
    const glm::quat parentWorldQ = (p >= 0) ? targetWorldQ[p] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

    const std::string& canon = targetCanonicalNames_[idx];
    if (!canon.empty()) {
      auto sit = src.canonicalToSrcNode.find(mapTargetCanonToSrc(src, canon));
      if (sit != src.canonicalToSrcNode.end()) {
        const int32_t si = sit->second;
        const glm::quat srcDeltaWorld = srcWorldQ[si] * glm::inverse(src.srcRestWorldQ[si]);
        const glm::quat deltaWorld = relFacingQ * srcDeltaWorld * invRelFacingQ;
        glm::quat desiredWorldQ = glm::normalize(deltaWorld * aligned.worldQ[idx]);
        if (overlay) {
          desiredWorldQ = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * desiredWorldQ);
        }
        if (hasKoFall) {
          desiredWorldQ = glm::normalize(koFallWorldQ * desiredWorldQ);
        }
        targetWorldQ[idx] = desiredWorldQ;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * desiredWorldQ);
      } else {
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    } else {
      targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
    }

    if (overlay && overlay->fistWeight > 0.01f && overlay->weaponHoldWeight <= 0.01f) {
      auto fit = fingerCurlByNode_.find(idx);
      if (fit != fingerCurlByNode_.end()) {
        const float curlRad = 1.05f * fit->second.curlScale * std::clamp(overlay->fistWeight, 0.0f, 1.0f);
        localR[idx] = glm::normalize(localR[idx] * glm::angleAxis(curlRad, fit->second.localAxis));
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    }
  }

  applyProceduralIK(localT, localR, localS, overlay);
  buildPaletteFromTargetLocals(localT, localR, localS, outPalette);
}

void CharacterAnimator::evaluateBlended(
  const SourceClip& clipA,
  float timeA,
  const SourceClip& clipB,
  float timeB,
  float blend,
  std::array<glm::mat4, kMaxSkinBones>& outPalette,
  const CharacterPoseOverlay* overlay
) const {
  const float rawB = std::clamp(blend, 0.0f, 1.0f);
  const float b = rawB * rawB * (3.0f - 2.0f * rawB);
  if (b <= 0.001f) {
    evaluateClip(clipA, timeA, outPalette, overlay);
    return;
  }
  if (b >= 0.999f) {
    evaluateClip(clipB, timeB, outPalette, overlay);
    return;
  }
  if (!target_ || !target_->skin.valid) {
    outPalette.fill(glm::mat4(1.0f));
    return;
  }

  std::vector<glm::quat> srcWorldQA, srcWorldQB;
  glm::vec3 hipA(0.0f), hipB(0.0f);
  sampleSourcePose(clipA, timeA, srcWorldQA, hipA);
  sampleSourcePose(clipB, timeB, srcWorldQB, hipB);

  const AlignedTargetBind& alignedA = getOrBuildAlignedBind(clipA);
  const AlignedTargetBind& alignedB = getOrBuildAlignedBind(clipB);
  const glm::quat relQA = glm::angleAxis(targetFacingYaw_ - clipA.srcFacingYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelQA = glm::inverse(relQA);
  const glm::quat relQB = glm::angleAxis(targetFacingYaw_ - clipB.srcFacingYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelQB = glm::inverse(relQB);

  const size_t n = target_->nodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = target_->nodes[i].restT;
    localR[i] = target_->nodes[i].restR;
    localS[i] = target_->nodes[i].restS;
  }

  if (targetHipsNode_ >= 0) {
    const float srcHA = std::abs(clipA.srcRestHipWorldPos.y) > 0.1f ? std::abs(clipA.srcRestHipWorldPos.y) : targetHipHeight_;
    const float srcHB = std::abs(clipB.srcRestHipWorldPos.y) > 0.1f ? std::abs(clipB.srcRestHipWorldPos.y) : targetHipHeight_;
    const glm::vec3 dWorldA = relQA * (hipA - clipA.srcRestHipWorldPos) * std::clamp(targetHipHeight_ / srcHA, 0.25f, 4.0f);
    const glm::vec3 dWorldB = relQB * (hipB - clipB.srcRestHipWorldPos) * std::clamp(targetHipHeight_ / srcHB, 0.25f, 4.0f);
    glm::vec3 dWorld = glm::mix(dWorldA, dWorldB, b);
    const float unitScale = targetHipHeight_ / 0.95f;
    if (overlay && overlay->koProgress > 0.001f) {
      const float k = std::clamp(overlay->koProgress, 0.0f, 1.0f);
      const float ks = k * k * (3.0f - 2.0f * k);
      const float koAngle = ks * 1.48f;
      dWorld.y -= 0.78f * std::sin(koAngle) * unitScale;
    } else if (overlay) {
      dWorld.y += 0.06f * std::clamp(overlay->airWeight, 0.0f, 1.0f) * unitScale;
    }
    dWorld.y = std::clamp(dWorld.y, -1.10f * unitScale, 0.35f * unitScale);
    dWorld.x = std::clamp(dWorld.x * 0.45f, -0.25f * unitScale, 0.25f * unitScale);
    dWorld.z = std::clamp(dWorld.z * 0.45f, -0.35f * unitScale, 0.35f * unitScale);
    localT[targetHipsNode_] += targetHipsParentInvRotScale_ * dWorld;
  }

  glm::quat koFallWorldQ(1.0f, 0.0f, 0.0f, 0.0f);
  bool hasKoFall = false;
  if (overlay && overlay->koProgress > 0.001f) {
    const float k = std::clamp(overlay->koProgress, 0.0f, 1.0f);
    const float ks = k * k * (3.0f - 2.0f * k);
    const float koAngle = ks * 1.48f;
    const float fSign = (std::abs(targetFacingYaw_) > 1.5f) ? -1.0f : 1.0f;
    koFallWorldQ = glm::normalize(
      glm::angleAxis(-koAngle * fSign, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(0.14f * ks * fSign, glm::vec3(0.0f, 0.0f, 1.0f))
    );
    hasKoFall = true;
  }

  std::vector<glm::quat> targetWorldQ = targetRestWorldQ_;
  for (int32_t idx : targetTopoOrder_) {
    const int32_t p = target_->nodes[idx].parent;
    const glm::quat parentWorldQ = (p >= 0) ? targetWorldQ[p] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const std::string& canon = targetCanonicalNames_[idx];

    if (!canon.empty()) {
      auto itA = clipA.canonicalToSrcNode.find(mapTargetCanonToSrc(clipA, canon));
      auto itB = clipB.canonicalToSrcNode.find(mapTargetCanonToSrc(clipB, canon));
      if (itA != clipA.canonicalToSrcNode.end() && itB != clipB.canonicalToSrcNode.end()) {
        const glm::quat dA = relQA * (srcWorldQA[itA->second] * glm::inverse(clipA.srcRestWorldQ[itA->second])) * invRelQA;
        const glm::quat dB = relQB * (srcWorldQB[itB->second] * glm::inverse(clipB.srcRestWorldQ[itB->second])) * invRelQB;
        const glm::quat wA = glm::normalize(dA * alignedA.worldQ[idx]);
        const glm::quat wB = glm::normalize(dB * alignedB.worldQ[idx]);
        glm::quat desiredWorldQ = glm::normalize(glm::slerp(wA, wB, b));
        if (overlay) {
          desiredWorldQ = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * desiredWorldQ);
        }
        if (hasKoFall) {
          desiredWorldQ = glm::normalize(koFallWorldQ * desiredWorldQ);
        }
        targetWorldQ[idx] = desiredWorldQ;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * desiredWorldQ);
      } else if (itA != clipA.canonicalToSrcNode.end()) {
        const glm::quat dA = relQA * (srcWorldQA[itA->second] * glm::inverse(clipA.srcRestWorldQ[itA->second])) * invRelQA;
        glm::quat desiredWorldQ = glm::normalize(dA * alignedA.worldQ[idx]);
        if (overlay) {
          desiredWorldQ = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * desiredWorldQ);
        }
        if (hasKoFall) {
          desiredWorldQ = glm::normalize(koFallWorldQ * desiredWorldQ);
        }
        targetWorldQ[idx] = desiredWorldQ;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * desiredWorldQ);
      } else if (itB != clipB.canonicalToSrcNode.end()) {
        const glm::quat dB = relQB * (srcWorldQB[itB->second] * glm::inverse(clipB.srcRestWorldQ[itB->second])) * invRelQB;
        glm::quat desiredWorldQ = glm::normalize(dB * alignedB.worldQ[idx]);
        if (overlay) {
          desiredWorldQ = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * desiredWorldQ);
        }
        if (hasKoFall) {
          desiredWorldQ = glm::normalize(koFallWorldQ * desiredWorldQ);
        }
        targetWorldQ[idx] = desiredWorldQ;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * desiredWorldQ);
      } else {
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    } else {
      targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
    }

    if (overlay && overlay->fistWeight > 0.01f && overlay->weaponHoldWeight <= 0.01f) {
      auto fit = fingerCurlByNode_.find(idx);
      if (fit != fingerCurlByNode_.end()) {
        const float curlRad = 1.05f * fit->second.curlScale * std::clamp(overlay->fistWeight, 0.0f, 1.0f);
        localR[idx] = glm::normalize(localR[idx] * glm::angleAxis(curlRad, fit->second.localAxis));
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    }
  }

  applyProceduralIK(localT, localR, localS, overlay);
  buildPaletteFromTargetLocals(localT, localR, localS, outPalette);
}

void CharacterAnimator::evaluateLayered(
  const SourceClip& lowerClip,
  float lowerTime,
  const SourceClip& upperClip,
  float upperTime,
  float upperWeight,
  std::array<glm::mat4, kMaxSkinBones>& outPalette,
  const CharacterPoseOverlay* overlay
) const {
  const float rawW = std::clamp(upperWeight, 0.0f, 1.0f);
  const float w = rawW * rawW * (3.0f - 2.0f * rawW);
  if (w <= 0.001f) {
    evaluateClip(lowerClip, lowerTime, outPalette, overlay);
    return;
  }
  if (!target_ || !target_->skin.valid) {
    outPalette.fill(glm::mat4(1.0f));
    return;
  }

  std::vector<glm::quat> srcLowerQ, srcUpperQ;
  glm::vec3 hipL(0.0f), hipU(0.0f);
  sampleSourcePose(lowerClip, lowerTime, srcLowerQ, hipL);
  sampleSourcePose(upperClip, upperTime, srcUpperQ, hipU);

  const AlignedTargetBind& alignedL = getOrBuildAlignedBind(lowerClip);
  const AlignedTargetBind& alignedU = getOrBuildAlignedBind(upperClip);
  const glm::quat relQL = glm::angleAxis(targetFacingYaw_ - lowerClip.srcFacingYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelQL = glm::inverse(relQL);
  const glm::quat relQU = glm::angleAxis(targetFacingYaw_ - upperClip.srcFacingYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelQU = glm::inverse(relQU);

  auto boneUpperMask = [](const std::string& canon) -> float {
    if (canon == "Spine") return 0.55f;
    if (canon == "Spine1") return 0.85f;
    if (canon == "Spine2" || canon == "Neck" || canon == "Head") return 1.0f;
    if (canon.rfind("LeftShoulder", 0) == 0 || canon.rfind("LeftArm", 0) == 0 ||
        canon.rfind("LeftForeArm", 0) == 0 || canon.rfind("LeftHand", 0) == 0 ||
        canon.rfind("RightShoulder", 0) == 0 || canon.rfind("RightArm", 0) == 0 ||
        canon.rfind("RightForeArm", 0) == 0 || canon.rfind("RightHand", 0) == 0) {
      return 1.0f;
    }
    return 0.0f;
  };

  const size_t n = target_->nodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = target_->nodes[i].restT;
    localR[i] = target_->nodes[i].restR;
    localS[i] = target_->nodes[i].restS;
  }

  if (targetHipsNode_ >= 0) {
    const float srcH = std::abs(lowerClip.srcRestHipWorldPos.y) > 0.1f ? std::abs(lowerClip.srcRestHipWorldPos.y) : targetHipHeight_;
    const float hipScale = std::clamp(targetHipHeight_ / srcH, 0.25f, 4.0f);
    glm::vec3 dWorld = relQL * (hipL - lowerClip.srcRestHipWorldPos) * hipScale;
    const float unitScale = targetHipHeight_ / 0.95f;
    if (overlay && overlay->koProgress > 0.001f) {
      const float k = std::clamp(overlay->koProgress, 0.0f, 1.0f);
      const float ks = k * k * (3.0f - 2.0f * k);
      const float koAngle = ks * 1.48f;
      dWorld.y -= 0.78f * std::sin(koAngle) * unitScale;
    } else if (overlay) {
      dWorld.y += 0.06f * std::clamp(overlay->airWeight, 0.0f, 1.0f) * unitScale;
    }
    dWorld.y = std::clamp(dWorld.y, -1.10f * unitScale, 0.35f * unitScale);
    dWorld.x = std::clamp(dWorld.x * 0.45f, -0.25f * unitScale, 0.25f * unitScale);
    dWorld.z = std::clamp(dWorld.z * 0.45f, -0.35f * unitScale, 0.35f * unitScale);
    localT[targetHipsNode_] += targetHipsParentInvRotScale_ * dWorld;
  }

  glm::quat koFallWorldQ(1.0f, 0.0f, 0.0f, 0.0f);
  bool hasKoFall = false;
  if (overlay && overlay->koProgress > 0.001f) {
    const float k = std::clamp(overlay->koProgress, 0.0f, 1.0f);
    const float ks = k * k * (3.0f - 2.0f * k);
    const float koAngle = ks * 1.48f;
    const float fSign = (std::abs(targetFacingYaw_) > 1.5f) ? -1.0f : 1.0f;
    koFallWorldQ = glm::normalize(
      glm::angleAxis(-koAngle * fSign, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(0.14f * ks * fSign, glm::vec3(0.0f, 0.0f, 1.0f))
    );
    hasKoFall = true;
  }

  std::vector<glm::quat> targetWorldQ = targetRestWorldQ_;
  for (int32_t idx : targetTopoOrder_) {
    const int32_t p = target_->nodes[idx].parent;
    const glm::quat parentWorldQ = (p >= 0) ? targetWorldQ[p] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const std::string& canon = targetCanonicalNames_[idx];

    if (!canon.empty()) {
      auto itL = lowerClip.canonicalToSrcNode.find(mapTargetCanonToSrc(lowerClip, canon));
      auto itU = upperClip.canonicalToSrcNode.find(mapTargetCanonToSrc(upperClip, canon));
      const float mask = w * boneUpperMask(canon);
      if (itL != lowerClip.canonicalToSrcNode.end() && itU != upperClip.canonicalToSrcNode.end()) {
        const glm::quat dL = relQL * (srcLowerQ[itL->second] * glm::inverse(lowerClip.srcRestWorldQ[itL->second])) * invRelQL;
        const glm::quat dU = relQU * (srcUpperQ[itU->second] * glm::inverse(upperClip.srcRestWorldQ[itU->second])) * invRelQU;
        const glm::quat wL = glm::normalize(dL * alignedL.worldQ[idx]);
        const glm::quat wU = glm::normalize(dU * alignedU.worldQ[idx]);
        glm::quat desiredWorldQ = glm::normalize(glm::slerp(wL, wU, mask));
        if (overlay) {
          desiredWorldQ = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * desiredWorldQ);
        }
        if (hasKoFall) {
          desiredWorldQ = glm::normalize(koFallWorldQ * desiredWorldQ);
        }
        targetWorldQ[idx] = desiredWorldQ;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * desiredWorldQ);
      } else if (itL != lowerClip.canonicalToSrcNode.end()) {
        const glm::quat dL = relQL * (srcLowerQ[itL->second] * glm::inverse(lowerClip.srcRestWorldQ[itL->second])) * invRelQL;
        glm::quat wL = glm::normalize(dL * alignedL.worldQ[idx]);
        if (overlay) {
          wL = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * wL);
        }
        if (hasKoFall) {
          wL = glm::normalize(koFallWorldQ * wL);
        }
        targetWorldQ[idx] = wL;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * wL);
      } else {
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    } else {
      targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
    }

    if (overlay && overlay->fistWeight > 0.01f && overlay->weaponHoldWeight <= 0.01f) {
      auto fit = fingerCurlByNode_.find(idx);
      if (fit != fingerCurlByNode_.end()) {
        const float curlRad = 1.05f * fit->second.curlScale * std::clamp(overlay->fistWeight, 0.0f, 1.0f);
        localR[idx] = glm::normalize(localR[idx] * glm::angleAxis(curlRad, fit->second.localAxis));
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    }
  }

  applyProceduralIK(localT, localR, localS, overlay);
  buildPaletteFromTargetLocals(localT, localR, localS, outPalette);
}

glm::quat CharacterAnimator::computeOverlayDeltaWorld(
  const std::string& canon,
  const CharacterPoseOverlay& ov
) const {
  const float t = ov.timeSec + ov.seed * 7.13f;
  const float breath = 0.65f * std::sin(t * 1.65f) + 0.35f * std::sin(t * 2.71f + 1.1f);
  const float swayYaw = (0.62f * std::sin(t * 0.58f) + 0.38f * std::cos(t * 1.13f)) * 0.042f * ov.idleWeight;
  const float swayRoll = std::sin(t * 0.49f + 0.8f) * 0.022f * ov.idleWeight;
  const float scanYaw = (0.65f * std::sin(t * 0.43f) + 0.35f * std::sin(t * 0.91f)) * 0.11f * ov.idleWeight;
  const float scanPitch = std::sin(t * 0.37f + 1.7f) * 0.045f * ov.idleWeight;

  const float lean = ov.sprintLean * 0.16f;
  const float bank = std::clamp(ov.turnBank, -1.0f, 1.0f) * 0.12f;
  const float recoil = ov.recoilKick;
  const float reloadDip = std::sin(std::clamp(ov.reloadProgress, 0.0f, 1.0f) * 3.1415926f);

  // Rotate procedural pitch/yaw/roll from canonical +Z character space into target facing space
  const float fSign = (std::abs(targetFacingYaw_) > 1.5f) ? -1.0f : 1.0f;

  float pitchX = 0.0f;
  float yawY = 0.0f;
  float rollZ = 0.0f;

  if (ov.koProgress > 0.001f) {
    const float k = std::clamp(ov.koProgress, 0.0f, 1.0f);
    const float ks = k * k * (3.0f - 2.0f * k);
    if (canon == "LeftLeg" || canon == "RightLeg") {
      pitchX += 0.35f * ks * fSign;
    } else if (canon == "Spine" || canon == "Spine1") {
      pitchX += 0.14f * ks * fSign;
    }
  }

  const float crouch = std::clamp(ov.crouchWeight, 0.0f, 1.0f);
  const float air = std::clamp(ov.airWeight, 0.0f, 1.0f);
  const bool hasFootLegIK = (canonicalToTargetNode_.count("LeftFoot") > 0 && canonicalToTargetNode_.count("RightFoot") > 0);
  const bool hasArmIK = (canonicalToTargetNode_.count("RightHand") > 0 && canonicalToTargetNode_.count("RightForeArm") > 0);

  if (canon == "Spine" || canon == "Spine1") {
    const float w = (canon == "Spine") ? 0.5f : 0.65f;
    pitchX += (lean * w + crouch * 0.16f * w + breath * 0.014f * (0.4f + 0.6f * ov.idleWeight) - recoil * 0.07f * w + reloadDip * 0.06f * w) * fSign;
    yawY += swayYaw * w - ov.weaponHoldWeight * (0.10f + 0.08f * ov.aimWeight) * w;
    rollZ += (swayRoll * w + bank * w) * fSign;
  } else if (canon == "Spine2") {
    pitchX += (lean * 0.45f + crouch * 0.08f + breath * 0.020f * (0.45f + 0.55f * ov.idleWeight) - recoil * 0.10f + reloadDip * 0.08f) * fSign;
    yawY += swayYaw * 0.5f - ov.weaponHoldWeight * (0.08f + 0.06f * ov.aimWeight);
    rollZ += bank * 0.45f * fSign;
  } else if (canon == "Neck" || canon == "Head") {
    const float hw = (canon == "Neck") ? 0.42f : 0.65f;
    pitchX += (-ov.headLookPitch * hw - crouch * 0.12f * hw + scanPitch * hw - recoil * 0.04f * hw + reloadDip * 0.10f * hw) * fSign;
    yawY += ov.headLookYaw * hw + scanYaw * hw + ov.weaponHoldWeight * 0.14f * hw;
  } else if (canon == "LeftUpLeg" || canon == "RightUpLeg") {
    const float cFallback = hasFootLegIK ? 0.0f : (-0.68f * crouch);
    pitchX += (cFallback - 0.34f * air) * fSign;
  } else if (canon == "LeftLeg" || canon == "RightLeg") {
    const float cFallback = hasFootLegIK ? 0.0f : (1.16f * crouch);
    pitchX += (cFallback + 0.54f * air) * fSign;
  } else if (canon == "LeftFoot" || canon == "RightFoot") {
    const float cFallback = hasFootLegIK ? 0.0f : (-0.42f * crouch);
    pitchX += (cFallback - 0.16f * air) * fSign;
  } else if (canon == "RightShoulder" || canon == "RightArm") {
    if (ov.weaponHoldWeight > 0.01f && !hasArmIK) {
      const float w = ov.weaponHoldWeight;
      const float raise = (canon == "RightShoulder") ? 0.18f : (0.98f + 0.22f * ov.aimWeight);
      pitchX += (-raise - recoil * 0.24f + reloadDip * 0.35f) * w * fSign;
      yawY += (0.16f * ov.aimWeight + reloadDip * 0.25f) * w;
      rollZ += (canon == "RightArm") ? (-0.28f * w * fSign) : 0.0f;
    } else if (ov.weaponHoldWeight <= 0.01f) {
      pitchX += breath * 0.012f * ov.idleWeight * fSign;
      if (canon == "RightArm") rollZ += (-0.24f * air) * fSign;
    }
  } else if (canon == "RightForeArm") {
    if (ov.weaponHoldWeight > 0.01f && !hasArmIK) {
      const float w = ov.weaponHoldWeight;
      pitchX += (-0.42f - 0.16f * ov.aimWeight - recoil * 0.18f - reloadDip * 0.45f) * w * fSign;
      yawY += (0.28f + 0.15f * ov.aimWeight) * w;
    }
  } else if (canon == "LeftShoulder" || canon == "LeftArm") {
    if (ov.weaponHoldWeight > 0.01f && !hasArmIK) {
      const float w = ov.weaponHoldWeight * (ov.twoHandedWeapon ? 1.0f : 0.72f * ov.aimWeight);
      const float raise = (canon == "LeftShoulder") ? 0.16f : (0.94f + 0.20f * ov.aimWeight);
      pitchX += (-raise - recoil * 0.16f + reloadDip * 0.55f) * w * fSign;
      yawY += (-0.42f - 0.18f * ov.aimWeight) * w;
      rollZ += (canon == "LeftArm") ? (0.32f * w * fSign) : 0.0f;
    } else if (ov.weaponHoldWeight <= 0.01f) {
      pitchX += breath * 0.012f * ov.idleWeight * fSign;
      if (canon == "LeftArm") rollZ += (0.24f * air) * fSign;
    }
  } else if (canon == "LeftForeArm") {
    if (ov.weaponHoldWeight > 0.01f && !hasArmIK) {
      const float w = ov.weaponHoldWeight * (ov.twoHandedWeapon ? 1.0f : 0.75f * ov.aimWeight);
      pitchX += (-0.36f - 0.18f * ov.aimWeight - reloadDip * 0.35f) * w * fSign;
      yawY += (-0.52f - 0.12f * ov.aimWeight) * w;
    }
  }

  if (std::abs(pitchX) < 1e-5f && std::abs(yawY) < 1e-5f && std::abs(rollZ) < 1e-5f) {
    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
  }
  return glm::normalize(
    glm::angleAxis(yawY, glm::vec3(0.0f, 1.0f, 0.0f)) *
    glm::angleAxis(pitchX, glm::vec3(1.0f, 0.0f, 0.0f)) *
    glm::angleAxis(rollZ, glm::vec3(0.0f, 0.0f, 1.0f))
  );
}

void CharacterAnimator::evaluateLayeredBlended(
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
) const {
  const float rawUb = std::clamp(upperBlend, 0.0f, 1.0f);
  const float ub = rawUb * rawUb * (3.0f - 2.0f * rawUb);
  if (ub >= 0.999f) {
    evaluateLayered(lowerClip, lowerTime, upperClip, upperTime, upperWeight, outPalette, overlay);
    return;
  }
  if (ub <= 0.001f) {
    evaluateLayered(lowerClip, lowerTime, prevUpperClip, prevUpperTime, upperWeight, outPalette, overlay);
    return;
  }
  const float rawW = std::clamp(upperWeight, 0.0f, 1.0f);
  const float w = rawW * rawW * (3.0f - 2.0f * rawW);
  if (w <= 0.001f || !target_ || !target_->skin.valid) {
    evaluateClip(lowerClip, lowerTime, outPalette, overlay);
    return;
  }

  std::vector<glm::quat> srcLowerQ, srcPrevUQ, srcUpperQ;
  glm::vec3 hipL(0.0f), hipPU(0.0f), hipU(0.0f);
  sampleSourcePose(lowerClip, lowerTime, srcLowerQ, hipL);
  sampleSourcePose(prevUpperClip, prevUpperTime, srcPrevUQ, hipPU);
  sampleSourcePose(upperClip, upperTime, srcUpperQ, hipU);

  const AlignedTargetBind& alignedL = getOrBuildAlignedBind(lowerClip);
  const AlignedTargetBind& alignedPU = getOrBuildAlignedBind(prevUpperClip);
  const AlignedTargetBind& alignedU = getOrBuildAlignedBind(upperClip);
  const glm::quat relQL = glm::angleAxis(targetFacingYaw_ - lowerClip.srcFacingYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelQL = glm::inverse(relQL);
  const glm::quat relQPU = glm::angleAxis(targetFacingYaw_ - prevUpperClip.srcFacingYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelQPU = glm::inverse(relQPU);
  const glm::quat relQU = glm::angleAxis(targetFacingYaw_ - upperClip.srcFacingYaw, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat invRelQU = glm::inverse(relQU);

  auto boneUpperMask = [](const std::string& canon) -> float {
    if (canon == "Spine") return 0.55f;
    if (canon == "Spine1") return 0.85f;
    if (canon == "Spine2" || canon == "Neck" || canon == "Head") return 1.0f;
    if (canon.rfind("LeftShoulder", 0) == 0 || canon.rfind("LeftArm", 0) == 0 ||
        canon.rfind("LeftForeArm", 0) == 0 || canon.rfind("LeftHand", 0) == 0 ||
        canon.rfind("RightShoulder", 0) == 0 || canon.rfind("RightArm", 0) == 0 ||
        canon.rfind("RightForeArm", 0) == 0 || canon.rfind("RightHand", 0) == 0) {
      return 1.0f;
    }
    return 0.0f;
  };

  const size_t n = target_->nodes.size();
  std::vector<glm::vec3> localT(n);
  std::vector<glm::quat> localR(n);
  std::vector<glm::vec3> localS(n);
  for (size_t i = 0; i < n; ++i) {
    localT[i] = target_->nodes[i].restT;
    localR[i] = target_->nodes[i].restR;
    localS[i] = target_->nodes[i].restS;
  }

  if (targetHipsNode_ >= 0) {
    const float srcH = std::abs(lowerClip.srcRestHipWorldPos.y) > 0.1f ? std::abs(lowerClip.srcRestHipWorldPos.y) : targetHipHeight_;
    const float hipScale = std::clamp(targetHipHeight_ / srcH, 0.25f, 4.0f);
    glm::vec3 dWorld = relQL * (hipL - lowerClip.srcRestHipWorldPos) * hipScale;
    const float unitScale = targetHipHeight_ / 0.95f;
    if (overlay && overlay->koProgress > 0.001f) {
      const float k = std::clamp(overlay->koProgress, 0.0f, 1.0f);
      const float ks = k * k * (3.0f - 2.0f * k);
      dWorld.y -= 0.78f * std::sin(ks * 1.48f) * unitScale;
    } else if (overlay) {
      dWorld.y += 0.06f * std::clamp(overlay->airWeight, 0.0f, 1.0f) * unitScale;
    }
    dWorld.y = std::clamp(dWorld.y, -1.10f * unitScale, 0.35f * unitScale);
    dWorld.x = std::clamp(dWorld.x * 0.45f, -0.25f * unitScale, 0.25f * unitScale);
    dWorld.z = std::clamp(dWorld.z * 0.45f, -0.35f * unitScale, 0.35f * unitScale);
    localT[targetHipsNode_] += targetHipsParentInvRotScale_ * dWorld;
  }

  std::vector<glm::quat> targetWorldQ = targetRestWorldQ_;
  for (int32_t idx : targetTopoOrder_) {
    const int32_t p = target_->nodes[idx].parent;
    const glm::quat parentWorldQ = (p >= 0) ? targetWorldQ[p] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const std::string& canon = targetCanonicalNames_[idx];

    if (!canon.empty()) {
      auto itL = lowerClip.canonicalToSrcNode.find(mapTargetCanonToSrc(lowerClip, canon));
      auto itPU = prevUpperClip.canonicalToSrcNode.find(mapTargetCanonToSrc(prevUpperClip, canon));
      auto itU = upperClip.canonicalToSrcNode.find(mapTargetCanonToSrc(upperClip, canon));
      const float mask = w * boneUpperMask(canon);
      if (itL != lowerClip.canonicalToSrcNode.end() && itU != upperClip.canonicalToSrcNode.end()) {
        const glm::quat dL = relQL * (srcLowerQ[itL->second] * glm::inverse(lowerClip.srcRestWorldQ[itL->second])) * invRelQL;
        const glm::quat wL = glm::normalize(dL * alignedL.worldQ[idx]);
        const glm::quat dU = relQU * (srcUpperQ[itU->second] * glm::inverse(upperClip.srcRestWorldQ[itU->second])) * invRelQU;
        glm::quat wU = glm::normalize(dU * alignedU.worldQ[idx]);
        if (itPU != prevUpperClip.canonicalToSrcNode.end()) {
          const glm::quat dPU = relQPU * (srcPrevUQ[itPU->second] * glm::inverse(prevUpperClip.srcRestWorldQ[itPU->second])) * invRelQPU;
          const glm::quat wPU = glm::normalize(dPU * alignedPU.worldQ[idx]);
          wU = glm::normalize(glm::slerp(wPU, wU, ub));
        }
        glm::quat desiredWorldQ = glm::normalize(glm::slerp(wL, wU, mask));
        if (overlay) {
          desiredWorldQ = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * desiredWorldQ);
        }
        targetWorldQ[idx] = desiredWorldQ;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * desiredWorldQ);
      } else if (itL != lowerClip.canonicalToSrcNode.end()) {
        const glm::quat dL = relQL * (srcLowerQ[itL->second] * glm::inverse(lowerClip.srcRestWorldQ[itL->second])) * invRelQL;
        glm::quat wL = glm::normalize(dL * alignedL.worldQ[idx]);
        if (overlay) {
          wL = glm::normalize(computeOverlayDeltaWorld(canon, *overlay) * wL);
        }
        targetWorldQ[idx] = wL;
        localR[idx] = glm::normalize(glm::inverse(parentWorldQ) * wL);
      } else {
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    } else {
      targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
    }

    if (overlay && overlay->fistWeight > 0.01f && overlay->weaponHoldWeight <= 0.01f) {
      auto fit = fingerCurlByNode_.find(idx);
      if (fit != fingerCurlByNode_.end()) {
        const float curlRad = 1.05f * fit->second.curlScale * std::clamp(overlay->fistWeight, 0.0f, 1.0f);
        localR[idx] = glm::normalize(localR[idx] * glm::angleAxis(curlRad, fit->second.localAxis));
        targetWorldQ[idx] = glm::normalize(parentWorldQ * localR[idx]);
      }
    }
  }

  applyProceduralIK(localT, localR, localS, overlay);
  buildPaletteFromTargetLocals(localT, localR, localS, outPalette);
}

void CharacterAnimator::advanceAnimState(
  CharacterAnimState& st,
  const std::string& desiredClip,
  float desiredTime,
  const std::string& desiredUpperClip,
  float desiredUpperTime,
  float dt,
  float crossfadeSec
) {
  if (desiredClip != st.currClip) {
    st.prevClip = st.currClip;
    st.prevTime = st.currTime;
    st.currClip = desiredClip;
    st.currTime = desiredTime;
    st.blend = 0.0f;
    st.blendDuration = std::max(0.04f, crossfadeSec);
  } else {
    st.currTime = desiredTime;
  }

  st.prevTime += dt;
  if (st.blend < 1.0f) {
    st.blend = std::min(1.0f, st.blend + dt / std::max(0.04f, st.blendDuration));
  }

  if (!desiredUpperClip.empty()) {
    if (desiredUpperClip != st.upperClip) {
      if (!st.upperClip.empty() && st.upperWeight > 0.05f) {
        st.prevUpperClip = st.upperClip;
        st.prevUpperTime = st.upperTime;
        st.upperBlend = 0.0f;
      } else {
        st.prevUpperClip.clear();
        st.upperBlend = 1.0f;
      }
      st.upperClip = desiredUpperClip;
    }
    st.upperTime = desiredUpperTime;
    st.prevUpperTime += dt;
    st.upperBlend = std::min(1.0f, st.upperBlend + dt / 0.09f);
    st.upperWeight = std::min(1.0f, st.upperWeight + dt * 16.0f);
  } else {
    st.upperTime += dt;
    st.prevUpperTime += dt;
    st.upperWeight = std::max(0.0f, st.upperWeight - dt * 11.0f);
    if (st.upperWeight <= 0.005f) {
      st.upperWeight = 0.0f;
      st.upperClip.clear();
      st.prevUpperClip.clear();
      st.upperBlend = 1.0f;
    }
  }
}

void CharacterAnimator::evaluateState(
  const CharacterAnimState& st,
  const std::unordered_map<std::string, SourceClip>& clips,
  std::array<glm::mat4, kMaxSkinBones>& outPalette,
  const CharacterPoseOverlay* overlay
) const {
  auto itCurr = clips.find(st.currClip);
  if (itCurr == clips.end()) {
    evaluateRest(outPalette);
    return;
  }

  auto itUpper = (!st.upperClip.empty() && st.upperWeight > 0.01f) ? clips.find(st.upperClip) : clips.end();
  if (itUpper != clips.end()) {
    auto itPrevUpper = (!st.prevUpperClip.empty() && st.upperBlend < 0.999f) ? clips.find(st.prevUpperClip) : clips.end();
    if (itPrevUpper != clips.end()) {
      evaluateLayeredBlended(
        itCurr->second, st.currTime,
        itPrevUpper->second, st.prevUpperTime,
        itUpper->second, st.upperTime,
        st.upperBlend, st.upperWeight,
        outPalette, overlay
      );
    } else {
      evaluateLayered(itCurr->second, st.currTime, itUpper->second, st.upperTime, st.upperWeight, outPalette, overlay);
    }
    return;
  }

  auto itPrev = (st.blend < 0.999f) ? clips.find(st.prevClip) : clips.end();
  if (itPrev != clips.end() && st.prevClip != st.currClip) {
    evaluateBlended(itPrev->second, st.prevTime, itCurr->second, st.currTime, st.blend, outPalette, overlay);
  } else {
    evaluateClip(itCurr->second, st.currTime, outPalette, overlay);
  }
}

void CharacterAnimator::applyProceduralIK(
  std::vector<glm::vec3>& localT,
  std::vector<glm::quat>& localR,
  const std::vector<glm::vec3>& localS,
  const CharacterPoseOverlay* overlay
) const {
  if (!overlay || !target_ || target_->nodes.empty() || overlay->koProgress > 0.001f) return;

  const float cowerW = std::clamp(overlay->cowerWeight, 0.0f, 1.0f);
  const float crouch = std::clamp(std::max(overlay->crouchWeight, cowerW * 0.78f), 0.0f, 1.0f);
  const float holdW = std::clamp(overlay->weaponHoldWeight, 0.0f, 1.0f);
  const float civActionW = std::max({
    overlay->phoneLookWeight,
    overlay->carryCupWeight,
    overlay->carrySideWeight,
    overlay->carryParcelWeight,
    overlay->talkGestureWeight,
    cowerW
  });
  if (crouch <= 0.005f && holdW <= 0.01f && civActionW <= 0.01f) return;

  auto findNode = [&](const char* canon) -> int32_t {
    auto it = canonicalToTargetNode_.find(canon);
    return (it != canonicalToTargetNode_.end()) ? it->second : -1;
  };

  std::vector<glm::quat> worldQ;
  std::vector<glm::vec3> worldPos;
  auto recomputeWorld = [&]() {
    computeWorldTransforms(target_->nodes, targetTopoOrder_, localT, localR, localS, worldQ, worldPos);
  };
  recomputeWorld();

  // Canonical space: +X = Character Left, +Y = Up, +Z = Forward/Muzzle
  const glm::quat qFromCanon = glm::angleAxis(targetFacingYaw_, glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::quat qToCanon = glm::inverse(qFromCanon);
  const float unitScale = targetHipHeight_ / 0.95f;

  auto rotateBoneWorld = [&](int32_t bn, const glm::quat& deltaWorld, float w) {
    if (bn < 0 || w <= 0.001f) return;
    const glm::quat blendedDelta = (w >= 0.999f)
      ? deltaWorld
      : glm::normalize(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), deltaWorld, w));
    const int32_t p = target_->nodes[bn].parent;
    const glm::quat parentQ = (p >= 0) ? worldQ[p] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    const glm::quat newWorldQ = glm::normalize(blendedDelta * worldQ[bn]);
    localR[bn] = glm::normalize(glm::inverse(parentQ) * newWorldQ);
    recomputeWorld();
  };

  auto solveTwoBoneIK = [&](int32_t rootIdx, int32_t midIdx, int32_t endIdx,
                            const glm::vec3& targetPosRoot, const glm::vec3& polePosRoot, float w) {
    if (rootIdx < 0 || midIdx < 0 || endIdx < 0 || w <= 0.001f) return;
    const glm::vec3 pA = worldPos[rootIdx];
    const glm::vec3 pB = worldPos[midIdx];
    const glm::vec3 pC = worldPos[endIdx];
    const float L1 = glm::length(pB - pA);
    const float L2 = glm::length(pC - pB);
    if (L1 < 1e-4f || L2 < 1e-4f) return;

    const glm::vec3 toT = targetPosRoot - pA;
    const float rawD = glm::length(toT);
    if (rawD < 1e-4f) return;
    const glm::vec3 dir = toT / rawD;
    const float d = std::clamp(rawD, std::abs(L1 - L2) + 0.012f, (L1 + L2) * 0.992f);

    const float cosA = std::clamp((L1 * L1 + d * d - L2 * L2) / (2.0f * L1 * d), -1.0f, 1.0f);
    const float angA = std::acos(cosA);

    glm::vec3 bendDir = polePosRoot - pA;
    bendDir -= dir * glm::dot(bendDir, dir);
    if (glm::dot(bendDir, bendDir) < 1e-6f) {
      bendDir = qFromCanon * glm::vec3(0.0f, -1.0f, 0.25f);
      bendDir -= dir * glm::dot(bendDir, dir);
    }
    bendDir = glm::normalize(bendDir);

    const glm::vec3 desiredMid = pA + dir * (std::cos(angA) * L1) + bendDir * (std::sin(angA) * L1);
    const glm::vec3 curUpper = glm::normalize(pB - pA);
    const glm::vec3 desUpper = glm::normalize(desiredMid - pA);
    rotateBoneWorld(rootIdx, rotationBetweenUnitVecs(curUpper, desUpper), w);

    const glm::vec3 pB2 = worldPos[midIdx];
    const glm::vec3 pC2 = worldPos[endIdx];
    const glm::vec3 curLower = glm::normalize(pC2 - pB2);
    const glm::vec3 desLower = glm::normalize(targetPosRoot - pB2);
    rotateBoneWorld(midIdx, rotationBetweenUnitVecs(curLower, desLower), w);
  };

  // 1. Foot-Planted Crouch Two-Bone Leg IK
  if (crouch > 0.005f && targetHipsNode_ >= 0) {
    const int32_t lUp = findNode("LeftUpLeg");
    const int32_t lLo = findNode("LeftLeg");
    const int32_t lFt = findNode("LeftFoot");
    const int32_t rUp = findNode("RightUpLeg");
    const int32_t rLo = findNode("RightLeg");
    const int32_t rFt = findNode("RightFoot");

    const bool hasLegs = (lUp >= 0 && lLo >= 0 && lFt >= 0 && rUp >= 0 && rLo >= 0 && rFt >= 0);
    glm::vec3 footTargetL(0.0f), footTargetR(0.0f);
    glm::quat footRotL(1.0f, 0.0f, 0.0f, 0.0f), footRotR(1.0f, 0.0f, 0.0f, 0.0f);
    if (hasLegs) {
      footTargetL = worldPos[lFt];
      footTargetR = worldPos[rFt];
      footRotL = worldQ[lFt];
      footRotR = worldQ[rFt];
    }

    const glm::vec3 crouchDropRoot = qFromCanon * glm::vec3(0.0f, -0.27f * crouch * unitScale, -0.035f * crouch * unitScale);
    localT[targetHipsNode_] += targetHipsParentInvRotScale_ * crouchDropRoot;
    recomputeWorld();

    if (hasLegs) {
      const glm::vec3 poleL = worldPos[lUp] + qFromCanon * glm::vec3(+0.06f, +0.16f, +0.65f) * unitScale;
      const glm::vec3 poleR = worldPos[rUp] + qFromCanon * glm::vec3(-0.06f, +0.16f, +0.65f) * unitScale;
      solveTwoBoneIK(lUp, lLo, lFt, footTargetL, poleL, crouch);
      solveTwoBoneIK(rUp, rLo, rFt, footTargetR, poleR, crouch);

      auto restoreFoot = [&](int32_t ftIdx, const glm::quat& plantedWorldQ) {
        const int32_t p = target_->nodes[ftIdx].parent;
        const glm::quat parentQ = (p >= 0) ? worldQ[p] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::quat blended = glm::normalize(glm::slerp(worldQ[ftIdx], plantedWorldQ, crouch));
        localR[ftIdx] = glm::normalize(glm::inverse(parentQ) * blended);
      };
      restoreFoot(lFt, footRotL);
      restoreFoot(rFt, footRotR);
      recomputeWorld();
    }
  }

  // 2. Two-Bone Weapon-Hold Arm IK + Clavicle Protraction + Forearm Twist + Grip Fingers
  if (holdW > 0.01f) {
    const int32_t spine2Idx = findNode("Spine2");
    const int32_t rClav = findNode("RightShoulder");
    const int32_t spine1Idx = findNode("Spine1");
    const int32_t headIdx = findNode("Head");
    const int32_t neckIdx = findNode("Neck");
    const int32_t rArm = findNode("RightArm");
    const int32_t rFore = findNode("RightForeArm");
    const int32_t rHand = findNode("RightHand");
    const int32_t lClav = findNode("LeftShoulder");
    const int32_t lArm = findNode("LeftArm");
    const int32_t lFore = findNode("LeftForeArm");
    const int32_t lHand = findNode("LeftHand");

    const float rawAds = std::clamp(overlay->aimWeight, 0.0f, 1.0f);
    const float ads = rawAds * rawAds * (3.0f - 2.0f * rawAds);
    const float rawSprint = std::clamp(overlay->sprintLean, 0.0f, 1.0f) * (1.0f - ads);
    const float sprintPort = rawSprint * rawSprint * (3.0f - 2.0f * rawSprint);
    const float pitch = std::clamp(overlay->headLookPitch, -0.75f, 0.75f);
    const float yawLook = std::clamp(overlay->headLookYaw * 0.35f, -0.32f, 0.32f);
    const float recoil = std::clamp(overlay->recoilKick, 0.0f, 1.0f);
    const float rel = std::clamp(overlay->reloadProgress, 0.0f, 1.0f);
    const std::string effWeaponId = !overlay->weaponId.empty()
      ? overlay->weaponId
      : (overlay->twoHandedWeapon ? std::string("carbine") : std::string("pistol"));
    const auto magKindEnum = static_cast<WeaponMagKind>(std::clamp(overlay->weaponMagKind, 0, 2));
    const WeaponReloadKinematics relKin = WeaponSystem3D::evaluateReloadKinematics(effWeaponId, magKindEnum, rel);
    const float relTilt = relKin.cantEnvelope;
    const float t = overlay->timeSec + overlay->seed * 7.13f;
    const float breathY = std::sin(t * 1.65f) * 0.003f * (1.0f - 0.7f * ads);
    const float strideY = std::sin(t * 8.6f) * 0.008f * sprintPort;
    const float strideX = std::cos(t * 4.3f) * 0.011f * sprintPort;

    // Authentic ~15-deg bladed marksman chest stance for two-handed firearms:
    // pockets the right shoulder back while advancing the left support shoulder toward the foregrip.
    float chestBladeRad = 0.0f;
    if (overlay->twoHandedWeapon) {
      const float bladeW = holdW * (1.0f - 0.45f * sprintPort) * (1.0f - std::clamp(overlay->koProgress, 0.0f, 1.0f));
      chestBladeRad = 0.25f * bladeW;
      const glm::vec3 upWorld = qFromCanon * glm::vec3(0.0f, 1.0f, 0.0f);
      if (spine1Idx >= 0) rotateBoneWorld(spine1Idx, glm::angleAxis(-0.11f * bladeW, upWorld), 1.0f);
      if (spine2Idx >= 0) rotateBoneWorld(spine2Idx, glm::angleAxis(-0.14f * bladeW, upWorld), 1.0f);
      if (neckIdx >= 0)   rotateBoneWorld(neckIdx,   glm::angleAxis(+0.10f * bladeW, upWorld), 1.0f);
      if (headIdx >= 0)   rotateBoneWorld(headIdx,   glm::angleAxis(+0.15f * bladeW, upWorld), 1.0f);
    }

    const glm::vec3 spine2C = (spine2Idx >= 0)
      ? (qToCanon * worldPos[spine2Idx])
      : glm::vec3(0.0f, 1.30f * unitScale, 0.0f);

    // Subtle operator glance down toward the magwell while indexing the fresh magazine (r in 0.30..0.76)
    if (rel > 0.30f && rel < 0.76f) {
      const float glance = std::sin(std::clamp((rel - 0.30f) / 0.44f, 0.0f, 1.0f) * kPi) * holdW;
      const glm::quat glanceWorld = glm::normalize(
        glm::angleAxis(0.16f * glance, qFromCanon * glm::vec3(1.0f, 0.0f, 0.0f)) *
        glm::angleAxis(0.08f * glance, qFromCanon * glm::vec3(0.0f, 1.0f, 0.0f))
      );
      if (neckIdx >= 0) rotateBoneWorld(neckIdx, glanceWorld, 0.45f);
      if (headIdx >= 0) rotateBoneWorld(headIdx, glanceWorld, 0.55f);
    }

    glm::vec3 gripPosC(0.0f);
    float wYaw = 0.0f, wPitch = 0.0f, wRoll = 0.0f;

    if (overlay->twoHandedWeapon) {
      const float stockExtraZ = (effWeaponId == "dmr")
        ? 0.018f
        : ((effWeaponId == "smg") ? -0.022f : 0.0f);
      // Place pistol grip ~34 cm in front of Spine2 so the ~21.5 cm buttstock rests cleanly ON the front
      // of Julian's right pectoral shoulder pocket (+10..12 cm in front of Spine2), never inside his body!
      const glm::vec3 readyC(-0.116f * unitScale, spine2C.y + 0.042f * unitScale, spine2C.z + (0.338f + stockExtraZ) * unitScale);
      const glm::vec3 adsC  (-0.086f * unitScale, spine2C.y + 0.130f * unitScale, spine2C.z + (0.342f + stockExtraZ) * unitScale);
      gripPosC = glm::mix(readyC, adsC, ads * (1.0f - 0.45f * relTilt));
      gripPosC += glm::vec3(+0.052f, -0.010f, +0.038f) * (sprintPort * unitScale);
      // Push rifle forward (+Z) & inward (+X) during workspace reload cant so buttstock clears shoulder & lapel!
      gripPosC += (glm::vec3(+0.038f, +0.018f, +0.042f) * relTilt + relKin.gunImpulseCanon) * unitScale;
      gripPosC += glm::vec3(strideX, breathY + strideY + std::sin(pitch) * 0.14f + 0.010f * recoil, -(1.0f - std::cos(pitch)) * 0.07f - 0.026f * recoil);

      wYaw   = glm::mix(0.10f, 0.015f, ads) + 0.42f * sprintPort + 0.14f * relTilt + yawLook;
      wPitch = glm::mix(0.04f, 0.0f, ads) - pitch - 0.20f * sprintPort - 0.18f * relTilt - 0.10f * recoil;
      // Positive Z roll tilts the bottom of the magwell inward (+X) toward Julian's left hip pouch!
      wRoll  = glm::mix(0.04f, 0.02f, ads) + 0.30f * relTilt;
    } else {
      const glm::vec3 readyC(-0.042f * unitScale, spine2C.y + 0.088f * unitScale, spine2C.z + 0.325f * unitScale);
      const glm::vec3 adsC  (-0.018f * unitScale, spine2C.y + 0.156f * unitScale, spine2C.z + 0.365f * unitScale);
      const glm::vec3 sprintRetC(-0.125f * unitScale, spine2C.y + 0.135f * unitScale, spine2C.z + 0.235f * unitScale);
      gripPosC = glm::mix(glm::mix(readyC, adsC, ads * (1.0f - 0.55f * relTilt)), sprintRetC, sprintPort);
      gripPosC += (glm::vec3(+0.030f, -0.016f, -0.050f) * relTilt + relKin.gunImpulseCanon) * unitScale;
      gripPosC += glm::vec3(strideX * 0.5f, breathY + strideY + std::sin(pitch) * 0.135f + 0.018f * recoil, -(1.0f - std::cos(pitch)) * 0.065f - 0.042f * recoil);

      wYaw   = glm::mix(0.03f, 0.005f, ads) + 0.18f * sprintPort + 0.22f * relTilt + yawLook;
      wPitch = glm::mix(0.035f, 0.0f, ads) - pitch - 0.62f * sprintPort - 0.22f * relTilt - 0.22f * recoil;
      wRoll  = glm::mix(0.03f, 0.0f, ads) + 0.32f * relTilt;
    }

    const glm::quat weapRotC = glm::normalize(
      glm::angleAxis(wYaw, glm::vec3(0.0f, 1.0f, 0.0f)) *
      glm::angleAxis(wPitch, glm::vec3(1.0f, 0.0f, 0.0f)) *
      glm::angleAxis(wRoll, glm::vec3(0.0f, 0.0f, 1.0f))
    );

    // Hard analytical torso & shoulder clearance guard: guarantee no part of a rifle's buttstock
    // or receiver ever penetrates behind the front surface of the character's chest / suit / deltoid!
    if (overlay->twoHandedWeapon) {
      const float stockRearLen = (effWeaponId == "dmr")
        ? 0.236f
        : ((effWeaponId == "smg") ? 0.168f : 0.220f);
      const glm::vec3 stockSamples[5] = {
        glm::vec3(0.0f, +0.095f, -stockRearLen) * unitScale,
        glm::vec3(0.0f, +0.036f, -stockRearLen) * unitScale,
        glm::vec3(0.0f, -0.025f, -stockRearLen) * unitScale,
        glm::vec3(0.0f, +0.048f, -0.55f * stockRearLen) * unitScale,
        glm::vec3(0.0f, +0.055f, -0.045f) * unitScale,
      };
      const float bladeSlope = std::sin(chestBladeRad) * 0.62f;
      float maxPushForwardZ = 0.0f;
      for (const glm::vec3& localPt : stockSamples) {
        const glm::vec3 ptC = gripPosC + weapRotC * localPt;
        const float dy = ptC.y - spine2C.y;
        if (dy < -0.26f * unitScale || dy > +0.24f * unitScale) continue;
        const float nx = ptC.x / (0.245f * unitScale);
        if (std::abs(nx) >= 1.0f) continue;
        const float chestEllip = std::sqrt(std::max(0.0f, 1.0f - nx * nx));
        const float minFrontSurfaceZ = spine2C.z + (0.118f * chestEllip + 0.020f) * unitScale + bladeSlope * ptC.x;
        if (ptC.z < minFrontSurfaceZ) {
          maxPushForwardZ = std::max(maxPushForwardZ, minFrontSurfaceZ - ptC.z);
        }
      }
      gripPosC.z += maxPushForwardZ;
    }

    const glm::vec3 gripRootPos = qFromCanon * gripPosC;
    const glm::quat weapRootRot = glm::normalize(qFromCanon * weapRotC);
    if (overlay->outWeaponGripLocalPos) *overlay->outWeaponGripLocalPos = gripRootPos;
    if (overlay->outWeaponLocalRot) *overlay->outWeaponLocalRot = weapRootRot;

    if (rArm >= 0 && rFore >= 0 && rHand >= 0) {
      // Right Hand (Pistol Grip + Trigger)
      const glm::vec3 rF_c = glm::normalize(weapRotC * glm::normalize(glm::vec3(+0.30f, -0.34f, +0.89f)));
      const glm::vec3 rP_c = glm::normalize(weapRotC * glm::normalize(glm::vec3(+0.96f, +0.24f, +0.10f)));
      const glm::vec3 rAnchor_c = gripPosC + weapRotC * glm::vec3(0.0f, -0.012f, -0.004f);
      const glm::vec3 rWrist_c = rAnchor_c - rF_c * (0.060f * unitScale) - rP_c * (0.022f * unitScale);
      const glm::vec3 rWristRoot = qFromCanon * rWrist_c;

      // Left Hand (Foregrip / Handguard / Pistol Cup / Shared 6-Stage Physical Reload Kinematics)
      glm::vec3 lAnchorWeap(0.0f);
      glm::vec3 lF_weap(0.0f, 0.0f, 1.0f);
      glm::vec3 lP_weap(0.0f, 1.0f, 0.0f);
      if (overlay->twoHandedWeapon) {
        if (overlay->hasVerticalForegrip) {
          lAnchorWeap = overlay->weaponForegripLocal + glm::vec3(0.0f, -0.042f, 0.0f);
          lF_weap = glm::normalize(glm::vec3(-0.32f, -0.24f, +0.92f));
          lP_weap = glm::normalize(glm::vec3(-0.94f, +0.30f, +0.12f));
        } else {
          lAnchorWeap = overlay->weaponForegripLocal + glm::vec3(+0.012f, -0.022f, -0.004f);
          lF_weap = glm::normalize(glm::vec3(-0.84f, +0.14f, +0.52f));
          lP_weap = glm::normalize(glm::vec3(-0.12f, +0.97f, -0.20f));
        }
      } else {
        lAnchorWeap = glm::vec3(+0.022f, -0.020f, +0.012f);
        lF_weap = glm::normalize(glm::vec3(-0.22f, -0.30f, +0.93f));
        lP_weap = glm::normalize(glm::vec3(-0.95f, +0.26f, +0.14f));
      }

      float leftReloadCurl = 1.0f;
      if (relKin.overrideLeftHand && relKin.leftHandOverrideBlend > 0.001f) {
        const float rb = relKin.leftHandOverrideBlend;
        lAnchorWeap = glm::mix(lAnchorWeap, relKin.leftHandLocalAnchor, rb);
        lF_weap = glm::normalize(glm::mix(lF_weap, relKin.leftHandLocalF, rb));
        lP_weap = glm::normalize(glm::mix(lP_weap, relKin.leftHandLocalP, rb));
        leftReloadCurl = glm::mix(1.0f, relKin.leftFingerCurlScale, rb);
      }

      glm::vec3 lAnchor_c = gripPosC + weapRotC * lAnchorWeap;
      glm::vec3 lF_c = glm::normalize(weapRotC * lF_weap);
      glm::vec3 lP_c = glm::normalize(weapRotC * lP_weap);

      const glm::vec3 lWrist_c = lAnchor_c - lF_c * (0.060f * unitScale) - lP_c * (0.022f * unitScale);
      const glm::vec3 lWristRoot = qFromCanon * lWrist_c;
      const float leftHoldW = (overlay->twoHandedWeapon || rel > 0.001f)
        ? holdW
        : (holdW * (1.0f - sprintPort));

      // Clavicle protraction so shoulders reach cross-body naturally
      auto applyClavicle = [&](int32_t clavIdx, int32_t handIdx, const glm::vec3& wristTargetRoot, float w, float maxFrac) {
        if (clavIdx < 0 || handIdx < 0 || w <= 0.01f) return;
        const glm::vec3 cPos = worldPos[clavIdx];
        const glm::vec3 restVec = targetRestWorldPos_[handIdx] - targetRestWorldPos_[clavIdx];
        const glm::vec3 desVec = wristTargetRoot - cPos;
        if (glm::dot(restVec, restVec) < 1e-4f || glm::dot(desVec, desVec) < 1e-4f) return;
        const glm::quat fullSwing = rotationBetweenUnitVecs(glm::normalize(restVec), glm::normalize(desVec));
        const float halfCos = std::clamp(std::abs(fullSwing.w), 0.0f, 1.0f);
        const float ang = 2.0f * std::acos(halfCos);
        if (ang < 1e-4f) return;
        const float frac = std::min(maxFrac, (maxFrac + 0.05f) / ang) * w;
        rotateBoneWorld(clavIdx, fullSwing, frac);
      };
      applyClavicle(rClav, rHand, rWristRoot, holdW, 0.24f);
      applyClavicle(lClav, lHand, lWristRoot, leftHoldW, 0.36f);

      const glm::vec3 poleRRoot = worldPos[rArm] + qFromCanon * glm::vec3(-0.32f, -0.46f, -0.14f) * unitScale;
      solveTwoBoneIK(rArm, rFore, rHand, rWristRoot, poleRRoot, holdW);

      if (lArm >= 0 && lFore >= 0 && lHand >= 0 && leftHoldW > 0.01f) {
        const glm::vec3 poleLRoot = worldPos[lArm] + qFromCanon * glm::vec3(+0.26f, -0.48f, -0.10f) * unitScale;
        solveTwoBoneIK(lArm, lFore, lHand, lWristRoot, poleLRoot, leftHoldW);
      }

      // Align hand palm/knuckle basis + share 50% of pronation/supination twist onto ForeArm
      auto alignHandAndTwist = [&](int32_t foreIdx, int32_t handIdx, int sideIdx,
                                   const glm::vec3& desFCanon, const glm::vec3& desPCanon, float w) {
        if (foreIdx < 0 || handIdx < 0 || w <= 0.01f || !handBind_[sideIdx].valid) return;
        const glm::vec3 F = glm::normalize(qFromCanon * desFCanon);
        glm::vec3 P = qFromCanon * desPCanon;
        P -= F * glm::dot(P, F);
        if (glm::dot(P, P) < 1e-6f) return;
        P = glm::normalize(P);
        const glm::vec3 S = glm::normalize(glm::cross(F, P));
        const glm::mat3 M1(F, P, S);
        const glm::mat3 deltaM = M1 * glm::transpose(handBind_[sideIdx].restBasisRoot);
        const glm::quat desiredHandWorldQ = glm::normalize(glm::quat_cast(deltaM) * handBind_[sideIdx].restWorldQ);

        const glm::vec3 foreVec = worldPos[handIdx] - worldPos[foreIdx];
        if (glm::dot(foreVec, foreVec) > 1e-6f) {
          const glm::vec3 foreAxis = glm::normalize(foreVec);
          glm::quat wristDelta = desiredHandWorldQ * glm::inverse(worldQ[handIdx]);
          if (wristDelta.w < 0.0f) wristDelta = -wristDelta;
          const glm::vec3 proj = foreAxis * glm::dot(glm::vec3(wristDelta.x, wristDelta.y, wristDelta.z), foreAxis);
          const float twistLen2 = wristDelta.w * wristDelta.w + glm::dot(proj, proj);
          if (twistLen2 > 1e-6f) {
            const glm::quat qTwist = glm::normalize(glm::quat(wristDelta.w, proj.x, proj.y, proj.z));
            rotateBoneWorld(foreIdx, qTwist, 0.50f * w);
          }
        }

        const int32_t hp = target_->nodes[handIdx].parent;
        const glm::quat hpQ = (hp >= 0) ? worldQ[hp] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::quat finalHandQ = (w >= 0.999f)
          ? desiredHandWorldQ
          : glm::normalize(glm::slerp(worldQ[handIdx], desiredHandWorldQ, w));
        localR[handIdx] = glm::normalize(glm::inverse(hpQ) * finalHandQ);
        recomputeWorld();
      };

      alignHandAndTwist(rFore, rHand, 1, rF_c, rP_c, holdW);
      if (lFore >= 0 && lHand >= 0 && leftHoldW > 0.01f) {
        alignHandAndTwist(lFore, lHand, 0, lF_c, lP_c, leftHoldW);
      }

      // Per-finger tactical grip & trigger-discipline curls
      for (const auto& kv : fingerCurlByNode_) {
        const int32_t bn = kv.first;
        const FingerCurlInfo& fi = kv.second;
        const float sideW = (fi.side == 1) ? holdW : leftHoldW;
        if (sideW <= 0.01f) continue;

        float curlRad = 0.0f;
        if (fi.side == 1) {
          // Right hand: index finger rests inside trigger guard, middle/ring/pinky wrap grip
          if (fi.fingerKind == 1) {
            const float segBase = (fi.segIdx == 0) ? 0.36f : (fi.segIdx == 1 ? 0.72f : 0.46f);
            curlRad = (segBase + 0.24f * recoil) * sideW;
          } else if (fi.fingerKind == 0) {
            curlRad = 0.72f * fi.curlScale * sideW;
          } else {
            curlRad = 1.12f * fi.curlScale * sideW;
          }
        } else {
          // Left hand: C-cradle on rifle handguard vs firm wrap on vertical foregrip / pistol cup / magazine reload
          if (overlay->twoHandedWeapon && !overlay->hasVerticalForegrip && rel <= 0.001f) {
            curlRad = ((fi.fingerKind == 0) ? 0.54f : 0.84f) * fi.curlScale * sideW;
          } else {
            curlRad = ((fi.fingerKind == 0) ? 0.46f : 1.06f) * leftReloadCurl * fi.curlScale * sideW;
          }
        }
        // Reset phalanx to rest local rotation before applying clean grip curl so source fist/open poses don't fight
        const glm::quat grippedLocal = glm::normalize(target_->nodes[bn].restR * glm::angleAxis(curlRad, fi.localAxis));
        localR[bn] = glm::normalize(glm::slerp(localR[bn], grippedLocal, sideW));
      }
    }
  }

  // ---------------------------------------------------------------------------
  // 3. Living-City Civilian Two-Bone IK (PearPhone, Coffee Cup, Briefcase/Bag, Parcel, Conversation & Cower)
  // ---------------------------------------------------------------------------
  if (holdW <= 0.01f && civActionW > 0.01f) {
    const int32_t spine2 = findNode("Spine2");
    const int32_t neck   = findNode("Neck");
    const int32_t head   = findNode("Head");
    const int32_t rArm   = findNode("RightArm");
    const int32_t rFore  = findNode("RightForeArm");
    const int32_t rHand  = findNode("RightHand");
    const int32_t lArm   = findNode("LeftArm");
    const int32_t lFore  = findNode("LeftForeArm");
    const int32_t lHand  = findNode("LeftHand");

    if (spine2 >= 0) {
      const glm::vec3 sp2C = qToCanon * worldPos[spine2];
      const float t = overlay->timeSec + overlay->seed;

      if (cowerW > 0.01f) {
        // Defensive cower: hunch upper spine + raise both hands to shield head
        rotateBoneWorld(spine2, glm::angleAxis(+0.42f * cowerW, qFromCanon * glm::vec3(1.0f, 0.0f, 0.0f)), 1.0f);
        if (head >= 0) rotateBoneWorld(head, glm::angleAxis(+0.35f * cowerW, qFromCanon * glm::vec3(1.0f, 0.0f, 0.0f)), 1.0f);
        const glm::vec3 spNowC = qToCanon * worldPos[spine2];
        if (rArm >= 0 && rFore >= 0 && rHand >= 0) {
          const glm::vec3 tgtR = qFromCanon * (spNowC + glm::vec3(-0.13f, +0.23f, +0.16f) * unitScale);
          const glm::vec3 polR = worldPos[rArm] + qFromCanon * glm::vec3(-0.24f, -0.32f, +0.12f) * unitScale;
          solveTwoBoneIK(rArm, rFore, rHand, tgtR, polR, cowerW);
        }
        if (lArm >= 0 && lFore >= 0 && lHand >= 0) {
          const glm::vec3 tgtL = qFromCanon * (spNowC + glm::vec3(+0.13f, +0.23f, +0.16f) * unitScale);
          const glm::vec3 polL = worldPos[lArm] + qFromCanon * glm::vec3(+0.24f, -0.32f, +0.12f) * unitScale;
          solveTwoBoneIK(lArm, lFore, lHand, tgtL, polL, cowerW);
        }
      } else {
        const float phoneW  = std::clamp(overlay->phoneLookWeight, 0.0f, 1.0f);
        const float cupW    = std::clamp(overlay->carryCupWeight, 0.0f, 1.0f);
        const float sideW   = std::clamp(overlay->carrySideWeight, 0.0f, 1.0f);
        const float parcelW = std::clamp(overlay->carryParcelWeight, 0.0f, 1.0f);
        const float talkW   = std::clamp(overlay->talkGestureWeight, 0.0f, 1.0f);

        if (phoneW > 0.01f) {
          // Glance down at glowing PearPhone held in right hand
          if (neck >= 0) rotateBoneWorld(neck, glm::angleAxis(+0.20f * phoneW, qFromCanon * glm::vec3(1.0f, 0.0f, 0.0f)), 1.0f);
          if (head >= 0) rotateBoneWorld(head, glm::angleAxis(+0.28f * phoneW, qFromCanon * glm::vec3(1.0f, 0.0f, 0.0f)), 1.0f);
          if (rArm >= 0 && rFore >= 0 && rHand >= 0) {
            const glm::vec3 tgtR = qFromCanon * (sp2C + glm::vec3(-0.09f, -0.02f, +0.27f) * unitScale);
            const glm::vec3 polR = worldPos[rArm] + qFromCanon * glm::vec3(-0.22f, -0.44f, -0.08f) * unitScale;
            solveTwoBoneIK(rArm, rFore, rHand, tgtR, polR, phoneW);
          }
        } else if (parcelW > 0.01f) {
          // Two-handed courier parcel box carry at waist height
          if (rArm >= 0 && rFore >= 0 && rHand >= 0) {
            const glm::vec3 tgtR = qFromCanon * (sp2C + glm::vec3(-0.14f, -0.15f, +0.26f) * unitScale);
            const glm::vec3 polR = worldPos[rArm] + qFromCanon * glm::vec3(-0.26f, -0.40f, -0.10f) * unitScale;
            solveTwoBoneIK(rArm, rFore, rHand, tgtR, polR, parcelW);
          }
          if (lArm >= 0 && lFore >= 0 && lHand >= 0) {
            const glm::vec3 tgtL = qFromCanon * (sp2C + glm::vec3(+0.14f, -0.15f, +0.26f) * unitScale);
            const glm::vec3 polL = worldPos[lArm] + qFromCanon * glm::vec3(+0.26f, -0.40f, -0.10f) * unitScale;
            solveTwoBoneIK(lArm, lFore, lHand, tgtL, polL, parcelW);
          }
        } else if (cupW > 0.01f && rArm >= 0 && rFore >= 0 && rHand >= 0) {
          // Steady right-hand takeout coffee carry (occasional sip motion!)
          const float sipCycle = std::max(0.0f, std::sin(t * 0.55f) - 0.82f) / 0.18f;
          const glm::vec3 cupOff = glm::mix(glm::vec3(-0.14f, -0.08f, +0.23f), glm::vec3(-0.04f, +0.16f, +0.20f), sipCycle);
          const glm::vec3 tgtR = qFromCanon * (sp2C + cupOff * unitScale);
          const glm::vec3 polR = worldPos[rArm] + qFromCanon * glm::vec3(-0.24f, -0.42f, -0.08f) * unitScale;
          solveTwoBoneIK(rArm, rFore, rHand, tgtR, polR, cupW);
        } else if (sideW > 0.01f && rArm >= 0 && rFore >= 0 && rHand >= 0) {
          // Outward hip clearance for leather briefcase / luxury shopping bag
          const glm::vec3 tgtR = qFromCanon * (sp2C + glm::vec3(-0.25f, -0.43f, +0.03f) * unitScale);
          const glm::vec3 polR = worldPos[rArm] + qFromCanon * glm::vec3(-0.30f, -0.22f, -0.14f) * unitScale;
          solveTwoBoneIK(rArm, rFore, rHand, tgtR, polR, sideW * 0.72f);
        }

        if (talkW > 0.01f) {
          // Natural sidewalk conversation head nods/turns & expressive left-hand gesture
          const float nod = std::sin(t * 2.4f) * 0.09f * talkW;
          const float yawLook = std::sin(t * 1.15f + 1.1f) * 0.14f * talkW;
          if (head >= 0) {
            rotateBoneWorld(head, glm::angleAxis(nod, qFromCanon * glm::vec3(1.0f, 0.0f, 0.0f)), 1.0f);
            rotateBoneWorld(head, glm::angleAxis(yawLook, glm::vec3(0.0f, 1.0f, 0.0f)), 1.0f);
          }
          if (lArm >= 0 && lFore >= 0 && lHand >= 0 && parcelW <= 0.01f) {
            const float gWave = 0.5f + 0.5f * std::sin(t * 1.85f);
            const glm::vec3 tgtL = qFromCanon * (sp2C + glm::vec3(+0.16f + 0.05f * gWave, -0.14f + 0.08f * gWave, +0.22f) * unitScale);
            const glm::vec3 polL = worldPos[lArm] + qFromCanon * glm::vec3(+0.26f, -0.42f, -0.10f) * unitScale;
            solveTwoBoneIK(lArm, lFore, lHand, tgtL, polL, talkW * (0.35f + 0.45f * gWave));
          }
        }
      }
    }
  }
}

void CharacterAnimator::buildPaletteFromTargetLocals(
  const std::vector<glm::vec3>& localT,
  const std::vector<glm::quat>& localR,
  const std::vector<glm::vec3>& localS,
  std::array<glm::mat4, kMaxSkinBones>& outPalette
) const {
  const size_t n = target_->nodes.size();
  std::vector<glm::mat4> world(n, glm::mat4(1.0f));
  for (int32_t idx : targetTopoOrder_) {
    const glm::mat4 local =
      glm::translate(glm::mat4(1.0f), localT[idx]) *
      glm::mat4_cast(localR[idx]) *
      glm::scale(glm::mat4(1.0f), localS[idx]);
    const int32_t p = target_->nodes[idx].parent;
    world[idx] = (p >= 0) ? (world[p] * local) : local;
  }

  const size_t jointCount = std::min<size_t>(kMaxSkinBones, target_->skin.jointNodeIndices.size());
  for (size_t ji = 0; ji < jointCount; ++ji) {
    const int32_t jn = target_->skin.jointNodeIndices[ji];
    if (jn >= 0 && static_cast<size_t>(jn) < n) {
      outPalette[ji] = world[jn] * target_->skin.inverseBindMatrices[ji];
    }
  }
}

glm::vec3 CharacterAnimator::animatedBonePos(
  const std::string& canonicalName,
  const std::array<glm::mat4, kMaxSkinBones>& palette,
  const glm::vec3& fallback
) const {
  auto it = canonicalToSkinJoint_.find(canonicalName);
  if (it == canonicalToSkinJoint_.end()) return fallback;
  const uint32_t ji = it->second;
  if (ji >= kMaxSkinBones || ji >= skinJointBindOriginMesh_.size()) return fallback;
  return glm::vec3(palette[ji] * skinJointBindOriginMesh_[ji]);
}

} // namespace westgate
