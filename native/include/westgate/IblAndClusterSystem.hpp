#pragma once

#include "westgate/GameSession.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace westgate {

// ---------------------------------------------------------------------------
// 1. Physically-Based Split-Sum HDR Image-Based Lighting (IBL) Constants
// ---------------------------------------------------------------------------
constexpr uint32_t kIblCubeBaseSize = 64;
constexpr uint32_t kIblCubeMipCount = 6; // 64, 32, 16, 8, 4, 2 (mip 5 = cosine diffuse irradiance)
constexpr uint32_t kIblBrdfLutSize  = 128;

enum class IblEnvironmentProbe : uint8_t {
  ClearDay    = 0,
  GoldenDusk  = 1,
  NeonNight   = 2,
};

struct BakedCubemapMip {
  uint32_t size = 0;
  // 6 contiguous faces (+X, -X, +Y, -Y, +Z, -Z), each size * size * 4 IEEE-754 float16 values (RGBA16Float)
  std::vector<uint16_t> rgba16f;
};

struct BakedIblResources {
  std::array<std::array<BakedCubemapMip, kIblCubeMipCount>, 3> envProbes; // [ClearDay, GoldenDusk, NeonNight]
  // 128 x 128 x 4 float16 (RGBA16Float): R = Split-Sum Scale, G = Split-Sum Bias, B = Directional Albedo E(mu, rough), A = 1.0
  std::vector<uint16_t> brdfLutRgba16f;
};

uint16_t float32ToHalf16(float value);
float half16ToFloat32(uint16_t h);

glm::vec3 cubemapTexelDirection(uint32_t face, float uNorm, float vNorm);
BakedIblResources bakeWestgateIblResources();

// ---------------------------------------------------------------------------
// 2. 3D Froxel Clustered Forward Local Lighting (256 Point & Spot Lights)
// ---------------------------------------------------------------------------
constexpr uint32_t kClusterGridX      = 16;
constexpr uint32_t kClusterGridY      = 9;
constexpr uint32_t kClusterGridZ      = 16;
constexpr uint32_t kTotalClusters     = kClusterGridX * kClusterGridY * kClusterGridZ; // 2,304 froxels
constexpr uint32_t kMaxClusterLights  = 256;
constexpr uint32_t kMaxClusterIndices = 32768;

struct alignas(16) GpuClusterLight {
  glm::vec4 posAndRadius{0.0f};      // xyz = world position, w = cutoff radius
  glm::vec4 colorAndIntensity{0.0f}; // rgb = sRGB/linear color, w = luminous intensity
  glm::vec4 dirAndSpot{0.0f, -1.0f, 0.0f, -2.0f}; // xyz = unit spot dir, w = cosOuter (< -1.0 => omnidirectional point light)
};
static_assert(sizeof(GpuClusterLight) == 48, "GpuClusterLight must be 48 bytes (3 x vec4)");

struct ClusteredLightTelemetry {
  uint32_t activeLightCount = 0;
  uint32_t populatedClusters = 0;
  uint32_t totalLightAssignments = 0;
  uint32_t maxLightsInFroxel = 0;
};

struct ClusteredLightFrameData {
  std::array<GpuClusterLight, kMaxClusterLights> lights{};
  // Each cluster stores {offsetInIndices, lightCount}
  std::array<glm::uvec2, kTotalClusters> clusterGrid{};
  std::array<uint32_t, kMaxClusterIndices> lightIndices{};
  glm::vec4 zSliceParams{0.15f, 260.0f, 1.0f, 0.0f}; // x = zNear, y = zFar, z = logScale, w = logBias
  ClusteredLightTelemetry stats{};
};

void buildClusteredLightGrid(
  const std::vector<DynamicPointLight>& inputLights,
  const glm::mat4& viewMatrix,
  const glm::vec3& camPos,
  float fovYRadians,
  float aspect,
  float clusterZNear,
  float clusterZFar,
  uint32_t maxAllowedLights,
  ClusteredLightFrameData& outData
);

} // namespace westgate
