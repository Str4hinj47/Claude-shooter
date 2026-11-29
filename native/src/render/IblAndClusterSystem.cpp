#include "westgate/IblAndClusterSystem.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace westgate {

namespace {
constexpr float kPi = 3.14159265358979323846f;

float radicalInverseVdC(uint32_t bits) {
  bits = (bits << 16u) | (bits >> 16u);
  bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
  bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
  bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
  bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
  return static_cast<float>(bits) * 2.3283064365386963e-10f;
}

glm::vec2 hammersley2D(uint32_t i, uint32_t n) {
  return glm::vec2(static_cast<float>(i) / static_cast<float>(std::max(1u, n)), radicalInverseVdC(i));
}

glm::vec3 importanceSampleGGX(const glm::vec2& xi, const glm::vec3& n, float roughness) {
  const float a = std::max(0.02f, roughness * roughness);
  const float phi = 2.0f * kPi * xi.x;
  const float cosTheta = std::sqrt((1.0f - xi.y) / std::max(1e-6f, 1.0f + (a * a - 1.0f) * xi.y));
  const float sinTheta = std::sqrt(std::max(0.0f, 1.0f - cosTheta * cosTheta));

  const glm::vec3 hLocal(std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta);
  const glm::vec3 up = (std::abs(n.z) < 0.999f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
  const glm::vec3 tangent = glm::normalize(glm::cross(up, n));
  const glm::vec3 bitangent = glm::cross(n, tangent);
  return glm::normalize(tangent * hLocal.x + bitangent * hLocal.y + n * hLocal.z);
}

float geometrySchlickGGX_IBL(float ndotv, float roughness) {
  const float a = roughness;
  const float k = (a * a) * 0.5f;
  return ndotv / std::max(1e-5f, ndotv * (1.0f - k) + k);
}

float geometrySmith_IBL(float ndotv, float ndotl, float roughness) {
  return geometrySchlickGGX_IBL(ndotv, roughness) * geometrySchlickGGX_IBL(ndotl, roughness);
}

float hash11(float p) {
  float x = std::sin(p * 127.1f) * 43758.5453f;
  return x - std::floor(x);
}

// Physically-motivated HDR panoramic environment for Westgate Bay (Sky + Ocean + Downtown Skyline + Ground Bounce)
glm::vec3 evalWestgatePanoramaHdr(const glm::vec3& dir, IblEnvironmentProbe probe) {
  const glm::vec3 d = glm::normalize(dir);
  const float az = std::atan2(d.x, d.z); // [-pi..pi]
  const float sector = std::floor((az + kPi) / (2.0f * kPi) * 28.0f);
  const float bldgH = 0.04f + 0.16f * hash11(sector * 3.17f + 1.9f);
  // West (-X) faces Pacific Ocean; East/Center faces Downtown Westgate glass towers & hills
  const float oceanSide = glm::smoothstep(-0.15f, -0.75f, d.x);
  const float urbanMask = (1.0f - oceanSide * 0.85f);

  if (probe == IblEnvironmentProbe::ClearDay) {
    const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.46f, 0.74f, 0.48f));
    if (d.y >= 0.0f) {
      // Rayleigh zenith-to-horizon gradient + Cornette-Shanks solar corona
      const glm::vec3 zenith(0.065f, 0.245f, 0.88f);
      const glm::vec3 horizon(0.46f, 0.66f, 0.92f);
      glm::vec3 col = glm::mix(horizon, zenith, std::pow(d.y, 0.52f));
      const float sunCos = std::max(0.0f, glm::dot(d, sunDir));
      col += glm::vec3(1.05f, 0.96f, 0.82f) * (0.45f * std::pow(sunCos, 12.0f) + 6.5f * std::pow(sunCos, 180.0f));
      // Subtle sunlit downtown glass skyline silhouette near horizon for realistic car-door reflections
      if (d.y < bldgH * urbanMask) {
        const glm::vec3 facade = glm::mix(glm::vec3(0.18f, 0.22f, 0.28f), glm::vec3(0.48f, 0.58f, 0.72f), hash11(sector * 7.1f));
        col = glm::mix(col, facade, 0.65f);
      }
      return col;
    } else {
      // Lower hemisphere: sunlit asphalt/coastal sand + Pacific ocean specular bounce
      const float down = std::clamp(-d.y, 0.0f, 1.0f);
      const glm::vec3 oceanBounce = glm::mix(glm::vec3(0.24f, 0.44f, 0.68f), glm::vec3(0.03f, 0.11f, 0.22f), std::pow(down, 0.45f));
      const glm::vec3 urbanBounce = glm::mix(glm::vec3(0.26f, 0.27f, 0.29f), glm::vec3(0.09f, 0.095f, 0.10f), std::pow(down, 0.55f));
      return glm::mix(urbanBounce, oceanBounce, oceanSide);
    }
  }

  if (probe == IblEnvironmentProbe::GoldenDusk) {
    const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.88f, 0.14f, 0.45f)); // Pacific sunset!
    if (d.y >= 0.0f) {
      const glm::vec3 zenith(0.055f, 0.095f, 0.34f);
      const glm::vec3 horizon(0.88f, 0.36f, 0.14f);
      glm::vec3 col = glm::mix(horizon, zenith, std::pow(d.y, 0.48f));
      const float sunCos = std::max(0.0f, glm::dot(d, sunDir));
      col += glm::vec3(1.65f, 0.62f, 0.18f) * (0.85f * std::pow(sunCos, 6.0f) + 7.5f * std::pow(sunCos, 120.0f));
      if (d.y < bldgH * urbanMask) {
        const float litWin = (hash11(sector * 11.3f + std::floor(d.y * 45.0f)) >= 0.55f) ? 1.0f : 0.0f;
        const glm::vec3 duskTower = glm::vec3(0.07f, 0.06f, 0.09f) + glm::vec3(0.95f, 0.52f, 0.18f) * (litWin * 0.55f);
        col = glm::mix(col, duskTower, 0.78f);
      }
      return col;
    } else {
      const float down = std::clamp(-d.y, 0.0f, 1.0f);
      const glm::vec3 sunsetSea = glm::mix(glm::vec3(0.75f, 0.30f, 0.12f), glm::vec3(0.04f, 0.05f, 0.10f), std::pow(down, 0.42f));
      const glm::vec3 duskStreet = glm::mix(glm::vec3(0.20f, 0.13f, 0.11f), glm::vec3(0.05f, 0.045f, 0.055f), std::pow(down, 0.55f));
      return glm::mix(duskStreet, sunsetSea, oceanSide);
    }
  }

  // NeonNight: Deep indigo night sky + neon/warm downtown tower windows + sodium street bounce
  if (d.y >= 0.0f) {
    const glm::vec3 zenith(0.006f, 0.012f, 0.036f);
    const glm::vec3 horizon(0.038f, 0.056f, 0.115f);
    glm::vec3 col = glm::mix(horizon, zenith, std::pow(d.y, 0.55f));
    const glm::vec3 moonDir = glm::normalize(glm::vec3(0.52f, 0.64f, -0.56f));
    const float moonCos = std::max(0.0f, glm::dot(d, moonDir));
    col += glm::vec3(0.24f, 0.34f, 0.58f) * (0.18f * std::pow(moonCos, 16.0f) + 1.4f * std::pow(moonCos, 220.0f));

    if (d.y < (bldgH + 0.05f) * urbanMask) {
      const float winCell = hash11(sector * 13.7f + std::floor(d.y * 60.0f) * 3.1f);
      glm::vec3 neon(0.012f, 0.016f, 0.028f);
      if (winCell > 0.62f) {
        const glm::vec3 palette = (winCell > 0.88f)
          ? glm::vec3(0.18f, 0.82f, 1.35f)   // Cyan penthouse/billboard
          : (winCell > 0.76f ? glm::vec3(1.25f, 0.26f, 0.62f) : glm::vec3(1.35f, 0.82f, 0.32f));
        neon += palette * 0.85f;
      }
      col = glm::mix(col, neon, 0.82f);
    }
    return col;
  } else {
    const float down = std::clamp(-d.y, 0.0f, 1.0f);
    const glm::vec3 nightHarbor = glm::mix(glm::vec3(0.035f, 0.055f, 0.11f), glm::vec3(0.005f, 0.010f, 0.022f), std::pow(down, 0.5f));
    const glm::vec3 nightAsphalt = glm::mix(glm::vec3(0.065f, 0.048f, 0.036f), glm::vec3(0.012f, 0.012f, 0.016f), std::pow(down, 0.55f));
    return glm::mix(nightAsphalt, nightHarbor, oceanSide);
  }
}

glm::vec3 sampleMip0Cubemap(const std::vector<glm::vec3>& mip0Linear, uint32_t size, const glm::vec3& dir) {
  const glm::vec3 d = glm::normalize(dir);
  const glm::vec3 ad = glm::abs(d);
  uint32_t face = 0;
  float ma = 1.0f;
  float u = 0.0f;
  float v = 0.0f;

  if (ad.x >= ad.y && ad.x >= ad.z) {
    ma = ad.x;
    if (d.x >= 0.0f) { face = 0; u = -d.z; v = -d.y; }
    else             { face = 1; u =  d.z; v = -d.y; }
  } else if (ad.y >= ad.x && ad.y >= ad.z) {
    ma = ad.y;
    if (d.y >= 0.0f) { face = 2; u =  d.x; v =  d.z; }
    else             { face = 3; u =  d.x; v = -d.z; }
  } else {
    ma = ad.z;
    if (d.z >= 0.0f) { face = 4; u =  d.x; v = -d.y; }
    else             { face = 5; u = -d.x; v = -d.y; }
  }

  const float s = 0.5f * (u / std::max(1e-6f, ma) + 1.0f) * static_cast<float>(size - 1);
  const float t = 0.5f * (v / std::max(1e-6f, ma) + 1.0f) * static_cast<float>(size - 1);
  const uint32_t x = std::min(size - 1, static_cast<uint32_t>(std::max(0.0f, std::round(s))));
  const uint32_t y = std::min(size - 1, static_cast<uint32_t>(std::max(0.0f, std::round(t))));
  return mip0Linear[(face * size * size) + y * size + x];
}

float sqDistPointAABB(const glm::vec3& p, const glm::vec3& bMin, const glm::vec3& bMax) {
  float sq = 0.0f;
  for (int i = 0; i < 3; ++i) {
    const float v = p[i];
    if (v < bMin[i]) sq += (bMin[i] - v) * (bMin[i] - v);
    if (v > bMax[i]) sq += (v - bMax[i]) * (v - bMax[i]);
  }
  return sq;
}

} // namespace

uint16_t float32ToHalf16(float value) {
  if (!std::isfinite(value)) return 0u;
  uint32_t fbits = 0;
  std::memcpy(&fbits, &value, sizeof(uint32_t));
  const uint32_t sign = (fbits >> 16u) & 0x8000u;
  int32_t exp = static_cast<int32_t>((fbits >> 23u) & 0xFFu) - 127 + 15;
  uint32_t mant = fbits & 0x007FFFFFu;

  if (exp <= 0) {
    if (exp < -10) return static_cast<uint16_t>(sign);
    mant = (mant | 0x00800000u) >> static_cast<uint32_t>(1 - exp);
    return static_cast<uint16_t>(sign | (mant >> 13u));
  }
  if (exp >= 31) {
    return static_cast<uint16_t>(sign | 0x7BFFu); // Clamp to max finite FP16 (65504.0)
  }
  return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp) << 10u) | (mant >> 13u));
}

float half16ToFloat32(uint16_t h) {
  const uint32_t sign = static_cast<uint32_t>(h & 0x8000u) << 16u;
  uint32_t exp = (h >> 10u) & 0x1Fu;
  uint32_t mant = h & 0x03FFu;
  uint32_t fbits = 0;
  if (exp == 0) {
    if (mant == 0) {
      fbits = sign;
    } else {
      exp = 1;
      while ((mant & 0x0400u) == 0u) {
        mant <<= 1u;
        --exp;
      }
      mant &= 0x03FFu;
      fbits = sign | ((exp + 127 - 15) << 23u) | (mant << 13u);
    }
  } else if (exp == 31) {
    fbits = sign | 0x7F800000u | (mant << 13u);
  } else {
    fbits = sign | ((exp + 127 - 15) << 23u) | (mant << 13u);
  }
  float out = 0.0f;
  std::memcpy(&out, &fbits, sizeof(float));
  return out;
}

glm::vec3 cubemapTexelDirection(uint32_t face, float uNorm, float vNorm) {
  switch (face) {
    case 0: return glm::normalize(glm::vec3( 1.0f, -vNorm, -uNorm)); // +X
    case 1: return glm::normalize(glm::vec3(-1.0f, -vNorm,  uNorm)); // -X
    case 2: return glm::normalize(glm::vec3( uNorm,  1.0f,  vNorm)); // +Y
    case 3: return glm::normalize(glm::vec3( uNorm, -1.0f, -vNorm)); // -Y
    case 4: return glm::normalize(glm::vec3( uNorm, -vNorm,  1.0f)); // +Z
    default:return glm::normalize(glm::vec3(-uNorm, -vNorm, -1.0f)); // -Z
  }
}

BakedIblResources bakeWestgateIblResources() {
  BakedIblResources out{};

  // 1. Bake 3 Time-of-Day Prefiltered HDR Cubemaps (Mips 0..4 = Specular GGX, Mip 5 = Cosine Diffuse Irradiance)
  const IblEnvironmentProbe probes[3] = {
    IblEnvironmentProbe::ClearDay,
    IblEnvironmentProbe::GoldenDusk,
    IblEnvironmentProbe::NeonNight,
  };

  std::vector<glm::vec3> mip0Linear(6u * kIblCubeBaseSize * kIblCubeBaseSize);

  for (size_t pi = 0; pi < 3; ++pi) {
    const IblEnvironmentProbe probe = probes[pi];

    // Mip 0: Full-res 64x64x6 analytic Westgate Bay HDR environment
    {
      BakedCubemapMip& m0 = out.envProbes[pi][0];
      m0.size = kIblCubeBaseSize;
      m0.rgba16f.resize(6u * m0.size * m0.size * 4u);
      for (uint32_t face = 0; face < 6; ++face) {
        for (uint32_t y = 0; y < m0.size; ++y) {
          const float v = (2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(m0.size)) - 1.0f;
          for (uint32_t x = 0; x < m0.size; ++x) {
            const float u = (2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(m0.size)) - 1.0f;
            const glm::vec3 dir = cubemapTexelDirection(face, u, v);
            const glm::vec3 hdr = evalWestgatePanoramaHdr(dir, probe);
            const size_t texelIdx = (face * m0.size * m0.size) + y * m0.size + x;
            mip0Linear[texelIdx] = hdr;
            m0.rgba16f[texelIdx * 4u + 0u] = float32ToHalf16(hdr.r);
            m0.rgba16f[texelIdx * 4u + 1u] = float32ToHalf16(hdr.g);
            m0.rgba16f[texelIdx * 4u + 2u] = float32ToHalf16(hdr.b);
            m0.rgba16f[texelIdx * 4u + 3u] = float32ToHalf16(1.0f);
          }
        }
      }
    }

    // Mips 1..4: Importance-Sampled GGX Specular Convolution
    for (uint32_t mip = 1; mip < kIblCubeMipCount - 1; ++mip) {
      BakedCubemapMip& dst = out.envProbes[pi][mip];
      dst.size = std::max(1u, kIblCubeBaseSize >> mip);
      dst.rgba16f.resize(6u * dst.size * dst.size * 4u);
      const float roughness = static_cast<float>(mip) / static_cast<float>(kIblCubeMipCount - 2); // 0.25, 0.50, 0.75, 1.00
      const uint32_t sampleCount = 28u + mip * 6u;

      for (uint32_t face = 0; face < 6; ++face) {
        for (uint32_t y = 0; y < dst.size; ++y) {
          const float v = (2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(dst.size)) - 1.0f;
          for (uint32_t x = 0; x < dst.size; ++x) {
            const float u = (2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(dst.size)) - 1.0f;
            const glm::vec3 n = cubemapTexelDirection(face, u, v);
            const glm::vec3 r = n;
            const glm::vec3 view = r;

            glm::vec3 prefiltered(0.0f);
            float totalWeight = 0.0f;
            for (uint32_t si = 0; si < sampleCount; ++si) {
              const glm::vec2 xi = hammersley2D(si, sampleCount);
              const glm::vec3 h = importanceSampleGGX(xi, n, roughness);
              const glm::vec3 l = glm::normalize(2.0f * glm::dot(view, h) * h - view);
              const float ndotl = std::max(0.0f, glm::dot(n, l));
              if (ndotl > 0.0f) {
                // Clamp fireflies during glossy convolution to prevent ringing
                const glm::vec3 c = glm::min(sampleMip0Cubemap(mip0Linear, kIblCubeBaseSize, l), glm::vec3(12.0f));
                prefiltered += c * ndotl;
                totalWeight += ndotl;
              }
            }
            prefiltered /= std::max(1e-4f, totalWeight);

            const size_t idx = ((face * dst.size * dst.size) + y * dst.size + x) * 4u;
            dst.rgba16f[idx + 0u] = float32ToHalf16(prefiltered.r);
            dst.rgba16f[idx + 1u] = float32ToHalf16(prefiltered.g);
            dst.rgba16f[idx + 2u] = float32ToHalf16(prefiltered.b);
            dst.rgba16f[idx + 3u] = float32ToHalf16(1.0f);
          }
        }
      }
    }

    // Mip 5 (2x2 per face): Cosine-Weighted Hemisphere Lambertian Diffuse Irradiance
    {
      BakedCubemapMip& irrMip = out.envProbes[pi][kIblCubeMipCount - 1];
      irrMip.size = std::max(1u, kIblCubeBaseSize >> (kIblCubeMipCount - 1));
      irrMip.rgba16f.resize(6u * irrMip.size * irrMip.size * 4u);
      constexpr uint32_t kIrrSamples = 64u;

      for (uint32_t face = 0; face < 6; ++face) {
        for (uint32_t y = 0; y < irrMip.size; ++y) {
          const float v = (2.0f * (static_cast<float>(y) + 0.5f) / static_cast<float>(irrMip.size)) - 1.0f;
          for (uint32_t x = 0; x < irrMip.size; ++x) {
            const float u = (2.0f * (static_cast<float>(x) + 0.5f) / static_cast<float>(irrMip.size)) - 1.0f;
            const glm::vec3 n = cubemapTexelDirection(face, u, v);
            const glm::vec3 up = (std::abs(n.z) < 0.999f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
            const glm::vec3 tangent = glm::normalize(glm::cross(up, n));
            const glm::vec3 bitangent = glm::cross(n, tangent);

            glm::vec3 irradiance(0.0f);
            for (uint32_t si = 0; si < kIrrSamples; ++si) {
              const glm::vec2 xi = hammersley2D(si, kIrrSamples);
              // Malley cosine-weighted hemisphere sampling: pdf = cos(theta) / pi -> integral = avg(L)
              const float phi = 2.0f * kPi * xi.x;
              const float sinTheta = std::sqrt(xi.y);
              const float cosTheta = std::sqrt(std::max(0.0f, 1.0f - xi.y));
              const glm::vec3 l = glm::normalize(
                tangent * (std::cos(phi) * sinTheta) +
                bitangent * (std::sin(phi) * sinTheta) +
                n * cosTheta
              );
              irradiance += glm::min(sampleMip0Cubemap(mip0Linear, kIblCubeBaseSize, l), glm::vec3(6.0f));
            }
            irradiance /= static_cast<float>(kIrrSamples);

            const size_t idx = ((face * irrMip.size * irrMip.size) + y * irrMip.size + x) * 4u;
            irrMip.rgba16f[idx + 0u] = float32ToHalf16(irradiance.r);
            irrMip.rgba16f[idx + 1u] = float32ToHalf16(irradiance.g);
            irrMip.rgba16f[idx + 2u] = float32ToHalf16(irradiance.b);
            irrMip.rgba16f[idx + 3u] = float32ToHalf16(1.0f);
          }
        }
      }
    }
  }

  // 2. Bake 128x128 Split-Sum GGX BRDF LUT + Turquin/Kulla-Conty Directional Albedo E(NdotV, Roughness)
  out.brdfLutRgba16f.resize(kIblBrdfLutSize * kIblBrdfLutSize * 4u);
  const glm::vec3 n(0.0f, 0.0f, 1.0f);
  constexpr uint32_t kLutSamples = 128u;

  for (uint32_t y = 0; y < kIblBrdfLutSize; ++y) {
    const float roughness = std::clamp((static_cast<float>(y) + 0.5f) / static_cast<float>(kIblBrdfLutSize), 0.02f, 1.0f);
    for (uint32_t x = 0; x < kIblBrdfLutSize; ++x) {
      const float ndotv = std::clamp((static_cast<float>(x) + 0.5f) / static_cast<float>(kIblBrdfLutSize), 0.005f, 1.0f);
      const glm::vec3 v(std::sqrt(std::max(0.0f, 1.0f - ndotv * ndotv)), 0.0f, ndotv);

      float scaleA = 0.0f;
      float biasB  = 0.0f;
      for (uint32_t si = 0; si < kLutSamples; ++si) {
        const glm::vec2 xi = hammersley2D(si, kLutSamples);
        const glm::vec3 h = importanceSampleGGX(xi, n, roughness);
        const glm::vec3 l = glm::normalize(2.0f * glm::dot(v, h) * h - v);

        const float ndotl = std::max(0.0f, l.z);
        const float ndoth = std::max(0.0f, h.z);
        const float vdoth = std::max(0.0f, glm::dot(v, h));

        if (ndotl > 0.0f) {
          const float g = geometrySmith_IBL(ndotv, ndotl, roughness);
          const float gVis = (g * vdoth) / std::max(1e-5f, ndoth * ndotv);
          const float fc = std::pow(std::clamp(1.0f - vdoth, 0.0f, 1.0f), 5.0f);
          scaleA += (1.0f - fc) * gVis;
          biasB  += fc * gVis;
        }
      }
      scaleA /= static_cast<float>(kLutSamples);
      biasB  /= static_cast<float>(kLutSamples);
      if (scaleA + biasB > 1.0f) {
        const float invSum = 1.0f / (scaleA + biasB);
        scaleA *= invSum;
        biasB  *= invSum;
      }
      const float dirAlbedoE = std::clamp(scaleA + biasB, 0.02f, 1.0f);

      const size_t idx = (y * kIblBrdfLutSize + x) * 4u;
      out.brdfLutRgba16f[idx + 0u] = float32ToHalf16(scaleA);
      out.brdfLutRgba16f[idx + 1u] = float32ToHalf16(biasB);
      out.brdfLutRgba16f[idx + 2u] = float32ToHalf16(dirAlbedoE);
      out.brdfLutRgba16f[idx + 3u] = float32ToHalf16(1.0f);
    }
  }

  return out;
}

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
) {
  outData.stats = {};
  outData.clusterGrid.fill(glm::uvec2(0u, 0u));

  const float zNear = std::max(0.10f, clusterZNear);
  const float zFar  = std::max(zNear + 10.0f, clusterZFar);
  const float logRatio = std::log(zFar / zNear);
  const float logScale = static_cast<float>(kClusterGridZ) / std::max(1e-4f, logRatio);
  const float logBias  = -std::log(zNear) * logScale;
  outData.zSliceParams = glm::vec4(zNear, zFar, logScale, logBias);

  const uint32_t cap = std::min<uint32_t>(kMaxClusterLights, std::max(1u, maxAllowedLights));
  if (inputLights.empty()) {
    return;
  }

  // Sort candidate lights by visual importance (intensity * radius / max(4m, distToCam)) if over cap
  struct ScoredLight {
    size_t idx;
    float score;
  };
  std::vector<ScoredLight> scored;
  scored.reserve(inputLights.size());
  for (size_t i = 0; i < inputLights.size(); ++i) {
    const auto& l = inputLights[i];
    if (l.intensity <= 0.005f || l.radius <= 0.1f) continue;
    const float d = glm::length(l.pos - camPos);
    if (d - l.radius > zFar) continue;
    const float effDist = std::max(4.0f, d - l.radius * 0.5f);
    scored.push_back({i, (l.intensity * std::min(l.radius, 35.0f)) / effDist});
  }
  if (scored.size() > cap) {
    std::nth_element(
      scored.begin(),
      scored.begin() + static_cast<std::ptrdiff_t>(cap),
      scored.end(),
      [](const ScoredLight& a, const ScoredLight& b) { return a.score > b.score; }
    );
    scored.resize(cap);
  }

  const uint32_t activeCount = static_cast<uint32_t>(scored.size());
  outData.stats.activeLightCount = activeCount;

  struct ViewSpaceLight {
    glm::vec3 viewPos;
    float radius;
    uint32_t slot;
    uint32_t tz0, tz1;
    uint32_t tx0, tx1;
    uint32_t ty0, ty1;
    bool valid;
  };

  const float tanHalfFovY = std::tan(std::clamp(fovYRadians, 0.35f, 2.4f) * 0.5f);
  const float tanHalfFovX = tanHalfFovY * std::max(0.25f, aspect);

  // Precompute slice near/far planes
  std::array<float, kClusterGridZ + 1> sliceZ{};
  for (uint32_t sz = 0; sz <= kClusterGridZ; ++sz) {
    sliceZ[sz] = zNear * std::pow(zFar / zNear, static_cast<float>(sz) / static_cast<float>(kClusterGridZ));
  }

  std::vector<ViewSpaceLight> viewLights;
  viewLights.reserve(activeCount);

  for (uint32_t li = 0; li < activeCount; ++li) {
    const DynamicPointLight& src = inputLights[scored[li].idx];
    GpuClusterLight gpuL{};
    gpuL.posAndRadius = glm::vec4(src.pos, src.radius);
    gpuL.colorAndIntensity = glm::vec4(src.color, src.intensity);
    const float dirLen = glm::length(src.spotDir);
    if (src.spotCosOuter > -1.0f && dirLen > 1e-4f) {
      gpuL.dirAndSpot = glm::vec4(src.spotDir / dirLen, src.spotCosOuter);
    } else {
      gpuL.dirAndSpot = glm::vec4(0.0f, -1.0f, 0.0f, -2.0f);
    }
    outData.lights[li] = gpuL;

    const glm::vec3 vPos = glm::vec3(viewMatrix * glm::vec4(src.pos, 1.0f));
    const float depthCenter = -vPos.z; // +depth in front of camera
    const float r = src.radius;
    if (depthCenter + r <= zNear || depthCenter - r >= zFar) {
      continue;
    }

    const float minZ = std::max(zNear, depthCenter - r);
    const float maxZ = std::min(zFar - 1e-3f, depthCenter + r);
    const uint32_t tz0 = static_cast<uint32_t>(std::clamp(std::floor(std::log(minZ) * logScale + logBias), 0.0f, static_cast<float>(kClusterGridZ - 1)));
    const uint32_t tz1 = static_cast<uint32_t>(std::clamp(std::floor(std::log(maxZ) * logScale + logBias), 0.0f, static_cast<float>(kClusterGridZ - 1)));

    // Conservative screen-space AABB projection across [minZ..maxZ]
    uint32_t tx0 = 0, tx1 = kClusterGridX - 1;
    uint32_t ty0 = 0, ty1 = kClusterGridY - 1;
    if (depthCenter - r > zNear) {
      const float refZ = std::max(zNear, depthCenter - r);
      const float halfW = refZ * tanHalfFovX;
      const float halfH = refZ * tanHalfFovY;
      // NDC x in [-1..+1] -> tile [0..kClusterGridX-1]; Screen UV y=0 is top (+Y in view space!)
      const float nxMin = (vPos.x - r) / std::max(1e-4f, halfW);
      const float nxMax = (vPos.x + r) / std::max(1e-4f, halfW);
      const float nyTop = (vPos.y + r) / std::max(1e-4f, halfH); // top -> smaller UV.y
      const float nyBot = (vPos.y - r) / std::max(1e-4f, halfH); // bottom -> larger UV.y
      if (nxMax < -1.0f || nxMin > 1.0f || nyTop < -1.0f || nyBot > 1.0f) {
        continue;
      }
      const float u0 = (nxMin * 0.5f + 0.5f) * static_cast<float>(kClusterGridX);
      const float u1 = (nxMax * 0.5f + 0.5f) * static_cast<float>(kClusterGridX);
      const float v0 = (0.5f - nyTop * 0.5f) * static_cast<float>(kClusterGridY);
      const float v1 = (0.5f - nyBot * 0.5f) * static_cast<float>(kClusterGridY);

      tx0 = static_cast<uint32_t>(std::clamp(std::floor(u0), 0.0f, static_cast<float>(kClusterGridX - 1)));
      tx1 = static_cast<uint32_t>(std::clamp(std::floor(u1), 0.0f, static_cast<float>(kClusterGridX - 1)));
      ty0 = static_cast<uint32_t>(std::clamp(std::floor(v0), 0.0f, static_cast<float>(kClusterGridY - 1)));
      ty1 = static_cast<uint32_t>(std::clamp(std::floor(v1), 0.0f, static_cast<float>(kClusterGridY - 1)));
    }

    viewLights.push_back({vPos, r, li, tz0, tz1, tx0, tx1, ty0, ty1, true});
  }

  // Two-pass flat CSR packing into lightIndices (exact froxel AABB vs view-space sphere check!)
  std::array<std::vector<uint16_t>, kTotalClusters> tempBins;
  for (const auto& vl : viewLights) {
    const float rSq = vl.radius * vl.radius;
    for (uint32_t cz = vl.tz0; cz <= vl.tz1; ++cz) {
      const float z0 = sliceZ[cz];
      const float z1 = sliceZ[cz + 1];
      const float halfW1 = z1 * tanHalfFovX;
      const float halfH1 = z1 * tanHalfFovY;
      const float halfW0 = z0 * tanHalfFovX;
      const float halfH0 = z0 * tanHalfFovY;

      for (uint32_t cy = vl.ty0; cy <= vl.ty1; ++cy) {
        const float ndcYTop = 1.0f - 2.0f * (static_cast<float>(cy) / static_cast<float>(kClusterGridY));
        const float ndcYBot = 1.0f - 2.0f * (static_cast<float>(cy + 1) / static_cast<float>(kClusterGridY));
        const float yMin = std::min(ndcYBot * halfH0, ndcYBot * halfH1);
        const float yMax = std::max(ndcYTop * halfH0, ndcYTop * halfH1);

        for (uint32_t cx = vl.tx0; cx <= vl.tx1; ++cx) {
          const float ndcXLeft  = -1.0f + 2.0f * (static_cast<float>(cx) / static_cast<float>(kClusterGridX));
          const float ndcXRight = -1.0f + 2.0f * (static_cast<float>(cx + 1) / static_cast<float>(kClusterGridX));
          const float xMin = std::min(ndcXLeft * halfW0, ndcXLeft * halfW1);
          const float xMax = std::max(ndcXRight * halfW0, ndcXRight * halfW1);

          // View-space Z is negative in front of camera: [-z1 .. -z0]
          const glm::vec3 bMin(xMin, yMin, -z1);
          const glm::vec3 bMax(xMax, yMax, -z0);
          if (sqDistPointAABB(vl.viewPos, bMin, bMax) <= rSq) {
            const uint32_t cIdx = (cz * kClusterGridY + cy) * kClusterGridX + cx;
            if (tempBins[cIdx].size() < 48u) {
              tempBins[cIdx].push_back(static_cast<uint16_t>(vl.slot));
            }
          }
        }
      }
    }
  }

  uint32_t cursor = 0;
  for (uint32_t c = 0; c < kTotalClusters; ++c) {
    const auto& bin = tempBins[c];
    if (bin.empty()) continue;
    const uint32_t avail = (cursor < kMaxClusterIndices) ? (kMaxClusterIndices - cursor) : 0u;
    const uint32_t cnt = std::min<uint32_t>(static_cast<uint32_t>(bin.size()), avail);
    if (cnt == 0u) break;
    outData.clusterGrid[c] = glm::uvec2(cursor, cnt);
    for (uint32_t k = 0; k < cnt; ++k) {
      outData.lightIndices[cursor + k] = static_cast<uint32_t>(bin[k]);
    }
    cursor += cnt;
    outData.stats.populatedClusters++;
    outData.stats.maxLightsInFroxel = std::max(outData.stats.maxLightsInFroxel, cnt);
  }
  outData.stats.totalLightAssignments = cursor;
}

} // namespace westgate
