#include "westgate/PlayerController.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>

namespace westgate {

namespace {
inline bool finite3(const glm::vec3& v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
} // namespace

void PlayerController::init(PhysicsWorld* physics, const glm::vec3& startPos, float startYawDeg) {
  physics_ = physics;
  yaw_ = glm::radians(std::isfinite(startYawDeg) ? startYawDeg : 0.0f);
  pitch_ = -0.18f;
  currentSpeed_ = 0.0f;
  stepAccum_ = 0.0f;
  if (physics_) {
    physics_->setCharacterPosition(startPos);
  }
}

void PlayerController::teleport(const glm::vec3& pos, float yawDeg) {
  if (!finite3(pos)) return;
  yaw_ = glm::radians(std::isfinite(yawDeg) ? yawDeg : 0.0f);
  currentSpeed_ = 0.0f;
  if (physics_) {
    physics_->setCharacterPosition(pos + glm::vec3(0.0f, 0.35f, 0.0f));
  }
}

glm::vec3 PlayerController::forwardXZ() const {
  const float safeYaw = std::isfinite(yaw_) ? yaw_ : 0.0f;
  return glm::normalize(glm::vec3(std::sin(safeYaw), 0.0f, std::cos(safeYaw)));
}

glm::vec3 PlayerController::position() const {
  return physics_ ? physics_->characterPosition() : glm::vec3(0.0f);
}

bool PlayerController::grounded() const {
  return physics_ ? physics_->isCharacterGrounded() : false;
}

void PlayerController::update(float dt, const PlayerInputState& input) {
  steppedThisFrame_ = false;
  stepIntensity_ = 0.0f;

  const float safeDt = std::clamp(std::isfinite(dt) ? dt : (1.0f / 60.0f), 0.0001f, 0.05f);
  const float sens = std::clamp(std::isfinite(input.lookSensitivity) ? input.lookSensitivity : 1.0f, 0.10f, 4.0f);
  const float ySign = input.invertY ? -1.0f : 1.0f;
  const float dx = std::isfinite(input.lookDeltaX) ? input.lookDeltaX : 0.0f;
  const float dy = std::isfinite(input.lookDeltaY) ? input.lookDeltaY : 0.0f;
  if (!std::isfinite(yaw_)) yaw_ = 0.0f;
  if (!std::isfinite(pitch_)) pitch_ = -0.18f;

  yaw_ = std::remainder(yaw_ - dx * 0.0024f * sens, glm::two_pi<float>());
  const float minPitch = input.firstPersonLook ? -1.32f : -0.85f;
  const float maxPitch = input.firstPersonLook ?  1.28f :  0.55f;
  pitch_ = std::clamp(pitch_ - dy * 0.0021f * sens * ySign, minPitch, maxPitch);

  const glm::vec3 fwd(std::sin(yaw_), 0.0f, std::cos(yaw_));
  const glm::vec3 right(-std::cos(yaw_), 0.0f, std::sin(yaw_));

  glm::vec3 wishDir = fwd * input.moveForward + right * input.moveRight;
  const float wishLen = glm::length(wishDir);
  if (wishLen > 1e-4f) wishDir /= wishLen;

  crouching_ = input.crouch && grounded();
  sprinting_ = input.sprint && !input.crouch && wishLen > 0.2f;
  const float targetSpeed = wishLen > 0.05f ? (input.crouch ? 2.8f : (sprinting_ ? 8.6f : 4.8f)) : 0.0f;
  const float accel = targetSpeed > currentSpeed_ ? 14.0f : 18.0f;
  currentSpeed_ += (targetSpeed - currentSpeed_) * std::min(1.0f, accel * safeDt);
  if (!std::isfinite(currentSpeed_)) currentSpeed_ = 0.0f;

  const glm::vec3 desiredVel = wishDir * currentSpeed_;
  if (physics_) {
    physics_->updateCharacter(safeDt, desiredVel, input.jump);
  }

  if (grounded() && currentSpeed_ > 0.6f) {
    const float strideLen = sprinting_ ? 2.65f : 1.75f;
    stepAccum_ += (currentSpeed_ * safeDt) / strideLen;
    if (stepAccum_ >= 1.0f) {
      stepAccum_ -= 1.0f;
      steppedThisFrame_ = true;
      stepIntensity_ = std::clamp(currentSpeed_ / 8.6f, 0.25f, 1.0f);
    }
  } else {
    stepAccum_ = 0.0f;
  }

  // Third-person over-shoulder camera with Jolt static-world wall-clipping raycast
  glm::vec3 pos = position();
  if (!finite3(pos)) pos = glm::vec3(0.0f, 3.0f, 0.0f);
  const glm::vec3 pivot = pos + glm::vec3(0.0f, input.crouch ? 1.05f : 1.38f, 0.0f);
  const glm::vec3 camDir = glm::normalize(glm::vec3(
    std::sin(yaw_) * std::cos(pitch_),
    std::sin(pitch_),
    std::cos(yaw_) * std::cos(pitch_)
  ));
  const glm::vec3 shoulderOffset = right * 0.42f;
  glm::vec3 camTarget = pivot + shoulderOffset;
  // Pull shoulder offset back toward spine if shoulder itself clips into a stairwell wall
  if (physics_) {
    const RaycastHit shoulderHit = physics_->raycastStatic(pivot, right, 0.52f);
    if (shoulderHit.hit && shoulderHit.distance < 0.48f) {
      camTarget = pivot + right * std::max(0.0f, shoulderHit.distance - 0.14f);
    }
  }

  float dist = camDist_;
  if (physics_) {
    const RaycastHit hit = physics_->raycastStatic(camTarget, -camDir, camDist_);
    if (hit.hit && std::isfinite(hit.distance)) {
      dist = std::max(0.65f, hit.distance - 0.25f);
    }
  }

  cameraTarget_ = camTarget + camDir * 10.0f;
  cameraPos_ = camTarget - camDir * dist;
  if (!finite3(cameraPos_) || !finite3(cameraTarget_) || glm::distance(cameraPos_, cameraTarget_) < 0.25f) {
    cameraPos_ = pivot - glm::vec3(0.0f, -0.5f, 3.2f);
    cameraTarget_ = pivot + glm::vec3(0.0f, 0.0f, 6.0f);
  }
}

} // namespace westgate
