struct PointLight {
  posAndRadius      : vec4<f32>, // xyz = world pos, w = radius
  colorAndIntensity : vec4<f32>, // rgb = color, w = intensity
};

struct GpuClusterLight {
  posAndRadius      : vec4<f32>, // xyz = world pos, w = radius
  colorAndIntensity : vec4<f32>, // rgb = color, w = intensity
  dirAndSpot        : vec4<f32>, // xyz = unit spot dir, w = cosOuter (< -1.0 => omnidirectional)
};

struct FrameUniforms {
  viewMatrix        : mat4x4<f32>,
  viewProj          : mat4x4<f32>,
  invViewProj       : mat4x4<f32>,
  lightViewProjNear : mat4x4<f32>,
  lightViewProjFar  : mat4x4<f32>,
  camPos            : vec4<f32>, // xyz = camPos, w = timeSec
  sunDir            : vec4<f32>, // xyz = sunDir, w = f32(fallbackPointLightCount)
  sunColor          : vec4<f32>, // rgb = sunColor, w = snowCover
  fogColor          : vec4<f32>, // rgb = fogColor, w = nightFactor
  weatherParams     : vec4<f32>, // x = rainIntensity, y = wetness, z = lightningFlash, w = nearShadowRadius
  renderQuality     : vec4<f32>, // x = iblIntensity, y = shadowQuality(0..3), z = clusteredEnabled, w = volFogIntensity
  clusterZParams    : vec4<f32>, // x = zNear, y = zFar, z = logScale, w = logBias
  screenParams      : vec4<f32>, // x = width, y = height, z = 1/width, w = 1/height
  pointLights       : array<PointLight, 24>,
};

struct SkinUniforms {
  model : mat4x4<f32>,
  tint  : vec4<f32>,
  bones : array<mat4x4<f32>, 96>,
};

@group(0) @binding(0) var<uniform> uFrame : FrameUniforms;

@group(1) @binding(0) var<uniform> uSkin : SkinUniforms;

@group(2) @binding(0) var albedoTex : texture_2d<f32>;
@group(2) @binding(1) var albedoSampler : sampler;
@group(2) @binding(2) var normalTex : texture_2d<f32>;
@group(2) @binding(3) var mrTex : texture_2d<f32>;
@group(2) @binding(4) var emissiveTex : texture_2d<f32>;

@group(3) @binding(0)  var shadowMap : texture_depth_2d_array;
@group(3) @binding(1)  var shadowSampler : sampler_comparison;
@group(3) @binding(2)  var worldAlbedoArr : texture_2d_array<f32>;
@group(3) @binding(3)  var worldNormalArr : texture_2d_array<f32>;
@group(3) @binding(4)  var worldOrmArr    : texture_2d_array<f32>;
@group(3) @binding(5)  var worldSurfSampler : sampler;
@group(3) @binding(6)  var iblDayCube    : texture_cube<f32>;
@group(3) @binding(7)  var iblSunsetCube : texture_cube<f32>;
@group(3) @binding(8)  var iblNightCube  : texture_cube<f32>;
@group(3) @binding(9)  var iblBrdfLut    : texture_2d<f32>;
@group(3) @binding(10) var iblSampler    : sampler;
@group(3) @binding(11) var<storage, read> sClusterLights  : array<GpuClusterLight, 256>;
@group(3) @binding(12) var<storage, read> sClusterGrid    : array<vec2<u32>, 2304>;
@group(3) @binding(13) var<storage, read> sClusterIndices : array<u32, 32768>;

struct TerrainVSIn {
  @location(0) pos    : vec3<f32>,
  @location(1) normal : vec3<f32>,
  @location(2) color  : vec3<f32>,
  @location(3) uvKind : vec3<f32>, // uv.x, uv.y, surfaceKind
};

// Matches PackedWorldVertex (28 bytes) directly in VRAM
struct CustomMeshVSIn {
  @location(0) pos      : vec3<f32>,
  @location(1) normFam  : vec4<i32>, // xyz = snorm int8 normal (-127..127), w = surfaceFamilyId (0..9)
  @location(2) uv16     : vec2<i32>, // metric/tiled UV * 256
  @location(3) color    : vec4<f32>, // unorm8x4 RGBA
  @location(4) matFlags : vec4<f32>, // unorm8x4: x=rough, y=metal, z=emissive, w=flags
};

// PackedWorldVertex + InstanceAttrib (for PropBatcher streetlights, traffic lights, hydrants)
struct CustomInstVSIn {
  @location(0) pos          : vec3<f32>,
  @location(1) normFam     : vec4<i32>,
  @location(2) uv16        : vec2<i32>,
  @location(3) color       : vec4<f32>,
  @location(4) matFlags    : vec4<f32>,
  @location(5) instPos     : vec3<f32>,
  @location(6) instScale   : vec3<f32>,
  @location(7) instQuat    : vec4<f32>,
  @location(8) instColEm   : vec4<f32>,
  @location(9) instMatOvrd : vec2<f32>,
};

struct InstancedVSIn {
  @location(0) pos         : vec3<f32>,
  @location(1) normal      : vec3<f32>,
  @location(2) uv          : vec2<f32>,
  @location(3) vtxCol      : vec3<f32>,
  @location(4) instPos     : vec3<f32>,
  @location(5) instScale   : vec3<f32>,
  @location(6) instQuat    : vec4<f32>, // (qx, qy, qz, qw)
  @location(7) instColEm   : vec4<f32>, // rgb = tint, w = emissiveBoost
  @location(8) pbrParams   : vec2<f32>, // x = metallic, y = roughness (vertex)
  @location(9) instMatOvrd : vec2<f32>, // x = overrideRoughness (<0 = use vertex), y = family + metallic*0.5
};

struct SkinnedVSIn {
  @location(0) pos     : vec3<f32>,
  @location(1) normal  : vec3<f32>,
  @location(2) uv      : vec2<f32>,
  @location(3) vtxCol  : vec3<f32>,
  @location(4) joints  : vec4<u32>,
  @location(5) weights : vec4<f32>,
};

struct VSOut {
  @builtin(position) clipPos : vec4<f32>,
  @location(0) worldPos      : vec3<f32>,
  @location(1) shadowPosNear : vec3<f32>,
  @location(2) shadowPosFar  : vec3<f32>,
  @location(3) normal        : vec3<f32>,
  @location(4) color         : vec3<f32>,
  @location(5) uv            : vec2<f32>,
  @location(6) surfaceKind   : f32,
  @location(7) emissiveBoost : f32,
  @location(8) pbrParams     : vec2<f32>, // x = metallic, y = roughness
  @location(9) vehDamage     : vec4<f32>, // x = localCrush, y = paintScrape, z = glassBreak, w = frontOrRearOutage
};

struct SkyVSOut {
  @builtin(position) clipPos : vec4<f32>,
  @location(0) ndc           : vec2<f32>,
};

const PI : f32 = 3.14159265;

struct VehDeformResult {
  pos      : vec3<f32>,
  norm     : vec3<f32>,
  dmgParam : vec4<f32>,
};

fn deformVehicleVertex(rawPos : vec3<f32>, rawNorm : vec3<f32>, matOvrd : vec2<f32>) -> VehDeformResult {
  var res : VehDeformResult;
  res.pos = rawPos;
  res.norm = rawNorm;
  res.dmgParam = vec4<f32>(0.0);
  if (matOvrd.x > -1.95 || matOvrd.x < -7.5) {
    return res;
  }

  let packA = u32(round(max(0.0, (-matOvrd.x - 2.0) * 65536.0)));
  let packB = u32(round(max(0.0, matOvrd.y * 65536.0)));
  let frontC = f32(packA & 63u) / 63.0;
  let rearC  = f32((packA >> 6u) & 63u) / 63.0;
  let glassC = f32((packA >> 12u) & 63u) / 63.0;
  let leftC  = f32(packB & 63u) / 63.0;
  let rightC = f32((packB >> 6u) & 63u) / 63.0;
  let scrape = f32((packB >> 12u) & 63u) / 63.0;

  var p = rawPos;
  var n = rawNorm;
  var localCrush = 0.0;

  // 1. Front bumper & grille inward crumple + hood accordion buckling
  if (p.z > 0.55 && frontC > 0.01) {
    let tF = smoothstep(0.55, 2.25, p.z);
    let ripple = sin(p.x * 9.5 + p.z * 7.2) * 0.038 * frontC * tF;
    p.z -= (0.46 * tF * tF + ripple) * frontC;
    p.x *= (1.0 - 0.11 * frontC * tF);
    if (p.y > 0.48 && p.y < 1.18) {
      let hoodBuckle = sin(tF * PI) * 0.25 * frontC;
      p.y += hoodBuckle;
      n = normalize(n + vec3<f32>(0.0, 0.45 * frontC * cos(tF * PI), 0.35 * frontC * tF));
    }
    localCrush = max(localCrush, frontC * tF);
  }

  // 2. Rear bumper & trunk lid inward crush + upward kick
  if (p.z < -0.55 && rearC > 0.01) {
    let tR = smoothstep(0.55, 2.25, -p.z);
    let ripple = cos(p.x * 8.5 - p.z * 6.8) * 0.034 * rearC * tR;
    p.z += (0.40 * tR * tR + ripple) * rearC;
    p.x *= (1.0 - 0.09 * rearC * tR);
    if (p.y > 0.52 && p.y < 1.22) {
      p.y += sin(tR * PI) * 0.19 * rearC;
    }
    localCrush = max(localCrush, rearC * tR);
  }

  // 3. Left (+X) & Right (-X) door / quarter-panel T-bone denting
  let midMask = 1.0 - smoothstep(0.85, 1.65, abs(p.z));
  if (p.x > 0.34 && leftC > 0.01) {
    let tL = smoothstep(0.34, 0.96, p.x) * midMask;
    let crease = sin(p.z * 6.4 + p.y * 8.0) * 0.03 * leftC * tL;
    p.x -= (0.27 * tL + crease) * leftC;
    n = normalize(n + vec3<f32>(-0.35 * leftC * tL, 0.12 * crease, 0.0));
    localCrush = max(localCrush, leftC * tL);
  }
  if (p.x < -0.34 && rightC > 0.01) {
    let tRR = smoothstep(0.34, 0.96, -p.x) * midMask;
    let crease = cos(p.z * 6.4 - p.y * 8.0) * 0.03 * rightC * tRR;
    p.x += (0.27 * tRR + crease) * rightC;
    n = normalize(n + vec3<f32>(0.35 * rightC * tRR, 0.12 * crease, 0.0));
    localCrush = max(localCrush, rightC * tRR);
  }

  // 4. Severe rollover / wreck roof pillar sag
  let severeSag = clamp((frontC + rearC) * 0.36 - 0.18, 0.0, 0.45);
  if (p.y > 1.06 && severeSag > 0.01) {
    let tTop = smoothstep(1.06, 1.52, p.y);
    p.y -= 0.18 * severeSag * tTop;
    localCrush = max(localCrush, severeSag * tTop);
  }

  let outage = select(rearC, frontC, rawPos.z >= 0.0);
  res.pos = p;
  res.norm = n;
  res.dmgParam = vec4<f32>(localCrush, scrape, glassC, outage);
  return res;
}

fn rotateByQuat(v : vec3<f32>, q : vec4<f32>) -> vec3<f32> {
  let u = q.xyz;
  let s = q.w;
  return 2.0 * dot(u, v) * u + (s * s - dot(u, u)) * v + 2.0 * s * cross(u, v);
}

fn computeShadowCoord(mat : mat4x4<f32>, worldPos : vec3<f32>) -> vec3<f32> {
  let lp = mat * vec4<f32>(worldPos, 1.0);
  let ndc = lp.xyz / max(lp.w, 0.0001);
  return vec3<f32>(ndc.x * 0.5 + 0.5, -ndc.y * 0.5 + 0.5, ndc.z);
}

fn skinMatrix(joints : vec4<u32>, weights : vec4<f32>) -> mat4x4<f32> {
  let j0 = min(joints.x, 95u);
  let j1 = min(joints.y, 95u);
  let j2 = min(joints.z, 95u);
  let j3 = min(joints.w, 95u);
  return uSkin.bones[j0] * weights.x +
         uSkin.bones[j1] * weights.y +
         uSkin.bones[j2] * weights.z +
         uSkin.bones[j3] * weights.w;
}

// Sin-free David Hoskins hashes (immune to float32 sin() precision striping across large world coords)
fn hash21(p : vec2<f32>) -> f32 {
  var p3 = fract(vec3<f32>(p.xyx) * 0.1031);
  p3 += dot(p3, p3.yzx + 33.33);
  return fract((p3.x + p3.y) * p3.z);
}

fn hash31(p : vec3<f32>) -> f32 {
  var p3 = fract(p * 0.1031);
  p3 += dot(p3, p3.zyx + 31.32);
  return fract((p3.x + p3.y) * p3.z);
}

fn noise2D(p : vec2<f32>) -> f32 {
  let i = floor(p);
  let f = fract(p);
  let u = f * f * (3.0 - 2.0 * f);
  let a = hash21(i);
  let b = hash21(i + vec2<f32>(1.0, 0.0));
  let c = hash21(i + vec2<f32>(0.0, 1.0));
  let d = hash21(i + vec2<f32>(1.0, 1.0));
  return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

fn fbmClouds(p : vec2<f32>) -> f32 {
  var v = 0.0;
  var a = 0.5;
  var pos = p;
  for (var i = 0; i < 4; i = i + 1) {
    v += a * noise2D(pos);
    pos = pos * 2.07 + vec2<f32>(13.7, 9.2);
    a *= 0.5;
  }
  return v;
}

fn srgbToLinear(c : vec3<f32>) -> vec3<f32> {
  return pow(max(c, vec3<f32>(0.0)), vec3<f32>(2.2));
}

// ---------------------------------------------------------------------------
// Procedural Atmospheric Sky Dome + Volumetric-Style FBM Clouds + Sun/Moon/Stars
// ---------------------------------------------------------------------------
@vertex
fn vsSky(@builtin(vertex_index) vid : u32) -> SkyVSOut {
  var pos = array<vec2<f32>, 3>(
    vec2<f32>(-1.0, -1.0),
    vec2<f32>( 3.0, -1.0),
    vec2<f32>(-1.0,  3.0)
  );
  var out : SkyVSOut;
  let p = pos[vid];
  out.clipPos = vec4<f32>(p, 0.9999, 1.0);
  out.ndc = p;
  return out;
}

// Physically-based Rayleigh + Cornette-Shanks Mie + Chappuis Ozone Single-Scattering Atmosphere
fn evalPhysicalAtmosphere(rayDir : vec3<f32>, sunDir : vec3<f32>, sunLin : vec3<f32>, fogLin : vec3<f32>, nightFactor : f32, rain : f32) -> vec3<f32> {
  let mu = dot(rayDir, sunDir);
  let up = clamp(rayDir.y, 0.002, 1.0);
  // Kasten-Young optical air-mass approximation along view & solar zenith angles
  let viewZenithDeg = acos(clamp(up, 0.0, 1.0)) * 57.29578;
  let opticalMass = 1.0 / (up + 0.15 * pow(max(1.2, 93.885 - viewZenithDeg), -1.253));

  let sunElev = clamp(sunDir.y, -0.35, 1.0);
  let twilight = clamp(1.0 - abs(sunElev - 0.05) / 0.30, 0.0, 1.0) * (1.0 - rain * 0.72);
  let dayVis = smoothstep(-0.14, 0.22, sunElev);
  let deepNight = smoothstep(0.55, 0.94, nightFactor);

  // Spectral coefficients (scaled per optical air mass): Rayleigh (580, 1350, 3310) + Chappuis Ozone (650, 1881, 85)
  let betaR = vec3<f32>(0.058, 0.135, 0.331);
  let betaOzone = vec3<f32>(0.065, 0.188, 0.0085) * (0.45 + 1.35 * twilight);
  let turbidity = mix(0.045, 0.22, clamp(rain + twilight * 0.35, 0.0, 1.0));
  let betaM = vec3<f32>(turbidity);

  let extinction = exp(-(betaR + betaOzone + betaM * 1.11) * min(opticalMass, 14.0));
  let phaseR = (3.0 / (16.0 * PI)) * (1.0 + mu * mu);
  let g = mix(0.76, 0.64, rain);
  let g2 = g * g;
  let phaseM = (3.0 / (8.0 * PI)) * ((1.0 - g2) * (1.0 + mu * mu)) /
               max(0.0001, (2.0 + g2) * pow(max(0.001, 1.0 + g2 - 2.0 * g * mu), 1.5));

  let sunIrrad = mix(vec3<f32>(1.45, 0.56, 0.20), vec3<f32>(1.18, 1.14, 1.08), smoothstep(0.02, 0.38, sunElev)) * dayVis;
  let inScatter = (betaR * phaseR * 3.4 + betaM * phaseM * 0.92) * (vec3<f32>(1.0) - extinction) /
                  max(betaR + betaOzone + betaM, vec3<f32>(0.001));
  var sky = inScatter * sunIrrad * 2.35;

  // Blend horizon haze & night indigo dome cleanly
  let nightSky = mix(vec3<f32>(0.012, 0.020, 0.046), vec3<f32>(0.002, 0.0045, 0.016), pow(up, 0.55));
  sky = mix(sky, nightSky, deepNight);
  sky = mix(fogLin, sky, smoothstep(0.0, 0.18 + 0.24 * (1.0 - rain), clamp(rayDir.y + 0.02, 0.0, 1.0)));

  // Warm azimuthal sunset/sunrise belt
  let rayH = normalize(vec3<f32>(rayDir.x, 0.0001, rayDir.z));
  let sunH = normalize(vec3<f32>(sunDir.x, 0.0001, sunDir.z));
  let azim = pow(clamp(dot(rayH, sunH) * 0.5 + 0.5, 0.0, 1.0), 2.1);
  let belt = pow(clamp(1.0 - up * 2.2, 0.0, 1.0), 2.2);
  sky += vec3<f32>(0.95, 0.32, 0.08) * (twilight * azim * belt * 0.62);

  // Limb-darkened solar disc + Mie aureole
  let sunCos = max(mu, 0.0);
  let aureole = pow(sunCos, 22.0) * (0.42 - 0.30 * deepNight) * (1.0 - rain * 0.72);
  let disc = smoothstep(0.99925, 0.99978, sunCos) * (1.0 - 0.80 * deepNight) * (1.0 - rain * 0.88);
  sky += sunLin * (aureole + disc * 5.8);
  return sky;
}

@fragment
fn fsSky(in : SkyVSOut) -> @location(0) vec4<f32> {
  let farWorld = uFrame.invViewProj * vec4<f32>(in.ndc, 1.0, 1.0);
  let rayDir = normalize(farWorld.xyz / farWorld.w - uFrame.camPos.xyz);
  let L = normalize(uFrame.sunDir.xyz);
  let nightFactor = clamp(uFrame.fogColor.w, 0.0, 1.0);
  let deepNight = smoothstep(0.56, 0.92, nightFactor);
  let tSec = uFrame.camPos.w;
  let rain = clamp(uFrame.weatherParams.x, 0.0, 1.0);
  let lightning = clamp(uFrame.weatherParams.z, 0.0, 1.0);

  let fogLin = srgbToLinear(uFrame.fogColor.rgb);
  let sunLin = srgbToLinear(uFrame.sunColor.rgb);
  let sunCos = max(dot(rayDir, L), 0.0);

  var sky = evalPhysicalAtmosphere(rayDir, L, sunLin, fogLin, nightFactor, rain);

  if (deepNight > 0.22 && rayDir.y > 0.04 && rain < 0.75 && uFrame.sunColor.w < 0.45) {
    let cell = floor(rayDir * 260.0);
    let h = hash31(cell);
    if (h > 0.9935) {
      let twinkle = 0.65 + 0.35 * sin(tSec * 2.8 + h * 120.0);
      sky += vec3<f32>(0.75, 0.86, 1.10) * (deepNight * (1.0 - rain * 0.8) * twinkle * smoothstep(0.04, 0.25, rayDir.y));
    }
  }

  if (rayDir.y > 0.02) {
    let snowAmt = clamp(uFrame.sunColor.w, 0.0, 1.0);
    let planeUV = rayDir.xz / (rayDir.y + 0.16);
    let driftA = vec2<f32>(tSec * 0.018, tSec * 0.009);
    let driftB = vec2<f32>(tSec * 0.031, -tSec * 0.012);
    let n1 = fbmClouds(planeUV * 1.15 + driftA);
    let n2 = fbmClouds(planeUV * 2.35 + driftB);
    let cloudDensity = n1 * 0.68 + n2 * 0.32;
    let coverage = mix(0.56, 0.22, clamp(rain + snowAmt * 0.85 + uFrame.weatherParams.y * 0.45, 0.0, 1.0));
    let alpha = smoothstep(coverage, coverage + 0.28, cloudDensity) * smoothstep(0.02, 0.18, rayDir.y);

    let baseCloudLit = mix(vec3<f32>(0.92, 0.89, 0.85), vec3<f32>(0.06, 0.08, 0.12), rain * 0.85);
    let cloudLit = mix(baseCloudLit, vec3<f32>(0.58, 0.64, 0.74), snowAmt * 0.78) *
                   mix(1.0, 0.08, nightFactor) +
                   vec3<f32>(0.90, 1.05, 1.45) * (lightning * 1.8 * (1.0 - n2 * 0.5));
    let cloudDark = mix(vec3<f32>(0.16, 0.21, 0.30), vec3<f32>(0.015, 0.020, 0.030), max(rain, nightFactor));
    let sunScatter = pow(sunCos, 6.0) * (1.0 - max(rain, snowAmt) * 0.6) * 0.55;
    let cloudCol = mix(cloudDark, cloudLit, clamp(0.45 + 0.55 * n1, 0.0, 1.0)) + sunLin * sunScatter;
    sky = mix(sky, cloudCol, alpha * mix(0.75, 0.94, max(rain, snowAmt)));
  }

  return vec4<f32>(sky, 1.0);
}

// ---------------------------------------------------------------------------
// 2-Cascade Shadow Depth Vertex Shaders
// ---------------------------------------------------------------------------
@vertex
fn vsShadowTerrainNear(in : TerrainVSIn) -> @builtin(position) vec4<f32> {
  return uFrame.lightViewProjNear * vec4<f32>(in.pos, 1.0);
}
@vertex
fn vsShadowTerrainFar(in : TerrainVSIn) -> @builtin(position) vec4<f32> {
  return uFrame.lightViewProjFar * vec4<f32>(in.pos, 1.0);
}

@vertex
fn vsShadowCustomNear(in : CustomMeshVSIn) -> @builtin(position) vec4<f32> {
  return uFrame.lightViewProjNear * vec4<f32>(in.pos, 1.0);
}
@vertex
fn vsShadowCustomFar(in : CustomMeshVSIn) -> @builtin(position) vec4<f32> {
  return uFrame.lightViewProjFar * vec4<f32>(in.pos, 1.0);
}

@vertex
fn vsShadowCustomInstNear(in : CustomInstVSIn) -> @builtin(position) vec4<f32> {
  let worldPos = rotateByQuat(in.pos * in.instScale, in.instQuat) + in.instPos;
  return uFrame.lightViewProjNear * vec4<f32>(worldPos, 1.0);
}
@vertex
fn vsShadowCustomInstFar(in : CustomInstVSIn) -> @builtin(position) vec4<f32> {
  let worldPos = rotateByQuat(in.pos * in.instScale, in.instQuat) + in.instPos;
  return uFrame.lightViewProjFar * vec4<f32>(worldPos, 1.0);
}

@vertex
fn vsShadowInstancedNear(in : InstancedVSIn) -> @builtin(position) vec4<f32> {
  let def = deformVehicleVertex(in.pos, in.normal, in.instMatOvrd);
  let worldPos = rotateByQuat(def.pos * in.instScale, in.instQuat) + in.instPos;
  return uFrame.lightViewProjNear * vec4<f32>(worldPos, 1.0);
}
@vertex
fn vsShadowInstancedFar(in : InstancedVSIn) -> @builtin(position) vec4<f32> {
  let def = deformVehicleVertex(in.pos, in.normal, in.instMatOvrd);
  let worldPos = rotateByQuat(def.pos * in.instScale, in.instQuat) + in.instPos;
  return uFrame.lightViewProjFar * vec4<f32>(worldPos, 1.0);
}

@vertex
fn vsShadowSkinnedNear(in : SkinnedVSIn) -> @builtin(position) vec4<f32> {
  let sm = skinMatrix(in.joints, in.weights);
  let worldPos = (uSkin.model * (sm * vec4<f32>(in.pos, 1.0))).xyz;
  return uFrame.lightViewProjNear * vec4<f32>(worldPos, 1.0);
}
@vertex
fn vsShadowSkinnedFar(in : SkinnedVSIn) -> @builtin(position) vec4<f32> {
  let sm = skinMatrix(in.joints, in.weights);
  let worldPos = (uSkin.model * (sm * vec4<f32>(in.pos, 1.0))).xyz;
  return uFrame.lightViewProjFar * vec4<f32>(worldPos, 1.0);
}

// ---------------------------------------------------------------------------
// Main HDR Forward Pass Vertex Shaders
// ---------------------------------------------------------------------------
@vertex
fn vsTerrain(in : TerrainVSIn) -> VSOut {
  var pos = in.pos;
  let tSec = uFrame.camPos.w;
  if (in.uvKind.z > 0.5 && in.uvKind.z < 1.5) {
    // Depth-attenuated swell displacement matching the fragment-stage wave field:
    // long ocean swell + wind sea + chop, so crests actually break the horizon line.
    let depthAtten = clamp(-in.uvKind.x * 0.42, 0.04, 1.0);
    let camD = length(pos - uFrame.camPos.xyz);
    let farFade = 1.0 - smoothstep(180.0, 900.0, camD) * 0.65;
    let s1 = sin(dot(pos.xz, vec2<f32>(0.82, 0.57)) * (6.2831853 / 41.0) - tSec * 0.52);
    let s2 = sin(dot(pos.xz, vec2<f32>(-0.42, 0.91)) * (6.2831853 / 17.5) - tSec * 1.83);
    let s3 = sin(dot(pos.xz, vec2<f32>(0.64, -0.77)) * (6.2831853 / 7.4) - tSec * 6.45);
    pos.y += (s1 * 0.34 + s2 * 0.17 + s3 * 0.06 * farFade) * depthAtten * farFade;
  }
  let worldN = normalize(in.normal);
  let sunL = normalize(uFrame.sunDir.xyz);
  let cosNL = clamp(dot(worldN, sunL), 0.0, 1.0);
  let sinNL = sqrt(max(0.0, 1.0 - cosNL * cosNL));
  var out : VSOut;
  out.clipPos = uFrame.viewProj * vec4<f32>(pos, 1.0);
  out.worldPos = pos;
  out.shadowPosNear = computeShadowCoord(uFrame.lightViewProjNear, pos + worldN * (0.09 + 0.18 * sinNL));
  out.shadowPosFar = computeShadowCoord(uFrame.lightViewProjFar, pos + worldN * (0.34 + 0.68 * sinNL));
  out.normal = worldN;
  out.color = in.color;
  out.uv = in.uvKind.xy;
  out.surfaceKind = in.uvKind.z;
  out.emissiveBoost = 0.0;
  out.pbrParams = vec2<f32>(0.0, 0.86);
  out.vehDamage = vec4<f32>(0.0);
  return out;
}

@vertex
fn vsCustomMesh(in : CustomMeshVSIn) -> VSOut {
  let rawN = vec3<f32>(f32(in.normFam.x), f32(in.normFam.y), f32(in.normFam.z));
  let nLen = length(rawN);
  let worldN = select(vec3<f32>(0.0, 1.0, 0.0), rawN / nLen, nLen > 0.001);
  let fam = clamp(f32(in.normFam.w), 0.0, 15.0);

  let flagsBits = u32(round(in.matFlags.w * 255.0));
  let isRoadRibbon = (flagsBits & 4u) != 0u;

  let sunL = normalize(uFrame.sunDir.xyz);
  let cosNL = clamp(dot(worldN, sunL), 0.0, 1.0);
  let sinNL = sqrt(max(0.0, 1.0 - cosNL * cosNL));
  var out : VSOut;
  out.clipPos = uFrame.viewProj * vec4<f32>(in.pos, 1.0);
  out.worldPos = in.pos;
  out.shadowPosNear = computeShadowCoord(uFrame.lightViewProjNear, in.pos + worldN * (0.03 + 0.06 * sinNL));
  out.shadowPosFar = computeShadowCoord(uFrame.lightViewProjFar, in.pos + worldN * (0.12 + 0.24 * sinNL));
  out.normal = worldN;
  out.color = in.color.rgb;
  out.uv = vec2<f32>(f32(in.uv16.x), f32(in.uv16.y)) / 256.0;
  out.surfaceKind = 20.0 + fam + select(0.0, 0.35, isRoadRibbon);
  out.emissiveBoost = in.matFlags.z * 4.0;
  out.pbrParams = vec2<f32>(in.matFlags.y, clamp(in.matFlags.x, 0.05, 0.98));
  out.vehDamage = vec4<f32>(0.0);
  return out;
}

@vertex
fn vsCustomInstanced(in : CustomInstVSIn) -> VSOut {
  let scaled = in.pos * in.instScale;
  let worldPos = rotateByQuat(scaled, in.instQuat) + in.instPos;
  let rawN = vec3<f32>(f32(in.normFam.x), f32(in.normFam.y), f32(in.normFam.z));
  let nLen = length(rawN);
  let localN = select(vec3<f32>(0.0, 1.0, 0.0), rawN / nLen, nLen > 0.001);
  let worldN = normalize(rotateByQuat(localN, in.instQuat));
  let fam = clamp(f32(in.normFam.w), 0.0, 15.0);

  var out : VSOut;
  out.clipPos = uFrame.viewProj * vec4<f32>(worldPos, 1.0);
  out.worldPos = worldPos;
  out.shadowPosNear = computeShadowCoord(uFrame.lightViewProjNear, worldPos);
  out.shadowPosFar = computeShadowCoord(uFrame.lightViewProjFar, worldPos);
  out.normal = worldN;
  out.color = in.color.rgb * in.instColEm.rgb;
  out.uv = vec2<f32>(f32(in.uv16.x), f32(in.uv16.y)) / 256.0;
  out.surfaceKind = 20.0 + fam;
  out.emissiveBoost = in.matFlags.z * 4.0 + in.instColEm.w;
  out.pbrParams = vec2<f32>(in.matFlags.y, clamp(in.matFlags.x, 0.05, 0.98));
  out.vehDamage = vec4<f32>(0.0);
  return out;
}

@vertex
fn vsInstanced(in : InstancedVSIn) -> VSOut {
  let def = deformVehicleVertex(in.pos, in.normal, in.instMatOvrd);
  let scaled = def.pos * in.instScale;
  let worldPos = rotateByQuat(scaled, in.instQuat) + in.instPos;
  let rotNorm = normalize(rotateByQuat(def.norm, in.instQuat));

  var out : VSOut;
  out.clipPos = uFrame.viewProj * vec4<f32>(worldPos, 1.0);
  out.worldPos = worldPos;
  out.shadowPosNear = computeShadowCoord(uFrame.lightViewProjNear, worldPos);
  out.shadowPosFar = computeShadowCoord(uFrame.lightViewProjFar, worldPos);
  out.normal = rotNorm;
  out.vehDamage = def.dmgParam;

  if (in.instMatOvrd.x <= -10.0) {
    // Procedural Textured 3D Firearm / Viewmodel Mesh (4-map PBR + per-instance Roughness & Metallic)
    let isViewmodel = in.instMatOvrd.y >= 15.0;
    let rawMetal = select(in.instMatOvrd.y, in.instMatOvrd.y - 20.0, isViewmodel);
    if (isViewmodel) {
      // Compress 1st-person viewmodel clip depth into [0..0.08*w] so gun & gloves NEVER clip into walls
      // while preserving 100% accurate internal Z-ordering between receiver, optics, mag & fingers!
      out.clipPos.z = out.clipPos.z * 0.08;
    }
    out.color = in.vtxCol * in.instColEm.rgb;
    // 4.25 = procedural firearm: the PBR bake already authored roughness/metallic
    // per material zone, so this must not fall through the generic prop branch.
    out.surfaceKind = 4.25;
    out.pbrParams = vec2<f32>(clamp(rawMetal, 0.0, 1.0), clamp(-in.instMatOvrd.x - 10.0, 0.05, 0.98));
    out.uv = in.uv;
    out.emissiveBoost = in.instColEm.w;
    return out;
  }

  if (in.instMatOvrd.x >= 0.0) {
    // Procedural Architecture Box (PackedArchBox: FacadeGrammar + CityBuildingKit + Compounds)
    let fam = floor(in.instMatOvrd.y + 0.001);
    let instMetal = clamp((in.instMatOvrd.y - fam) * 2.0, 0.0, 1.0);
    out.color = in.vtxCol * in.instColEm.rgb;
    out.surfaceKind = 20.0 + clamp(fam, 0.0, 15.0);
    out.pbrParams = vec2<f32>(instMetal, clamp(in.instMatOvrd.x, 0.05, 0.98));
    out.uv = vec2<f32>(worldPos.x * 0.25, worldPos.z * 0.25);
    out.emissiveBoost = in.instColEm.w;
    // Facade frame for the procedural window grammar: (metres from the face centre along the
    // wall, metres above the box base, box height, half width of this face). Packed through the
    // otherwise-unused vehicle damage channel; the fragment stage only reads it for arch boxes.
    let hy = in.instScale.y * 0.5;
    let lq = vec4<f32>(-in.instQuat.x, -in.instQuat.y, -in.instQuat.z, in.instQuat.w);
    let localP = rotateByQuat(worldPos - in.instPos, lq);
    let localN = rotateByQuat(rotNorm, lq);
    let alongX = abs(localN.x) > abs(localN.z);
    let along = select(localP.z, localP.x, alongX);
    let halfAlong = select(in.instScale.z, in.instScale.x, alongX) * 0.5;
    out.vehDamage = vec4<f32>(along, localP.y + hy, in.instScale.y, halfAlong);
    return out;
  }

  let mx = in.pbrParams.x;
  var emOut = in.instColEm.w;
  if (mx < -4.5) {
    out.color = in.vtxCol;
    out.surfaceKind = 15.0;
    out.pbrParams = vec2<f32>(0.10, in.pbrParams.y);
  } else if (mx < -3.5) {
    out.color = in.vtxCol;
    out.surfaceKind = 14.0;
    out.pbrParams = vec2<f32>(0.10, in.pbrParams.y);
  } else if (mx < -2.5) {
    out.color = in.vtxCol;
    out.surfaceKind = 13.0;
    out.pbrParams = vec2<f32>(0.22, in.pbrParams.y);
    emOut = 0.0;
  } else if (mx < -1.5) {
    out.color = in.vtxCol;
    out.surfaceKind = 12.0;
    out.pbrParams = vec2<f32>(0.10, in.pbrParams.y);
  } else if (mx < -0.5) {
    out.color = in.vtxCol;
    out.surfaceKind = 11.0;
    out.pbrParams = vec2<f32>(0.10, in.pbrParams.y);
  } else if (mx >= 3.5) {
    out.color = in.vtxCol;
    out.surfaceKind = 4.0;
    out.pbrParams = vec2<f32>(mx - 4.0, in.pbrParams.y);
    emOut = 0.0;
  } else if (mx >= 1.5) {
    out.color = in.vtxCol * in.instColEm.rgb;
    out.surfaceKind = 10.0;
    out.pbrParams = vec2<f32>(mx - 2.0, in.pbrParams.y);
    emOut = 0.0;
  } else {
    out.color = in.vtxCol * in.instColEm.rgb;
    out.surfaceKind = 4.0;
    out.pbrParams = in.pbrParams;
  }

  out.uv = in.uv;
  out.emissiveBoost = emOut;
  return out;
}

@vertex
fn vsSkinned(in : SkinnedVSIn) -> VSOut {
  let sm = skinMatrix(in.joints, in.weights);
  let m = uSkin.model * sm;
  let worldPos = (m * vec4<f32>(in.pos, 1.0)).xyz;
  let nMat = mat3x3<f32>(m[0].xyz, m[1].xyz, m[2].xyz);
  let worldNorm = normalize(nMat * in.normal);

  var out : VSOut;
  out.clipPos = uFrame.viewProj * vec4<f32>(worldPos, 1.0);
  out.worldPos = worldPos;
  out.shadowPosNear = computeShadowCoord(uFrame.lightViewProjNear, worldPos);
  out.shadowPosFar = computeShadowCoord(uFrame.lightViewProjFar, worldPos);
  out.normal = worldNorm;
  out.color = in.vtxCol * uSkin.tint.rgb;
  out.uv = in.uv;
  out.surfaceKind = select(5.0, 6.0, uSkin.tint.a > 1.5);
  out.emissiveBoost = 0.0;
  out.pbrParams = select(vec2<f32>(0.04, 0.64), vec2<f32>(0.0, 0.94), uSkin.tint.a > 1.5);
  out.vehDamage = vec4<f32>(0.0);
  return out;
}

// ---------------------------------------------------------------------------
// 2-Cascade Rotated Vogel-Disk PCF Shadows (4/8/16-Tap + Smooth Seam Blend)
// ---------------------------------------------------------------------------
fn ignShadowNoise(pixelPos : vec2<f32>) -> f32 {
  return fract(52.9829189 * fract(dot(pixelPos, vec2<f32>(0.06711056, 0.00583715))));
}

fn sampleCascadeVogelPCF(uvz : vec3<f32>, layer : i32, bias : f32, rotAngle : f32, quality : i32, radiusScale : f32) -> f32 {
  let uv = clamp(uvz.xy, vec2<f32>(0.001), vec2<f32>(0.999));
  let depthRef = uvz.z - bias;
  let texel = (1.0 / 2048.0) * radiusScale;
  let tapCount = select(select(select(4, 8, quality == 1), 16, quality >= 2), 4, quality <= 0);
  let invTaps = 1.0 / f32(tapCount);
  var acc = 0.0;
  for (var i : i32 = 0; i < tapCount; i = i + 1) {
    let r = sqrt((f32(i) + 0.5) * invTaps);
    let theta = f32(i) * 2.39996323 + rotAngle;
    let off = vec2<f32>(cos(theta), sin(theta)) * (r * texel);
    acc += textureSampleCompareLevel(shadowMap, shadowSampler, clamp(uv + off, vec2<f32>(0.0005), vec2<f32>(0.9995)), layer, depthRef);
  }
  return acc * invTaps;
}

fn sampleShadowCSM(nearPos : vec3<f32>, farPos : vec3<f32>, ndotl : f32, fragCoord : vec2<f32>) -> f32 {
  let inNear = nearPos.x > 0.01 && nearPos.x < 0.99 &&
               nearPos.y > 0.01 && nearPos.y < 0.99 &&
               nearPos.z > 0.0 && nearPos.z < 1.0;
  let inFar = farPos.x > 0.005 && farPos.x < 0.995 &&
              farPos.y > 0.005 && farPos.y < 0.995 &&
              farPos.z > 0.0 && farPos.z < 1.0;

  let quality = clamp(i32(round(uFrame.renderQuality.y)), 0, 3);
  let rotAngle = ignShadowNoise(fragCoord) * 6.2831853;
  let nearRadius = select(select(1.25, 1.75, quality == 1), select(2.15, 2.85, quality == 3), quality >= 2);
  let farRadius  = select(1.15, 1.75, quality >= 2);

  let nearBias = max(0.00065, 0.0029 * (1.0 - ndotl));
  let farBias  = max(0.00175, 0.0064 * (1.0 - ndotl));

  let nearSh = sampleCascadeVogelPCF(nearPos, 0, nearBias, rotAngle, quality, nearRadius);
  let farSh  = sampleCascadeVogelPCF(farPos,  1, farBias,  rotAngle, min(quality, 2), farRadius);

  let edgeDist = max(abs(nearPos.x - 0.5), abs(nearPos.y - 0.5));
  let cascadeBlend = smoothstep(0.35, 0.485, edgeDist);
  let farResolved = select(1.0, farSh, inFar);
  return select(farResolved, mix(nearSh, farResolved, cascadeBlend), inNear);
}

fn perturbCotangentNormal(N : vec3<f32>, dp1 : vec3<f32>, dp2 : vec3<f32>, duv1 : vec2<f32>, duv2 : vec2<f32>, mapN : vec3<f32>) -> vec3<f32> {
  let dp2perp = cross(dp2, N);
  let dp1perp = cross(N, dp1);
  let T = dp2perp * duv1.x + dp1perp * duv2.x;
  let B = dp2perp * duv1.y + dp1perp * duv2.y;
  let maxLenSq = max(dot(T, T), dot(B, B));
  if (maxLenSq < 1e-10) {
    return N;
  }
  let invmax = inverseSqrt(maxLenSq);
  return normalize(T * (mapN.x * invmax) + B * (mapN.y * invmax) + N * mapN.z);
}

fn distributionGGX(N : vec3<f32>, H : vec3<f32>, roughness : f32) -> f32 {
  let a = roughness * roughness;
  let a2 = a * a;
  let ndoth = max(dot(N, H), 0.0);
  let ndoth2 = ndoth * ndoth;
  let denom = (ndoth2 * (a2 - 1.0) + 1.0);
  return a2 / max(PI * denom * denom, 0.0001);
}

fn geometrySchlickGGX(ndotv : f32, roughness : f32) -> f32 {
  let r = roughness + 1.0;
  let k = (r * r) / 8.0;
  return ndotv / max(ndotv * (1.0 - k) + k, 0.0001);
}

fn geometrySmith(N : vec3<f32>, V : vec3<f32>, L : vec3<f32>, roughness : f32) -> f32 {
  return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
         geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

fn fresnelSchlick(cosTheta : f32, F0 : vec3<f32>) -> vec3<f32> {
  return F0 + (vec3<f32>(1.0) - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

fn cookTorranceDirect(N : vec3<f32>, V : vec3<f32>, L : vec3<f32>, albedo : vec3<f32>, metallic : f32, roughness : f32, lightCol : vec3<f32>) -> vec3<f32> {
  let H = normalize(L + V);
  let ndotl = max(dot(N, L), 0.0);
  let ndotv = max(dot(N, V), 0.001);
  let F0 = mix(vec3<f32>(0.04), albedo, metallic);
  let NDF = distributionGGX(N, H, roughness);
  let G = geometrySmith(N, V, L, roughness);
  let F = fresnelSchlick(max(dot(H, V), 0.0), F0);
  let spec = (NDF * G * F) / max(4.0 * ndotv * ndotl, 0.001);
  let kD = (vec3<f32>(1.0) - F) * (1.0 - metallic);
  return (kD * albedo / PI + spec) * lightCol * ndotl;
}

struct WorldSurfSample {
  detailMul : vec3<f32>,
  normal    : vec3<f32>,
  ao        : f32,
  roughness : f32,
  metallic  : f32,
};

fn sampleWorldPbr(
  layer : i32,
  worldPos : vec3<f32>,
  geomN : vec3<f32>,
  dp1 : vec3<f32>,
  dp2 : vec3<f32>,
  scale : f32,
  bumpStrength : f32
) -> WorldSurfSample {
  let an = abs(geomN);
  var uv : vec2<f32>;
  var g1 : vec2<f32>;
  var g2 : vec2<f32>;
  var tang : vec3<f32>;
  var bitang : vec3<f32>;
  if (an.y >= an.x && an.y >= an.z) {
    uv = worldPos.xz * scale;
    g1 = dp1.xz * scale;
    g2 = dp2.xz * scale;
    tang = vec3<f32>(1.0, 0.0, 0.0);
    bitang = vec3<f32>(0.0, 0.0, 1.0);
  } else if (an.x >= an.z) {
    uv = vec2<f32>(worldPos.z, worldPos.y) * scale;
    g1 = vec2<f32>(dp1.z, dp1.y) * scale;
    g2 = vec2<f32>(dp2.z, dp2.y) * scale;
    tang = vec3<f32>(0.0, 0.0, 1.0);
    bitang = vec3<f32>(0.0, 1.0, 0.0);
  } else {
    uv = vec2<f32>(worldPos.x, worldPos.y) * scale;
    g1 = vec2<f32>(dp1.x, dp1.y) * scale;
    g2 = vec2<f32>(dp2.x, dp2.y) * scale;
    tang = vec3<f32>(1.0, 0.0, 0.0);
    bitang = vec3<f32>(0.0, 1.0, 0.0);
  }

  let alb = textureSampleGrad(worldAlbedoArr, worldSurfSampler, uv, layer, g1, g2).rgb;
  let nrm = textureSampleGrad(worldNormalArr, worldSurfSampler, uv, layer, g1, g2).xyz * 2.0 - vec3<f32>(1.0);
  let orm = textureSampleGrad(worldOrmArr, worldSurfSampler, uv, layer, g1, g2).rgb;

  let tOrtho = normalize(tang - geomN * dot(geomN, tang));
  let bOrtho = normalize(bitang - geomN * dot(geomN, bitang));
  let perturbedN = normalize(geomN + (tOrtho * nrm.x + bOrtho * nrm.y) * bumpStrength);

  var res : WorldSurfSample;
  // The world PBR albedo used to be folded in as a brightness-only term, which is
  // why grass/sand/stone read as flat plastic. Recover the texture's CHROMA as a
  // neutral-mean multiplier and keep its luminance as a value term, so surfaces
  // gain real grain without double-darkening the vertex colour.
  let texAlb = clamp(alb, vec3<f32>(0.02), vec3<f32>(1.0));
  let texLum = dot(texAlb, vec3<f32>(0.2126, 0.7152, 0.0722));
  let chroma = clamp(texAlb / max(texLum, 0.055), vec3<f32>(0.55), vec3<f32>(1.85));
  let valueT = clamp(texLum * 2.35, 0.52, 1.58);
  res.detailMul = clamp(chroma * valueT, vec3<f32>(0.40), vec3<f32>(1.72));
  res.normal = perturbedN;
  res.ao = clamp(orm.r, 0.35, 1.0);
  res.roughness = clamp(orm.g, 0.08, 0.98);
  res.metallic = clamp(orm.b, 0.0, 1.0);
  return res;
}

// Anti-aliased window rect coverage in [lo,hi] of a repeating cell.
fn cellBand(x : f32, lo : f32, hi : f32) -> f32 {
  let w = max(fwidth(x), 0.0007);
  return smoothstep(lo - w, lo + w, x) * (1.0 - smoothstep(hi - w, hi + w, x));
}

@fragment
fn fsMain(in : VSOut) -> @location(0) vec4<f32> {
  // All texture samples & screen-space derivatives MUST execute in uniform control flow
  let safeUV = select(in.uv, vec2<f32>(0.5, 0.5), in.uv.x < -500.0);
  let texColor = textureSample(albedoTex, albedoSampler, safeUV);
  let normTexSample = textureSample(normalTex, albedoSampler, safeUV).xyz;
  let mrTexSample = textureSample(mrTex, albedoSampler, safeUV).rgb;
  let emTexSample = textureSample(emissiveTex, albedoSampler, safeUV).rgb;
  let dp1 = dpdx(in.worldPos);
  let dp2 = dpdy(in.worldPos);
  let duv1 = dpdx(safeUV);
  let duv2 = dpdy(safeUV);

  if (in.surfaceKind > 3.5 && in.surfaceKind < 6.5 && texColor.a < 0.35) {
    discard;
  }

  var N = normalize(in.normal);
  let L = normalize(uFrame.sunDir.xyz);
  let V = normalize(uFrame.camPos.xyz - in.worldPos);
  let tSec = uFrame.camPos.w;

  let vtxLin = srgbToLinear(in.color);
  let texLin = srgbToLinear(texColor.rgb);
  let emTexLin = srgbToLinear(emTexSample);
  let fogLin = srgbToLinear(uFrame.fogColor.rgb);
  let sunLin = srgbToLinear(uFrame.sunColor.rgb);

  var albedo = vtxLin;
  var metallic = clamp(in.pbrParams.x, 0.0, 1.0);
  var roughness = clamp(in.pbrParams.y, 0.06, 0.98);
  var texAo = clamp(mrTexSample.r, 0.25, 1.0);
  var emissive = vec3<f32>(0.0);
  let nightFactor = clamp(uFrame.fogColor.w, 0.0, 1.0);
  let wetness = clamp(uFrame.weatherParams.y, 0.0, 1.0);
  let snowCover = clamp(uFrame.sunColor.w, 0.0, 1.0);
  var roadPlowClear = 0.0;
  var allowSnow = true;

  // Apply tangent-space normal map on textured GLBs, vehicles, weapons & characters
  if (in.surfaceKind > 3.5 && in.surfaceKind < 16.5 && in.uv.x > -500.0) {
    let mapN = normTexSample * 2.0 - vec3<f32>(1.0);
    if (abs(mapN.x) + abs(mapN.y) > 0.012) {
      let nScale = select(1.15, 1.60, in.surfaceKind < 5.5);
      let boostedN = normalize(vec3<f32>(mapN.xy * nScale, max(0.22, mapN.z)));
      N = perturbCotangentNormal(N, dp1, dp2, duv1, duv2, boostedN);
    }
  }
  if (in.surfaceKind > 3.5 && in.surfaceKind < 6.5 && length(in.worldPos - uFrame.camPos.xyz) < 1.2) {
    // Never frost the player's held 1st-person viewmodel weapon/gloves
    allowSnow = false;
  }

  if (in.surfaceKind >= 19.5) {
    // Native Custom World Meshes (westgate_meshes.bin) + Procedural Architecture (PackedArchBox)
    let fam = round(in.surfaceKind - 20.0);
    if (fam < 0.5) {
      // 0: Painted plaster / stucco / roof shingle on sloped roofs
      let isSlopedRoof = N.y > 0.45 && N.y < 0.96 && in.worldPos.y > 4.0;
      let surf = sampleWorldPbr(select(0, 7, isSlopedRoof), in.worldPos, N, dp1, dp2, select(0.42, 0.55, isSlopedRoof), 0.52);
      N = surf.normal;
      texAo = surf.ao;
      albedo = vtxLin * surf.detailMul * mix(1.0, 0.72, wetness * 0.5);
      roughness = mix(mix(roughness, surf.roughness, 0.45), 0.28, wetness * 0.55);
      emissive = vtxLin * (in.emissiveBoost * (0.45 + 0.95 * nightFactor));
    } else if (fam < 1.5) {
      // 1: Genuine 512x512 Photoreal Road Asphalt + Aggregate Normal Map
      let surf = sampleWorldPbr(1, in.worldPos, N, dp1, dp2, 0.36, 0.68 * (1.0 - wetness * 0.55));
      N = surf.normal;
      texAo = surf.ao;
      let macroPatch = 0.90 + 0.20 * noise2D(in.worldPos.xz * 0.085);
      albedo = vtxLin * surf.detailMul * macroPatch * mix(1.0, 0.44, wetness);
      var paintMask = 0.0;
      if (in.surfaceKind > 21.2) {
        // Roadway ribbon (in.uv.x = [0..1] across carriageway, in.uv.y = s / 16m along road)
        let u = clamp(in.uv.x, 0.0, 1.0);
        let vMeters = in.uv.y * 16.0;
        let tireWear = exp(-pow((abs(u - 0.5) - 0.24) * 14.0, 2.0));
        roadPlowClear = clamp(tireWear * 1.15, 0.0, 0.92);
        albedo *= 1.0 - 0.16 * tireWear;

        let dCenter = abs(u - 0.5);
        // derivative-aware half widths: at grazing angles the analytic stripe is
        // widened to the pixel footprint instead of aliasing into a hard dashed comb.
        let pxW = max(fwidth(u), 0.0006);
        let yellowHalf = clamp(0.0175, pxW * 0.85, 0.14);
        let yellowLine = 1.0 - smoothstep(yellowHalf - pxW, yellowHalf + pxW, dCenter);
        let edgeHalf = clamp(0.0080, pxW * 0.8, 0.12);
        let edgeLine = 1.0 - smoothstep(edgeHalf - pxW, edgeHalf + pxW,
                                        min(abs(u - 0.048), abs(u - 0.952)));
        let dashPhase = fract(vMeters / 9.0);
        let pxV = max(fwidth(vMeters) / 9.0, 0.002);
        let dashMask = (1.0 - smoothstep(0.36 - pxV, 0.36 + pxV, dashPhase)) *
                       smoothstep(0.04 - pxV, 0.04 + pxV, dashPhase);
        let laneHalf = clamp(0.0055, pxW * 0.8, 0.10);
        let laneDash = (1.0 - smoothstep(laneHalf - pxW, laneHalf + pxW,
                                         min(abs(u - 0.265), abs(u - 0.735)))) * dashMask;
        let whitePaint = clamp(edgeLine + laneDash, 0.0, 1.0);
        albedo = mix(albedo, vec3<f32>(0.76, 0.50, 0.045) * surf.detailMul, yellowLine);
        albedo = mix(albedo, vec3<f32>(0.72, 0.74, 0.77) * surf.detailMul, whitePaint);
        paintMask = max(yellowLine, whitePaint);
      }
      let puddle = smoothstep(0.38, 0.78, noise2D(in.worldPos.xz * 0.14)) * wetness * (1.0 - paintMask * 0.65);
      N = normalize(mix(N, vec3<f32>(0.0, 1.0, 0.0), puddle * 0.88));
      let roadFres = pow(1.0 - max(dot(N, V), 0.0), 4.0);
      albedo = mix(albedo, fogLin * 0.64, puddle * roadFres * 0.68);
      metallic = 0.02;
      roughness = mix(mix(surf.roughness, 0.44, paintMask), 0.065, puddle);
    } else if (fam < 2.5) {
      // 2: Concrete sidewalk, curb, plaza, median & brutalist concrete
      let surf = sampleWorldPbr(2, in.worldPos, N, dp1, dp2, 0.34, 0.58);
      N = surf.normal;
      texAo = surf.ao;
      albedo = vtxLin * surf.detailMul * mix(1.0, 0.60, wetness * 0.75);
      roughness = mix(surf.roughness, 0.22, wetness * 0.7);
      emissive = vtxLin * (in.emissiveBoost * (0.45 + 0.95 * nightFactor));
    } else if (fam < 3.5) {
      // 3: Thermoplastic road lane stripe, crosswalk, stop bar & runway marking
      let bead = hash21(floor(in.worldPos.xz * 34.0));
      albedo = vtxLin * (0.94 + 0.12 * bead);
      metallic = 0.05;
      roughness = mix(0.42, 0.18, wetness);
      roadPlowClear = 0.65;
    } else if (fam < 4.5) {
      // 4: Masonry: running-bond brick, limestone, granite & cobblestone
      let surf = sampleWorldPbr(4, in.worldPos, N, dp1, dp2, 0.48, 0.75);
      N = surf.normal;
      texAo = surf.ao;
      albedo = vtxLin * surf.detailMul * mix(1.0, 0.68, wetness * 0.6);
      roughness = mix(surf.roughness, 0.28, wetness * 0.55);
    } else if (fam < 5.5) {
      // 5: Wood planks, pier timber, boardwalk, water towers & crates
      let surf = sampleWorldPbr(5, in.worldPos, N, dp1, dp2, 0.46, 0.68);
      N = surf.normal;
      texAo = surf.ao;
      albedo = vtxLin * surf.detailMul * mix(1.0, 0.62, wetness * 0.7);
      roughness = mix(surf.roughness, 0.30, wetness * 0.6);
    } else if (fam < 6.5) {
      // 6: Architectural & structural metal (mullions, bridge cables/towers, HVAC, containers)
      let surf = sampleWorldPbr(6, in.worldPos, N, dp1, dp2, 0.52, 0.55);
      N = surf.normal;
      texAo = surf.ao;
      albedo = vtxLin * surf.detailMul;
      metallic = max(metallic, max(0.68, surf.metallic));
      roughness = clamp(mix(min(roughness, surf.roughness), 0.16, wetness * 0.5), 0.08, 0.62);
      emissive = vtxLin * (in.emissiveBoost * (0.50 + 0.90 * nightFactor));
    } else if (fam < 7.5) {
      // 7: Park turf, median grass & planter foliage
      let surf = sampleWorldPbr(8, in.worldPos, N, dp1, dp2, 0.45, 0.62);
      N = surf.normal;
      texAo = surf.ao;
      // Four-octave turf: clump-scale, blade-scale, mown stripes and a broad
      // moisture/soil gradient. Without this a lawn is one flat green value.
      let p = in.worldPos.xz;
      let clump = 0.86 + 0.28 * noise2D(p * 0.09);
      let blade = 0.90 + 0.20 * noise2D(p * 0.62 + vec2<f32>(7.3, -3.1));
      let fine = 0.94 + 0.12 * noise2D(p * 2.35);
      let stripes = 0.965 + 0.055 * sin(dot(p, vec2<f32>(0.42, -0.28)) * 3.1);
      let soil = noise2D(p * 0.021 + vec2<f32>(41.0, 17.0));
      let turfTone = mix(vec3<f32>(0.78, 0.86, 0.66), vec3<f32>(1.08, 1.02, 0.84), soil);
      let dry = smoothstep(0.62, 0.92, noise2D(p * 0.035 + vec2<f32>(-9.0, 22.0)));
      albedo = vtxLin * 0.84 * surf.detailMul * clump * blade * fine * stripes * turfTone *
               mix(vec3<f32>(1.0), vec3<f32>(1.16, 1.02, 0.72), dry * 0.55) *
               mix(1.0, 0.66, wetness * 0.5);
      metallic = 0.0;
      roughness = mix(surf.roughness, 0.42, wetness);
    } else if (fam < 8.5) {
      // 8: Architectural Curtainwall / Storefront Glass, reflecting ponds & pool water
      allowSnow = false;
      if (N.y > 0.85) {
        let r1 = sin(in.worldPos.x * 1.65 + tSec * 1.95) * cos(in.worldPos.z * 1.45 - tSec * 1.55);
        let r2 = sin(in.worldPos.x * 3.80 - tSec * 2.55 + in.worldPos.z * 3.10);
        let r3 = noise2D(in.worldPos.xz * 2.10 + vec2<f32>(tSec * 0.52, -tSec * 0.41)) * 2.0 - 1.0;
        N = normalize(vec3<f32>((r1 + r2 * 0.55 + r3 * 0.40) * 0.055, 1.0, (r2 - r1 * 0.55 + r3 * 0.35) * 0.055));
        let pondDeep = mix(vec3<f32>(0.008, 0.048, 0.068), vtxLin * 0.52, 0.45);
        let pondFresnel = pow(1.0 - max(dot(N, V), 0.0), 4.0);
        albedo = mix(pondDeep, fogLin * 0.88 + vec3<f32>(0.02, 0.06, 0.14), clamp(0.18 + pondFresnel * 0.78, 0.0, 0.94));
        metallic = 0.16;
        roughness = 0.038;
        emissive = vtxLin * (in.emissiveBoost * (0.12 + 0.65 * nightFactor));
      } else {
        let roomVar = 0.80 + 0.35 * noise2D(vec2<f32>((in.worldPos.x + in.worldPos.z) * 0.9, in.worldPos.y * 0.7));
        let isLitWindow = in.emissiveBoost > 0.15;
        let nightGlow = smoothstep(0.06, 0.68, nightFactor);
        // per-window character: real curtain wall never reads as one flat sheen
        let winId = floor(in.worldPos.xz * 0.55) + vec2<f32>(floor(in.worldPos.y * 0.62));
        let winVar = hash21(winId);
        albedo = select(vtxLin * (0.42 + 0.30 * winVar),
                        mix(vtxLin * 0.18, vtxLin, nightGlow * 0.75), isLitWindow);
        metallic = select(0.72, mix(0.68, 0.20, nightGlow), isLitWindow);
        roughness = mix(0.045, 0.115, winVar);
        // Fresnel sky reflection: at grazing angles a window mirrors the sky, which
        // is what makes real glass read as glass instead of a dark painted panel.
        let glassFres = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 5.0);
        // A real curtain wall is mostly dark glass with cool grey reflections; mixing straight
        // toward a saturated sky blue is what made every tower read as cyan plastic.
        let skyUp = mix(fogLin, vec3<f32>(0.26, 0.35, 0.47), 0.36);
        let reflAmt = clamp(0.08 + 0.62 * glassFres, 0.0, 0.60) * (1.0 - nightGlow * 0.86);
        albedo = mix(albedo, skyUp * (0.88 + 0.20 * winVar), reflAmt);
        // Mullion grid and spandrel bands, aligned to the box frame when it is available.
        if (in.vehDamage.z > 8.0 && in.vehDamage.w > 3.0) {
          let bu = in.vehDamage.x;
          let bh = in.vehDamage.y;
          let bH = in.vehDamage.z;
          let bhW = in.vehDamage.w;
          let mFrac = abs(fract((bu + bhW) / 1.62) - 0.5) * 2.0;
          let mullion = (1.0 - smoothstep(0.88, 0.99, mFrac)) * smoothstep(0.0, 0.7, bhW - abs(bu));
          let fFrac = fract(bh / 3.55);
          let spandrel = smoothstep(0.70, 0.77, fFrac) * (1.0 - smoothstep(0.95, 0.995, fFrac));
          albedo = mix(albedo, albedo * 0.34 + vec3<f32>(0.010, 0.012, 0.014), mullion * 0.9);
          albedo = mix(albedo, vec3<f32>(0.048, 0.055, 0.066), spandrel * 0.85);
          roughness = mix(roughness, 0.52, spandrel);
          albedo *= mix(0.52, 1.0, smoothstep(0.0, 0.07, fFrac));
          albedo = mix(albedo, albedo * 1.10 + vec3<f32>(0.010),
                       (1.0 - smoothstep(bH - 1.1, bH - 0.8, bh)) * 0.7);
        }
        // a vertical tint gradient sells the reflected building/sky above the street
        albedo *= mix(0.92, 1.06, clamp((in.worldPos.y - 4.0) / 60.0, 0.0, 1.0));
        if (isLitWindow) {
          emissive = vtxLin * (in.emissiveBoost * roomVar * mix(0.04, 1.25, nightGlow));
        }
      }
    } else if (fam >= 11.5) {
    // 12..15: reserved high families (matte painted signage / rubber / terracotta)
    albedo = vtxLin * (0.92 + 0.10 * noise2D(in.worldPos.xz * 3.1));
    metallic = 0.03;
    roughness = 0.72;
    emissive = vtxLin * in.emissiveBoost;
  } else if (fam >= 10.5) {
    // 11: Awning / sign fabric, canvas, matte painted board
    let weave = 0.94 + 0.12 * noise2D(in.worldPos.xz * 26.0);
    albedo = vtxLin * weave * mix(1.0, 0.70, wetness * 0.7);
    metallic = 0.0;
    roughness = mix(0.82, 0.44, wetness);
    emissive = vtxLin * in.emissiveBoost * (0.55 + 0.75 * nightFactor);
  } else if (fam >= 9.5) {
    // 10: Stone pavers / plaza slabs with mortar joint grid + per-slab tone shift
    let grid = vec2<f32>(fract(in.worldPos.x * 0.72), fract(in.worldPos.z * 0.72));
    let joint = smoothstep(0.0, 0.035, min(min(grid.x, 1.0 - grid.x), min(grid.y, 1.0 - grid.y)));
    let slabId = floor(in.worldPos.x * 0.72) + floor(in.worldPos.z * 0.72) * 7.0;
    let tone = 0.90 + 0.14 * hash21(vec2<f32>(slabId, 3.0));
    let surf = sampleWorldPbr(2, in.worldPos, N, dp1, dp2, 0.20, 0.55);
    N = surf.normal;
    texAo = surf.ao;
    albedo = vtxLin * tone * mix(0.52, 1.0, joint) * surf.detailMul * mix(1.0, 0.66, wetness * 0.7);
    metallic = 0.03;
    roughness = mix(mix(0.80, 0.90, 1.0 - joint), 0.18, wetness * 0.8);
  } else if (fam >= 8.5) {
    // 9: Cut ashlar stone / cast concrete panels with recessed joints
    let rowH = 0.62;
    let row = floor(in.worldPos.y / rowH);
    let offX = fract(row * 0.5) * 1.15;
    let jointX = abs(fract((in.worldPos.x + offX) / 2.30) - 0.5) * 2.0;
    let jointY = abs(fract(in.worldPos.y / rowH) - 0.5) * 2.0;
    let joints = smoothstep(0.90, 0.985, max(jointX, jointY));
    let surf = sampleWorldPbr(4, in.worldPos, N, dp1, dp2, 0.42, 0.70);
    N = surf.normal;
    texAo = surf.ao;
    albedo = vtxLin * surf.detailMul * mix(1.0, 0.62, joints * 0.85) * mix(1.0, 0.68, wetness * 0.6);
    metallic = 0.02;
    roughness = mix(surf.roughness, 0.30, wetness * 0.6);
    }

    // --- Procedural facade grammar ----------------------------------------
    // The authored city massing ships as flat-shaded boxes, so every block read as a painted
    // cuboid. Windows, spandrels, sill bands, storefront bays and lit units are generated here
    // in metres from the box frame (packed through vehDamage by the vertex stage), which gives
    // the whole downtown a real floor and bay grid without a single extra triangle.
    if (in.vehDamage.z > 8.0 && in.vehDamage.w > 3.0 && abs(N.y) < 0.9 && fam > 0.5 && fam < 8.5) {
      let u = in.vehDamage.x;
      let hUp = in.vehDamage.y;
      let H = in.vehDamage.z;
      let halfW = in.vehDamage.w;
      let groundH = clamp(min(4.3, H * 0.26), 0.0, 6.0);
      let bays = max(1.0, round((halfW * 2.0) / 3.25));
      let bw = (halfW * 2.0) / bays;
      let floorH = 3.55;
      let uLocal = (u + halfW) / bw;
      let vLocal = (hUp - groundH) / floorH;
      let inBay = cellBand(fract(uLocal), 0.17, 0.83);
      let inFloor = cellBand(fract(vLocal), 0.30, 0.86);
      let aboveGround = smoothstep(groundH - 0.15, groundH + 0.25, hUp);
      let belowRoof = 1.0 - smoothstep(H - 1.2, H - 0.45, hUp);
      let edgeFade = smoothstep(0.0, 0.85, halfW - abs(u));
      let winMask = inBay * inFloor * aboveGround * belowRoof * edgeFade;
      let spandrel = (1.0 - inFloor) * aboveGround * belowRoof * edgeFade;
      let cellId = vec2<f32>(floor(uLocal), floor(vLocal));
      let paneVar = hash21(cellId + vec2<f32>(in.worldPos.x * 0.11, in.worldPos.z * 0.11));
      let glassTint = mix(vec3<f32>(0.030, 0.048, 0.066), vec3<f32>(0.082, 0.112, 0.140), paneVar);
      let skyMix = clamp(0.14 + 0.55 * pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 4.0), 0.0, 0.70);
      albedo = mix(albedo, mix(glassTint, fogLin * 0.90, skyMix), winMask);
      metallic = mix(metallic, 0.62, winMask);
      roughness = mix(roughness, mix(0.07, 0.17, paneVar), winMask);
      albedo = mix(albedo, albedo * 1.10 + vec3<f32>(0.012), spandrel * 0.45);
      // Storefront base: taller glazing behind piers, with a dark fascia band above it.
      let shopMask = (1.0 - aboveGround) * edgeFade;
      let pier = cellBand(fract((u + halfW) / 4.4), 0.055, 0.945);
      let shopGlass = shopMask * pier * step(0.85, hUp) * step(hUp, max(1.6, groundH - 0.85));
      albedo = mix(albedo, vec3<f32>(0.052, 0.060, 0.070), shopGlass * 0.88);
      metallic = mix(metallic, 0.34, shopGlass);
      roughness = mix(roughness, 0.13, shopGlass);
      let fascia = shopMask * cellBand((hUp - groundH) * 0.85, -0.98, -0.55);
      albedo = mix(albedo, albedo * 0.58, fascia * 0.75);
      // Cornice, parapet shadow, plinth and belt courses: masonry buildings are banded
      // horizontally and that banding is what reads as "building" from street level.
      let cornice = 1.0 - smoothstep(0.02, 0.20, abs(hUp - (H - 1.05)));
      let parapetTop = smoothstep(H - 1.05, H - 0.85, hUp);
      albedo = mix(albedo, albedo * 1.22 + vec3<f32>(0.018), cornice * 0.75);
      albedo = mix(albedo, albedo * 0.72, parapetTop * 0.55);
      let underCornice = (1.0 - smoothstep(0.0, 0.30, abs(hUp - (H - 1.18)))) *
                         step(hUp, H - 1.18);
      albedo *= 1.0 - 0.28 * underCornice;
      let plinth = 1.0 - smoothstep(0.0, 0.06, abs(hUp - 1.15));
      albedo = mix(albedo, albedo * 0.66, plinth * 0.8);
      if (fam > 0.5 && fam < 2.5 || fam > 3.5 && fam < 5.5) {
        // string course every third floor on masonry / plaster facades
        let belt = 1.0 - smoothstep(0.03, 0.16, abs(fract(vLocal * 0.3333) - 0.02));
        albedo = mix(albedo, albedo * 1.16, belt * 0.35 * belowRoof);
        albedo *= 1.0 - 0.16 * (1.0 - smoothstep(0.0, 0.12, abs(fract(vLocal * 0.3333) - 0.055))) * belowRoof;
      }
      // Night: a share of the units are lit, storefronts brighter than offices.
      if (nightFactor > 0.04) {
        let lit = step(0.46, hash21(cellId * 1.7 + vec2<f32>(3.0, 7.0)));
        emissive += vec3<f32>(1.0, 0.84, 0.60) * winMask * lit * nightFactor * 1.55;
        emissive += vec3<f32>(0.95, 0.86, 0.70) * shopGlass * nightFactor * 1.20;
      }
    }

  } else if (in.surfaceKind > 14.5) {
    let sirenOn = (u32(round(max(0.0, in.emissiveBoost))) & 2u) != 0u;
    let pulseRed = select(0.06, 0.35 + 1.85 * max(0.0, sin(tSec * 16.0)), sirenOn);
    albedo = vtxLin * texLin;
    metallic = 0.12;
    roughness = 0.10;
    emissive = vec3<f32>(2.85, 0.12, 0.08) * pulseRed;
  } else if (in.surfaceKind > 13.5) {
    let sirenOn = (u32(round(max(0.0, in.emissiveBoost))) & 2u) != 0u;
    let pulseBlue = select(0.06, 0.35 + 1.85 * max(0.0, -sin(tSec * 16.0)), sirenOn);
    albedo = vtxLin * texLin;
    metallic = 0.12;
    roughness = 0.10;
    emissive = vec3<f32>(0.16, 0.65, 3.10) * pulseBlue;
  } else if (in.surfaceKind > 12.5) {
    // Vehicle cabin glass: pristine glossy tint -> frosty spiderweb bullet/crash cracks -> shattered aperture
    albedo = mix(vtxLin * texLin, vec3<f32>(0.014, 0.024, 0.042), 0.72);
    metallic = 0.28;
    roughness = 0.05;
    let gDmg = in.vehDamage.z;
    if (gDmg > 0.12) {
      let webA = abs(sin(in.worldPos.x * 34.0 + in.worldPos.y * 29.0 + in.worldPos.z * 23.0));
      let webB = abs(cos(in.worldPos.x * 21.0 - in.worldPos.y * 37.0 + in.worldPos.z * 31.0));
      let crackLine = smoothstep(0.92 - 0.16 * gDmg, 0.995, max(webA, webB));
      if (gDmg > 0.85) {
        // Shattered open cabin interior with jagged glass rim
        albedo = mix(vec3<f32>(0.008, 0.010, 0.014), vec3<f32>(0.62, 0.72, 0.82), crackLine * 0.45);
        metallic = 0.05;
        roughness = 0.82;
      } else {
        albedo = mix(albedo, vec3<f32>(0.68, 0.78, 0.88), crackLine * gDmg * 0.85);
        roughness = mix(0.05, 0.58, gDmg * 0.75);
      }
    }
  } else if (in.surfaceKind > 11.5) {
    let isBraking = (u32(round(max(0.0, in.emissiveBoost))) & 1u) != 0u;
    let lightBroken = in.vehDamage.w > 0.36;
    albedo = select(vtxLin * texLin, vec3<f32>(0.08, 0.03, 0.03), lightBroken);
    metallic = 0.12;
    roughness = select(0.12, 0.65, lightBroken);
    emissive = select(vec3<f32>(2.45, 0.07, 0.06) * (0.35 + nightFactor * 1.05 + select(0.0, 2.35, isBraking)), vec3<f32>(0.0), lightBroken);
  } else if (in.surfaceKind > 10.5) {
    let lightsOn = (u32(round(max(0.0, in.emissiveBoost))) & 4u) != 0u;
    let lightBroken = in.vehDamage.w > 0.34;
    albedo = select(vtxLin * texLin, vec3<f32>(0.06, 0.07, 0.08), lightBroken);
    metallic = 0.12;
    roughness = select(0.10, 0.68, lightBroken);
    emissive = select(vec3<f32>(2.25, 2.20, 2.05) * (0.28 + max(nightFactor * 1.35, select(0.0, 0.95, lightsOn))), vec3<f32>(0.0), lightBroken);
  } else if (in.surfaceKind > 9.5) {
    // Base coat under the clearcoat: a paint chip is authored for daylight viewing, and used raw
    // as a linear albedo it pushes saturated colours into the tonemapper's shoulder, which is
    // exactly where crimson turns salmon. Darken the base coat so the hue survives.
    albedo = vtxLin * texLin * 0.55;
    metallic = clamp(in.pbrParams.x * mrTexSample.b, 0.0, 1.0);
    roughness = mix(clamp(in.pbrParams.y * mrTexSample.g, 0.06, 0.98), 0.06, 0.45 + wetness * 0.35);
    let crushAmt = in.vehDamage.x;
    let scrapeAmt = in.vehDamage.y;
    if (crushAmt > 0.03 || scrapeAmt > 0.04) {
      let scratchNoise = noise2D(in.worldPos.xz * 18.0 + vec2<f32>(in.worldPos.y * 24.0, in.worldPos.x * 11.0));
      let bareSteelMask = clamp((crushAmt * 1.15 + scrapeAmt * 0.65) * (0.45 + 0.75 * scratchNoise), 0.0, 0.92);
      albedo = mix(albedo, vec3<f32>(0.19, 0.20, 0.22), bareSteelMask);
      metallic = mix(metallic, 0.88, bareSteelMask);
      roughness = mix(roughness, 0.66, bareSteelMask);
      if (scrapeAmt > 0.62) {
        let sootMask = clamp((scrapeAmt - 0.62) * 2.4 * (0.55 + 0.45 * scratchNoise), 0.0, 0.88);
        albedo = mix(albedo, vec3<f32>(0.024, 0.022, 0.021), sootMask);
        metallic = mix(metallic, 0.08, sootMask);
        roughness = mix(roughness, 0.92, sootMask);
      }
    }
  } else if (in.surfaceKind > 5.5) {
    albedo = vtxLin * texLin;
    metallic = 0.0;
    roughness = 0.94;
  } else if (in.surfaceKind > 4.5) {
    albedo = vtxLin * texLin;
    let hasOrm = mrTexSample.b < 0.5;
    metallic = select(clamp(0.04 * mrTexSample.b, 0.0, 1.0), clamp(mrTexSample.b, 0.0, 1.0), hasOrm);
    let baseRough = select(clamp(0.68 * mrTexSample.g, 0.12, 0.96), clamp(mrTexSample.g, 0.12, 0.97), hasOrm);
    roughness = mix(baseRough, 0.36, wetness * 0.55);
  } else if (in.surfaceKind > 4.2 && in.surfaceKind < 4.5) {
    // ---------------------------------------------------------------------
    // Procedural firearms (receiver anodize, machined steel, polymer, lens,
    // engraved plates). The ORM map is physically baked, so roughness comes
    // from the texture and the instance value only trims it — multiplying two
    // already-low roughness values made every gun look like wet plastic.
    // ---------------------------------------------------------------------
    let texRough = clamp(mrTexSample.g, 0.04, 1.0);
    let texMetal = clamp(mrTexSample.b, 0.0, 1.0);
    albedo = vtxLin * texLin;
    metallic = clamp(metallic * (0.35 + 0.65 * texMetal), 0.0, 1.0);
    roughness = clamp(mix(roughness, texRough, 0.78), 0.07, 0.98);
    texAo = clamp(mix(1.0, mrTexSample.r, 0.75), 0.35, 1.0);
    // Fingerprint/oil sheen and rain beading on a carried weapon
    if (wetness > 0.05) {
      roughness = mix(roughness, 0.14, wetness * 0.45);
    }
    // Machined edges catch a skinny specular streak: brighten grazing highlights
    // slightly on metal so chamfers read as cut aluminium rather than paint.
    if (metallic > 0.55) {
      let edgeFres = pow(1.0 - max(dot(normalize(in.normal), V), 0.0), 3.0);
      albedo = albedo * (1.0 + edgeFres * 0.22);
    }
    emissive = vec3<f32>(0.0);
  } else if (in.surfaceKind > 3.5) {
    // Textured PBR GLB Houses, Trees, Aircraft, Ships, Props & Markers
    albedo = vtxLin * texLin;
    metallic = clamp(metallic * mrTexSample.b, 0.0, 1.0);
    roughness = clamp(roughness * mrTexSample.g, 0.06, 0.98);
    // Vehicles, aircraft and street props are almost all untextured GLB meshes with flat PBR
    // factors, which is why they read as painted plastic up close. Add a distance-faded
    // world-space micro-surface (paint flake, orange peel, brushed metal) on normal + roughness
    // only, so it never tints the authored colour.
    if (in.surfaceKind < 5.5) {
      let camDist = length(in.worldPos - uFrame.camPos.xyz);
      let detailFade = clamp(1.0 - (camDist - 8.0) / 52.0, 0.0, 1.0);
      if (detailFade > 0.02) {
        let micro = sampleWorldPbr(10, in.worldPos, N, dp1, dp2, 2.35, 0.55 * detailFade);
        N = normalize(mix(N, micro.normal, detailFade * 0.85));
        roughness = clamp(roughness + (micro.roughness - 0.5) * 0.16 * detailFade, 0.05, 0.98);
      }
    }
    if (in.emissiveBoost < -0.01) {
      emissive = emTexLin * (-in.emissiveBoost);
    } else {
      emissive = albedo * in.emissiveBoost;
    }
    if (abs(N.y) < 0.35 && in.worldPos.y > 4.5 && in.uv.x < -500.0) {
      let cellX = floor(in.worldPos.x * 0.28 + in.worldPos.z * 0.28);
      let cellY = floor(in.worldPos.y * 0.26);
      let gridX = fract(in.worldPos.x * 0.28 + in.worldPos.z * 0.28);
      let gridY = fract(in.worldPos.y * 0.26);
      if (gridX > 0.16 && gridX < 0.84 && gridY > 0.22 && gridY < 0.82) {
        albedo = mix(albedo, vec3<f32>(0.010, 0.025, 0.055), 0.78);
        metallic = 0.25;
        roughness = 0.12;
        let winHash = hash21(vec2<f32>(cellX, cellY));
        if (winHash > 0.50 && nightFactor > 0.05) {
          let warm = mix(vec3<f32>(0.22, 0.65, 1.15), vec3<f32>(1.45, 0.78, 0.18), step(0.66, winHash));
          emissive += warm * (nightFactor * 1.35);
        }
      }
    } else if (wetness > 0.05) {
      roughness = mix(roughness, 0.18, wetness * 0.60);
    }
  } else if (in.surfaceKind > 2.5 && in.surfaceKind < 3.5) {
    let surf = sampleWorldPbr(2, in.worldPos, N, dp1, dp2, 0.34, 0.58);
    N = surf.normal;
    texAo = surf.ao;
    albedo = albedo * surf.detailMul * mix(1.0, 0.62, wetness * 0.7);
    metallic = 0.04;
    roughness = mix(surf.roughness, 0.24, wetness);
  } else if (in.surfaceKind > 1.5 && in.surfaceKind < 2.5) {
    let roadU = in.uv.x;
    let roadDist = in.uv.y;
    let surf = sampleWorldPbr(1, in.worldPos, N, dp1, dp2, 0.36, 0.65 * (1.0 - wetness * 0.55));
    N = surf.normal;
    texAo = surf.ao;
    roadPlowClear = clamp(exp(-pow((abs(roadU - 0.5) - 0.24) * 14.0, 2.0)) * 1.15, 0.0, 0.92);
    albedo = albedo * surf.detailMul * mix(1.0, 0.42, wetness);
    if (abs(roadU - 0.5) > 0.012 && abs(roadU - 0.5) < 0.032) {
      albedo = vec3<f32>(0.76, 0.43, 0.015) * surf.detailMul;
    } else if (roadU < 0.045 || roadU > 0.955) {
      albedo = vec3<f32>(0.68, 0.72, 0.76) * surf.detailMul;
    } else if (abs(roadU - 0.25) < 0.012 || abs(roadU - 0.75) < 0.012) {
      if (fract(roadDist * 0.12) < 0.42) {
        albedo = vec3<f32>(0.65, 0.68, 0.72) * surf.detailMul;
      }
    }
    let puddle = smoothstep(0.35, 0.80, noise2D(in.worldPos.xz * 0.16)) * wetness;
    N = normalize(mix(N, vec3<f32>(0.0, 1.0, 0.0), puddle * 0.88));
    let roadFresnel = pow(1.0 - max(dot(N, V), 0.0), 4.0);
    albedo = mix(albedo, fogLin * 0.65, puddle * roadFresnel * 0.65);
    metallic = 0.02;
    roughness = mix(surf.roughness, 0.08, puddle);
  } else if (in.surfaceKind > 0.5 && in.surfaceKind < 1.5) {
    // Pacific Ocean, Westgate River, East Seaport Harbor, Venice Canals & Mirror Park Lake
    allowSnow = false;
    let px = in.worldPos.x;
    let pz = in.worldPos.z;
    let camDistW = length(in.worldPos - uFrame.camPos.xyz);

    // --- Multi-scale wave field --------------------------------------
    // Steepness must DECREASE with frequency (slope = k*A).  The old constants
    // grew with frequency, which is why distant water looked like corrugated
    // metal instead of an ocean: the 1.15 m octave was steeper than the 41 m
    // swell.  Now the big swell carries the silhouette and the fine trains are
    // only a few percent, fading out completely before they can alias.
    let aaFade = 1.0 - smoothstep(24.0, 900.0, camDistW) * 0.72;
    let swellFade = 1.0 - smoothstep(200.0, 2200.0, camDistW) * 0.34;
    var slope = vec2<f32>(0.0);
    // wave 1 -- 41 m ocean swell
    let k1 = 6.2831853 / 41.0;
    let ph1 = dot(vec2<f32>(px, pz), vec2<f32>(0.82, 0.57)) * k1 - tSec * (3.4 * k1);
    slope = slope + vec2<f32>(0.82, 0.57) * (cos(ph1) * k1 * 0.150 * swellFade);
    // wave 2 -- 17.5 m wind sea
    let k2 = 6.2831853 / 17.5;
    let ph2 = dot(vec2<f32>(px, pz), vec2<f32>(-0.42, 0.91)) * k2 - tSec * (5.1 * k2);
    slope = slope + vec2<f32>(-0.42, 0.91) * (cos(ph2) * k2 * 0.088 * swellFade);
    // wave 3 -- 7.4 m chop
    let k3 = 6.2831853 / 7.4;
    let ph3 = dot(vec2<f32>(px, pz), vec2<f32>(0.64, -0.77)) * k3 - tSec * (7.6 * k3);
    slope = slope + vec2<f32>(0.64, -0.77) * (cos(ph3) * k3 * 0.048 * aaFade);
    // wave 4 -- 3.1 m ripples
    let k4 = 6.2831853 / 3.1;
    let ph4 = dot(vec2<f32>(px, pz), vec2<f32>(-0.91, -0.28)) * k4 - tSec * (11.5 * k4);
    slope = slope + vec2<f32>(-0.91, -0.28) * (cos(ph4) * k4 * 0.014 * aaFade);
    // wave 5 -- 1.15 m capillary texture (near-field only)
    let k5 = 6.2831853 / 1.15;
    let ph5 = dot(vec2<f32>(px, pz), vec2<f32>(0.24, 0.97)) * k5 - tSec * (17.0 * k5);
    slope = slope + vec2<f32>(0.24, 0.97) * (cos(ph5) * k5 * 0.004 * aaFade);
    // fine wind chop + capillary ripples
    let chop = noise2D(vec2<f32>(px * 1.35 + tSec * 1.15, pz * 1.35 - tSec * 0.85)) * 2.0 - 1.0;
    let chop2 = noise2D(vec2<f32>(px * 3.7 - tSec * 2.1, pz * 3.1 + tSec * 1.7)) * 2.0 - 1.0;
    slope = slope + vec2<f32>(chop, chop2) * 0.035 * aaFade;
    let slopeLen = length(slope);
    N = normalize(vec3<f32>(-slope.x, max(0.22, 1.0 - slopeLen * 0.22), -slope.y));

    // --- Water column optics (Beer-Lambert absorption) -----------------
    let waterDepth = max(0.0, -in.uv.x);
    let shallowT = 1.0 - smoothstep(0.0, 7.2, waterDepth);
    // Extinction: red is absorbed fastest, blue survives -> classic ocean grading
    let transR = exp(-waterDepth * 0.42);
    let transG = exp(-waterDepth * 0.16);
    let transB = exp(-waterDepth * 0.072);
    let seabed = mix(vec3<f32>(0.32, 0.30, 0.22), vec3<f32>(0.10, 0.19, 0.14), smoothstep(0.0, 3.0, -in.uv.x) * 0.2);
    // sun-lit shallow sand/rock visible through the column, deep water = navy
    var waterBase = seabed * vec3<f32>(transR, transG, transB) * 0.85;
    let deepCol = vec3<f32>(0.0022, 0.0105, 0.0405);
    waterBase = mix(deepCol, waterBase, shallowT * 0.92);
    // suspended sediment in the harbour / canal mouths
    let turbidity = clamp(shallowT * 0.32 + 0.12 * noise2D(vec2<f32>(px * 0.05, pz * 0.05)), 0.0, 0.42);
    waterBase = mix(waterBase, vec3<f32>(0.055, 0.115, 0.105), turbidity);

    // --- Shoreline foam, swash and breaking crests ----------------------
    let shoreBand = smoothstep(2.4, 0.02, waterDepth);
    let swashPhase = fract((waterDepth * 0.55) + tSec * 0.22);
    let swash = smoothstep(0.02, 0.20, swashPhase) * smoothstep(0.60, 0.34, swashPhase);
    let foamNoise = noise2D(vec2<f32>(px * 2.3 + tSec * 0.35, pz * 2.3 - tSec * 0.28)) * 0.65
                  + noise2D(vec2<f32>(px * 6.1, pz * 6.1)) * 0.35;
    let foamMask = clamp(shoreBand * (0.34 + 0.78 * swash) * (0.45 + 0.9 * foamNoise), 0.0, 1.0);
    // whitecaps on steep crests
    let whitecap = smoothstep(0.72, 0.96, slopeLen) * smoothstep(420.0, 30.0, camDistW);
    waterBase = mix(waterBase, vec3<f32>(0.80, 0.86, 0.90), clamp(foamMask * 0.86 + whitecap * 0.35, 0.0, 0.92));

    // --- Fresnel sky/sun reflection + specular glints -------------------
    let sunL = normalize(uFrame.sunDir.xyz);
    let cosTheta = clamp(dot(N, V), 0.0, 1.0);
    let F0 = 0.020;
    let fresnel = F0 + (1.0 - F0) * pow(1.0 - cosTheta, 5.0);
    // Reflected sky gradient: the horizon band is hazy, the zenith is saturated
    // blue, so glassy water reads as a mirror of the sky dome instead of a flat tint.
    let reflDir = reflect(-V, N);
    let skyT = clamp(reflDir.y * 1.35, 0.0, 1.0);
    let skyRefl = mix(fogLin * 0.86, vec3<f32>(0.15, 0.31, 0.70), pow(skyT, 0.62) * 0.95);
    let horizonGlow = clamp(1.0 - abs(reflDir.y) * 3.2, 0.0, 1.0);
    let H = normalize(sunL + V);
    let spec = pow(max(dot(N, H), 0.0), select(820.0, 260.0, whitecap > 0.02));
    let glint = spec * 7.5 * smoothstep(0.2, 1.0, max(dot(N, sunL), 0.0));
    albedo = mix(waterBase, skyRefl + fogLin * horizonGlow * 0.14, clamp(fresnel * 1.02, 0.0, 0.88));
    // bright sun glitter path
    let glitter = pow(max(dot(N, H), 0.0), 2600.0) * 14.0;
    // Horizon convergence: without it the sea keeps its near-field sheen all the
    // way to the fog line and reads as a tiled sheet rather than open water.
    let farT = smoothstep(220.0, 1500.0, camDistW);
    albedo = mix(albedo, fogLin * 0.96, farT * 0.62);
    emissive = vec3<f32>(1.0, 0.95, 0.84) * clamp(glint + glitter, 0.0, 3.0)
             * max(0.08, sunL.y) * (1.0 - farT * 0.9);
    metallic = 0.02;
    roughness = mix(0.028, 0.30, clamp(foamMask + whitecap, 0.0, 1.0));
    texAo = 1.0;
  } else {
    // Multi-biome Westgate Bay terrain with 512x512 Grass, Coastal Sand & Cliff Granite PBR layers!
    let cliffMask = 1.0 - smoothstep(0.48, 0.70, N.y);
    let beachMask = (1.0 - smoothstep(1.1, 4.2, in.worldPos.y)) * (1.0 - cliffMask);
    let grassSurf = sampleWorldPbr(8, in.worldPos, N, dp1, dp2, 0.38, 0.62);
    let sandSurf  = sampleWorldPbr(9, in.worldPos, N, dp1, dp2, 0.44, 0.50);
    let rockSurf  = sampleWorldPbr(3, in.worldPos, N, dp1, dp2, 0.24, 0.88);

    let detMul = mix(mix(grassSurf.detailMul, sandSurf.detailMul, beachMask), rockSurf.detailMul, cliffMask);
    N = normalize(mix(mix(grassSurf.normal, sandSurf.normal, beachMask), rockSurf.normal, cliffMask));
    texAo = mix(mix(grassSurf.ao, sandSurf.ao, beachMask), rockSurf.ao, cliffMask);
    let baseRough = mix(mix(grassSurf.roughness, sandSurf.roughness, beachMask), rockSurf.roughness, cliffMask);

    let macroVar = 0.90 + 0.20 * noise2D(in.worldPos.xz * 0.045);
    let rockCol = vec3<f32>(0.125, 0.118, 0.108);
    albedo = mix(albedo, rockCol, cliffMask * 0.74);
    albedo = clamp(albedo * detMul * macroVar, vec3<f32>(0.004), vec3<f32>(1.0));
    albedo *= mix(1.0, 0.62, wetness * 0.6);
    metallic = 0.0;
    roughness = mix(baseRough, 0.36, wetness);

    // --- Urban hardscape -------------------------------------------------
    // The terrain under the core blocks is baked as paved (mask rides in surfaceKind as 0..0.2).
    // Grass/cliff detail layered over it made the whole downtown read as towers standing in a
    // park; swap in concrete/asphalt structure with block-scale patching, kerb grain and a wet
    // sheen while leaving parks, beaches and hills untouched.
    let urban = clamp(in.surfaceKind * 5.0, 0.0, 1.0);
    if (urban > 0.005) {
      let paving = sampleWorldPbr(2, in.worldPos, N, dp1, dp2, 0.30, 0.62);
      let pv = in.worldPos.xz;
      // Parcel-scale tint: each lot/yard keeps its own asphalt-concrete-concrete-paver tone,
      // which is what breaks a paved core up when you look down on it.
      let parcel = hash21(floor(pv / 26.0));
      let blockTone = 0.82 + 0.30 * noise2D(pv * 0.032 + vec2<f32>(13.0, 7.0));
      let slabGrain = 0.90 + 0.20 * noise2D(pv * 1.15);
      let joint = 1.0 - 0.20 * smoothstep(0.88, 1.0, abs(sin(pv.x * 0.55)) * abs(sin(pv.y * 0.55)));
      // detailMul carries the texture's value term up to 1.7x; on a paved yard that would land
      // asphalt in mid-grey, so the grain is applied with a compressed range.
      let paveDetail = clamp(paving.detailMul, vec3<f32>(0.58), vec3<f32>(1.20));
      let paveCol = mix(vec3<f32>(0.052, 0.051, 0.050), vec3<f32>(0.170, 0.166, 0.158),
                        clamp(parcel * blockTone, 0.0, 1.0)) *
                    paveDetail * slabGrain * joint;
      albedo = mix(albedo, paveCol, urban);
      // Slab joints, patched repairs, drainage staining and tyre-darkened wheel paths: without
      // these the paved core is one blank sheet at eye level.
      let jg = vec2<f32>(fract(pv.x * 0.58), fract(pv.y * 0.58));
      let jd = min(min(jg.x, 1.0 - jg.x), min(jg.y, 1.0 - jg.y));
      let jointMask = (1.0 - smoothstep(0.0, 0.022, jd)) * urban;
      albedo *= 1.0 - 0.24 * jointMask;
      let patchPick = hash21(floor(pv / 9.0));
      let patchMask = step(0.87, patchPick) * urban;
      albedo = mix(albedo, albedo * 0.72 + vec3<f32>(0.005), patchMask * 0.75);
      let stain = noise2D(pv * 0.11 + vec2<f32>(21.0, 5.0));
      albedo *= mix(1.0, 0.90 + 0.18 * stain, urban);
      N = normalize(mix(N, normalize(mix(N, paving.normal, 0.50)), urban));
      texAo = mix(texAo, paving.ao, urban);
      roughness = mix(roughness, mix(0.82, 0.34, wetness), urban);
      metallic = mix(metallic, 0.02, urban);
    }
  }

  // Physical Winter Snow Accumulation & Frosting across upward-facing open-world surfaces
  if (snowCover > 0.02 && allowSnow && in.worldPos.y > 0.55 && length(emissive) < 0.25) {
    let drift = noise2D(in.worldPos.xz * 0.22) * 0.28 + noise2D(in.worldPos.xz * 1.45) * 0.14;
    let upMask = smoothstep(0.34, 0.76, N.y + (drift - 0.18) * 0.45);
    let vehScale = select(1.0, 0.42, in.surfaceKind > 4.5 && in.surfaceKind < 15.5);
    let snowAmt = clamp(snowCover * upMask * (1.0 - roadPlowClear) * vehScale, 0.0, 0.95);
    if (snowAmt > 0.01) {
      let sparkle = step(0.985, hash21(floor(in.worldPos.xz * 38.0 + V.xz * 5.0))) * 0.35;
      let snowAlb = vec3<f32>(0.80, 0.85, 0.93) + vec3<f32>(sparkle);
      albedo = mix(albedo, snowAlb, snowAmt);
      roughness = mix(roughness, 0.72 - sparkle * 0.35, snowAmt);
      metallic = mix(metallic, 0.02, snowAmt);
      N = normalize(mix(N, vec3<f32>(0.0, 1.0, 0.0), snowAmt * 0.42));
    }
  }

  // Specular-geometry anti-aliasing: rough surfaces resolve to a stable average
  // roughness once a pixel footprint spans many micro-normals (kills sparkle crawl).
  {
    let roughFp = length(fwidth(N)) * 6.0;
    roughness = clamp(roughness + roughFp * 0.55, 0.03, 0.98);
    metallic = clamp(metallic - roughFp * 0.25, 0.0, 1.0);
  }

  let ndotl = max(dot(N, L), 0.0);
  let shadow = sampleShadowCSM(in.shadowPosNear, in.shadowPosFar, ndotl, in.clipPos.xy);

  // -------------------------------------------------------------------------
  // Split-Sum HDR Image-Based Lighting (Day / Golden-Dusk / Night Cubemaps +
  // Karis BRDF LUT + Turquin/Filament Multi-Scattering Energy Compensation)
  // -------------------------------------------------------------------------
  let ndotv = clamp(dot(N, V), 0.005, 1.0);
  let F0 = mix(vec3<f32>(0.04), albedo, metallic);
  let R = reflect(-V, N);
  let specMip = clamp(roughness, 0.0, 1.0) * 4.0;

  let duskWeight = clamp(1.0 - abs(L.y - 0.08) / 0.28, 0.0, 1.0) * (1.0 - nightFactor * 0.85);
  let nightWeight = smoothstep(0.18, 0.88, nightFactor);
  let dayWeight = max(0.0, (1.0 - nightWeight) * (1.0 - duskWeight));
  let wNorm = 1.0 / max(0.001, dayWeight + duskWeight + nightWeight);

  let irrDay   = textureSampleLevel(iblDayCube,    iblSampler, N, 5.0).rgb;
  let irrDusk  = textureSampleLevel(iblSunsetCube, iblSampler, N, 5.0).rgb;
  let irrNight = textureSampleLevel(iblNightCube,  iblSampler, N, 5.0).rgb;
  let diffuseIrradiance = (irrDay * dayWeight + irrDusk * duskWeight + irrNight * nightWeight) * wNorm;

  let specDay   = textureSampleLevel(iblDayCube,    iblSampler, R, specMip).rgb;
  let specDusk  = textureSampleLevel(iblSunsetCube, iblSampler, R, specMip).rgb;
  let specNight = textureSampleLevel(iblNightCube,  iblSampler, R, specMip).rgb;
  var prefilteredSpec = (specDay * dayWeight + specDusk * duskWeight + specNight * nightWeight) * wNorm;

  // Dynamic overcast/rain desaturation & horizon specular occlusion (Lagarde/de Rousiers)
  let overcastDim = mix(1.0, 0.58, clamp(uFrame.weatherParams.x, 0.0, 1.0));
  prefilteredSpec *= overcastDim;
  let brdfSample = textureSampleLevel(iblBrdfLut, iblSampler, vec2<f32>(ndotv, roughness), 0.0).rgb;
  let fRough = max(vec3<f32>(1.0 - roughness), F0) - F0;
  let kS_ibl = F0 + fRough * pow(1.0 - ndotv, 5.0);
  let kD_ibl = (vec3<f32>(1.0) - kS_ibl) * (1.0 - metallic);
  let multiScatter = vec3<f32>(1.0) + F0 * (1.0 / max(brdfSample.b, 0.04) - 1.0);
  let specAo = clamp(pow(ndotv + texAo, exp2(-16.0 * roughness - 1.0)) - 1.0 + texAo, 0.0, 1.0);

  let iblStrength = max(0.0, uFrame.renderQuality.x);
  let diffuseIBL  = kD_ibl * albedo * diffuseIrradiance * texAo;
  let specularIBL = prefilteredSpec * (F0 * brdfSample.r + vec3<f32>(brdfSample.g)) * multiScatter * specAo;

  var lit = (diffuseIBL + specularIBL) * iblStrength;
  lit += cookTorranceDirect(N, V, L, albedo, metallic, roughness, sunLin * 1.85) * shadow;

  // Automotive polyurethane clearcoat layer (mirror mip 0.25 reflection + sharp sun glint)
  if (in.surfaceKind > 9.5 && in.surfaceKind < 10.5) {
    let clearF = fresnelSchlick(ndotv, vec3<f32>(0.04));
    // A crisp reflection is what sells car paint: sampling the cube at a very blurred mip turned
    // the coat into a flat white sheet at grazing angles, which is what read as "pink plastic".
    let ccDay   = textureSampleLevel(iblDayCube,    iblSampler, R, 0.08).rgb;
    let ccDusk  = textureSampleLevel(iblSunsetCube, iblSampler, R, 0.08).rgb;
    let ccNight = textureSampleLevel(iblNightCube,  iblSampler, R, 0.08).rgb;
    var ccEnv = (ccDay * dayWeight + ccDusk * duskWeight + ccNight * nightWeight) * wNorm * overcastDim;
    // Metallic flake layers tint their own reflection. Untinted, a coat reflecting the saturated
    // blue zenith over red paint turns the whole top surface magenta; tinting the reflection with
    // the paint hue keeps the car the colour it was painted and still shows a bright sky sheen.
    let hueMax = max(max(albedo.r, albedo.g), max(albedo.b, 0.02));
    let paintHue = clamp(albedo / hueMax, vec3<f32>(0.0), vec3<f32>(1.0));
    ccEnv = ccEnv * mix(vec3<f32>(0.82), paintHue, 0.62);
    lit += ccEnv * clearF * (0.48 * iblStrength * specAo);
    // Replace the generic dielectric sky reflection with a paint-tinted, attenuated one. The
    // generic term reflects the saturated blue zenith at full strength, which is what pushed a
    // crimson car's upper surfaces towards magenta.
    let paintSpec = specularIBL * iblStrength * mix(vec3<f32>(1.0), paintHue, 0.55) * 0.55;
    lit = lit - specularIBL * iblStrength + paintSpec;
    lit += cookTorranceDirect(N, V, L, vec3<f32>(0.04), 0.0, 0.045, sunLin * 1.15) * shadow;
    // The additive sky reflection plus the tonemapper's shoulder desaturate a deep paint colour
    // (a crimson car turns salmon). Restore the chroma the paint was chosen for, post-lighting.
    let paintLuma = dot(lit, vec3<f32>(0.2126, 0.7152, 0.0722));
    lit = max(vec3<f32>(0.0), mix(vec3<f32>(paintLuma), lit, 1.45));
  }
  lit += emissive;

  // -------------------------------------------------------------------------
  // 3D Froxel Clustered Local Lighting (Up to 256 Point & Cone Spot Lights)
  // -------------------------------------------------------------------------
  if (uFrame.renderQuality.z > 0.5) {
    let viewPos = (uFrame.viewMatrix * vec4<f32>(in.worldPos, 1.0)).xyz;
    let viewDepth = max(-viewPos.z, uFrame.clusterZParams.x);
    if (viewDepth < uFrame.clusterZParams.y) {
      let screenUv = clamp(in.clipPos.xy * uFrame.screenParams.zw, vec2<f32>(0.0), vec2<f32>(0.9999));
      let cx = min(15u, u32(floor(screenUv.x * 16.0)));
      let cy = min(8u,  u32(floor(screenUv.y * 9.0)));
      let cz = u32(clamp(floor(log(viewDepth) * uFrame.clusterZParams.z + uFrame.clusterZParams.w), 0.0, 15.0));
      let cIdx = (cz * 9u + cy) * 16u + cx;
      let cell = sClusterGrid[cIdx];
      let endIdx = cell.x + cell.y;
      for (var ii : u32 = cell.x; ii < endIdx; ii = ii + 1u) {
        let li = sClusterIndices[ii];
        let cl = sClusterLights[li];
        let toLight = cl.posAndRadius.xyz - in.worldPos;
        let distSq = dot(toLight, toLight);
        let radius = max(cl.posAndRadius.w, 0.1);
        if (distSq < radius * radius) {
          let d = sqrt(distSq);
          let pL = toLight / max(d, 0.001);
          var spotAtt = 1.0;
          if (cl.dirAndSpot.w > -1.0) {
            let cosAngle = dot(-pL, cl.dirAndSpot.xyz);
            let cosInner = mix(cl.dirAndSpot.w, 1.0, 0.38);
            spotAtt = smoothstep(cl.dirAndSpot.w, cosInner, cosAngle);
          }
          if (spotAtt > 0.002) {
            let win = clamp(1.0 - d / radius, 0.0, 1.0);
            let att = (win * win * spotAtt) / (1.0 + 0.075 * distSq);
            let plLin = srgbToLinear(cl.colorAndIntensity.rgb) * (cl.colorAndIntensity.w * att);
            lit += cookTorranceDirect(N, V, pL, albedo, metallic, roughness, plLin);
          }
        }
      }
    }
  } else {
    let lightCount = min(u32(max(uFrame.sunDir.w, 0.0)), 24u);
    for (var li : u32 = 0u; li < lightCount; li = li + 1u) {
      let pl = uFrame.pointLights[li];
      let toLight = pl.posAndRadius.xyz - in.worldPos;
      let distSq = dot(toLight, toLight);
      let radius = max(pl.posAndRadius.w, 0.1);
      if (distSq < radius * radius) {
        let d = sqrt(distSq);
        let win = clamp(1.0 - d / radius, 0.0, 1.0);
        let att = (win * win) / (1.0 + 0.08 * distSq);
        let pL = toLight / max(d, 0.001);
        let plLin = srgbToLinear(pl.colorAndIntensity.rgb) * (pl.colorAndIntensity.w * att);
        lit += cookTorranceDirect(N, V, pL, albedo, metallic, roughness, plLin);
      }
    }
  }

  // Physically-motivated Rayleigh + Forward-Mie Aerial Perspective Distance Fog
  let toFrag = in.worldPos - uFrame.camPos.xyz;
  let dist = length(toFrag);
  let viewRay = toFrag / max(dist, 0.001);
  let fogDensity = mix(0.00046, 0.00135, clamp(uFrame.weatherParams.x * 0.85 + uFrame.sunColor.w * 0.45, 0.0, 1.0));
  let distFog = 1.0 - exp(-dist * fogDensity);
  let heightAtten = exp(-max(0.0, in.worldPos.y) * 0.018);
  let fogFactor = clamp(distFog * (0.64 + 0.36 * heightAtten), 0.0, 0.90);
  let sunInscatter = pow(max(dot(viewRay, L), 0.0), 8.0) * (1.0 - nightFactor * 0.85) * 0.24;
  let aerialColor = fogLin + sunLin * sunInscatter;
  lit = mix(lit, aerialColor, fogFactor);

  return vec4<f32>(lit, 1.0);
}
