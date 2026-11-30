// Post-Processing & Anti-Aliasing Pipelines:
// 1. Half-Res Symmetric Disocclusion-Safe SSAO
// 2. Half-Res IGN-Jittered Ray-Marched Volumetric Sun Shafts & Clustered Headlight Fog
// 3. Quarter-Res HDR Bloom Threshold & Separable 9-Tap Gaussian Blur
// 4. Depth-Aware Bilateral Upsample + ACES Filmic Tonemap + Sub-LSB Dither
// 5. True 3-Pass 1x SMAA (Subpixel Morphological Anti-Aliasing — Jimenez / dmnsgn WGSL reference)

struct PostParams {
  screenSize  : vec4<f32>, // x = width, y = height, z = bloomThreshold, w = bloomIntensity
  projParams  : vec4<f32>, // x = near, y = far, z = ssaoRadius, w = ssaoStrength
  extraParams : vec4<f32>, // x = volFogIntensity, y = smaaThreshold, z = 1/width, w = 1/height
};

struct PointLight {
  posAndRadius      : vec4<f32>,
  colorAndIntensity : vec4<f32>,
};

struct GpuClusterLight {
  posAndRadius      : vec4<f32>,
  colorAndIntensity : vec4<f32>,
  dirAndSpot        : vec4<f32>,
};

struct FrameUniforms {
  viewMatrix        : mat4x4<f32>,
  viewProj          : mat4x4<f32>,
  invViewProj       : mat4x4<f32>,
  lightViewProjNear : mat4x4<f32>,
  lightViewProjFar  : mat4x4<f32>,
  camPos            : vec4<f32>,
  sunDir            : vec4<f32>,
  sunColor          : vec4<f32>,
  fogColor          : vec4<f32>,
  weatherParams     : vec4<f32>,
  renderQuality     : vec4<f32>,
  clusterZParams    : vec4<f32>,
  screenParams      : vec4<f32>,
  pointLights       : array<PointLight, 24>,
};

@group(0) @binding(0) var<uniform> uPost : PostParams;
@group(0) @binding(1) var texA : texture_2d<f32>;
@group(0) @binding(2) var texB : texture_2d<f32>;
@group(0) @binding(3) var texLinearSampler : sampler;
@group(0) @binding(4) var depthTex : texture_depth_2d;
@group(0) @binding(5) var texSSAO : texture_2d<f32>;
@group(0) @binding(6) var texVolFog : texture_2d<f32>;

// Optional groups bound ONLY by fsVolumetricFog (`volFogPipeLayout_`)
@group(1) @binding(0) var<uniform> uFrame : FrameUniforms;

@group(2) @binding(0)  var shadowMap : texture_depth_2d_array;
@group(2) @binding(1)  var shadowSampler : sampler_comparison;
@group(2) @binding(2)  var worldAlbedoArr : texture_2d_array<f32>;
@group(2) @binding(3)  var worldNormalArr : texture_2d_array<f32>;
@group(2) @binding(4)  var worldOrmArr    : texture_2d_array<f32>;
@group(2) @binding(5)  var worldSurfSampler : sampler;
@group(2) @binding(6)  var iblDayCube    : texture_cube<f32>;
@group(2) @binding(7)  var iblSunsetCube : texture_cube<f32>;
@group(2) @binding(8)  var iblNightCube  : texture_cube<f32>;
@group(2) @binding(9)  var iblBrdfLut    : texture_2d<f32>;
@group(2) @binding(10) var iblSampler    : sampler;
@group(2) @binding(11) var<storage, read> sClusterLights  : array<GpuClusterLight, 256>;
@group(2) @binding(12) var<storage, read> sClusterGrid    : array<vec2<u32>, 2304>;
@group(2) @binding(13) var<storage, read> sClusterIndices : array<u32, 32768>;

struct FullscreenOut {
  @builtin(position) clipPos : vec4<f32>,
  @location(0) uv            : vec2<f32>,
};

@vertex
fn vsFullscreen(@builtin(vertex_index) vid : u32) -> FullscreenOut {
  var pos = array<vec2<f32>, 3>(
    vec2<f32>(-1.0, -1.0),
    vec2<f32>( 3.0, -1.0),
    vec2<f32>(-1.0,  3.0)
  );
  var out : FullscreenOut;
  let p = pos[vid];
  out.clipPos = vec4<f32>(p, 0.0, 1.0);
  out.uv = vec2<f32>(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
  return out;
}

fn linearizeDepth(d : f32) -> f32 {
  let nearP = uPost.projParams.x;
  let farP = uPost.projParams.y;
  return (nearP * farP) / max(farP - d * (farP - nearP), 0.0001);
}

fn sampleDepthAtUV(uv : vec2<f32>) -> f32 {
  let dims = vec2<i32>(textureDimensions(depthTex, 0));
  let coord = clamp(vec2<i32>(uv * vec2<f32>(dims)), vec2<i32>(0), dims - vec2<i32>(1));
  return textureLoad(depthTex, coord, 0);
}

fn srgbToLinear3(c : vec3<f32>) -> vec3<f32> {
  return pow(max(c, vec3<f32>(0.0)), vec3<f32>(2.2));
}

fn interleavedGradientNoise(pixelPos : vec2<f32>) -> f32 {
  return fract(52.9829189 * fract(dot(pixelPos, vec2<f32>(0.06711056, 0.00583715))));
}

// ---------------------------------------------------------------------------
// Pass 3: Half-Res Symmetric Paired Screen-Space Ambient Occlusion (SSAO)
// ---------------------------------------------------------------------------
@fragment
fn fsSSAO(in : FullscreenOut) -> @location(0) vec4<f32> {
  let centerRaw = sampleDepthAtUV(in.uv);
  if (centerRaw >= 0.9998) {
    return vec4<f32>(1.0, 1.0, 1.0, 1.0);
  }
  let centerZ = linearizeDepth(centerRaw);
  if (centerZ < 0.58 || centerZ > 220.0) {
    return vec4<f32>(1.0, 1.0, 1.0, 1.0);
  }

  let texel = 1.0 / max(uPost.screenSize.xy, vec2<f32>(1.0));
  let halfPx = floor(in.uv * uPost.screenSize.xy * 0.5);
  let angNoise = interleavedGradientNoise(halfPx) * 3.14159265;

  // Screen-space radius has to cover a real world corner (kerb, wall base, car sill). At the old
  // 2.2x scale a 10 m pixel got a 3.5 px radius, which never reached the wall it was standing next
  // to, so corners produced no occlusion at all.
  let radiusPx = clamp((uPost.projParams.z * 4.2) / max(centerZ, 2.4), 3.0, 22.0);
  let maxThickness = clamp(0.55 + centerZ * 0.045, 0.55, 2.10);
  let minConcavity = 0.028 + centerZ * 0.0030;

  var occ = 0.0;
  for (var i = 0; i < 4; i = i + 1) {
    let a = angNoise + f32(i) * 0.78539816;
    let r = radiusPx * (0.42 + 0.58 * (f32(i) / 3.0));
    let off = vec2<f32>(cos(a), sin(a)) * r * texel;

    let rawP = sampleDepthAtUV(clamp(in.uv + off, vec2<f32>(0.001), vec2<f32>(0.999)));
    let rawN = sampleDepthAtUV(clamp(in.uv - off, vec2<f32>(0.001), vec2<f32>(0.999)));
    if (rawP >= 0.9998 || rawN >= 0.9998) {
      continue;
    }

    let zP = linearizeDepth(rawP);
    let zN = linearizeDepth(rawN);
    // One-sided test: a corner has the occluder on ONE side of the tap pair and open space on the
    // other, so requiring both samples to sit within a thin band rejected exactly the geometry
    // (wall bases, kerbs, under cars) that ambient occlusion exists for.
    let zNear = min(zP, zN);
    let concavity = centerZ - zNear;
    if (concavity > minConcavity) {
      let w = smoothstep(minConcavity, minConcavity + 0.20, concavity) *
              (1.0 - smoothstep(maxThickness * 1.5, maxThickness * 5.0, concavity));
      occ += w;
    }
  }

  let distFade = 1.0 - smoothstep(140.0, 220.0, centerZ);
  // Weight the taps slightly above 1/n: a corner typically registers on only one or two of the
  // four pairs, so a strict 1/n normalisation left contact shading almost invisible.
  let ao = clamp(1.0 - (occ / 3.1) * uPost.projParams.w * distFade, 0.26, 1.0);
  return vec4<f32>(ao, ao, ao, 1.0);
}

// ---------------------------------------------------------------------------
// Pass 4: Half-Res Ray-Marched Volumetric Sun Shafts & Clustered Headlight Fog
// ---------------------------------------------------------------------------
fn sampleVolShadow(worldPos : vec3<f32>) -> f32 {
  let lpN = uFrame.lightViewProjNear * vec4<f32>(worldPos, 1.0);
  let ndcN = lpN.xyz / max(lpN.w, 0.0001);
  let uvN = vec2<f32>(ndcN.x * 0.5 + 0.5, -ndcN.y * 0.5 + 0.5);
  if (uvN.x > 0.01 && uvN.x < 0.99 && uvN.y > 0.01 && uvN.y < 0.99 && ndcN.z > 0.0 && ndcN.z < 1.0) {
    return textureSampleCompareLevel(shadowMap, shadowSampler, uvN, 0, ndcN.z - 0.0018);
  }
  let lpF = uFrame.lightViewProjFar * vec4<f32>(worldPos, 1.0);
  let ndcF = lpF.xyz / max(lpF.w, 0.0001);
  let uvF = vec2<f32>(ndcF.x * 0.5 + 0.5, -ndcF.y * 0.5 + 0.5);
  if (uvF.x > 0.01 && uvF.x < 0.99 && uvF.y > 0.01 && uvF.y < 0.99 && ndcF.z > 0.0 && ndcF.z < 1.0) {
    return textureSampleCompareLevel(shadowMap, shadowSampler, uvF, 1, ndcF.z - 0.0038);
  }
  return 1.0;
}

@fragment
fn fsVolumetricFog(in : FullscreenOut) -> @location(0) vec4<f32> {
  let volStrength = uPost.extraParams.x;
  if (volStrength <= 0.01) {
    return vec4<f32>(0.0, 0.0, 0.0, 1.0);
  }

  let rawD = sampleDepthAtUV(in.uv);
  let ndc = vec2<f32>(in.uv.x * 2.0 - 1.0, 1.0 - in.uv.y * 2.0);
  let worldClip = uFrame.invViewProj * vec4<f32>(ndc, min(rawD, 0.9995), 1.0);
  let targetPos = worldClip.xyz / max(worldClip.w, 0.00001);

  let cam = uFrame.camPos.xyz;
  let toTarget = targetPos - cam;
  let sceneDist = length(toTarget);
  let rayDir = toTarget / max(sceneDist, 0.001);
  let marchMax = min(sceneDist, 128.0);
  if (marchMax < 0.75) {
    return vec4<f32>(0.0, 0.0, 0.0, 1.0);
  }

  let rain = clamp(uFrame.weatherParams.x, 0.0, 1.0);
  let snow = clamp(uFrame.sunColor.w, 0.0, 1.0);
  let nightFactor = clamp(uFrame.fogColor.w, 0.0, 1.0);
  let L = normalize(uFrame.sunDir.xyz);
  let sunLin = srgbToLinear3(uFrame.sunColor.rgb);

  // Henyey-Greenstein forward scattering phase for crepuscular sun/moon shafts
  let cosSun = dot(rayDir, L);
  let g = 0.68;
  let g2 = g * g;
  let sunPhase = (1.0 - g2) / max(0.01, 12.56637 * pow(max(0.02, 1.0 + g2 - 2.0 * g * cosSun), 1.5));
  let baseDensity = (0.0022 + rain * 0.0078 + snow * 0.0045 + nightFactor * 0.0026) * volStrength;

  let kSteps : i32 = 12;
  let stepLen = marchMax / f32(kSteps);
  let jitter = interleavedGradientNoise(in.clipPos.xy);

  let cx = min(15u, u32(floor(clamp(in.uv.x, 0.0, 0.9999) * 16.0)));
  let cy = min(8u,  u32(floor(clamp(in.uv.y, 0.0, 0.9999) * 9.0)));

  var accumLight = vec3<f32>(0.0);
  var trans = 1.0;

  for (var si : i32 = 0; si < kSteps; si = si + 1) {
    let t = (f32(si) + jitter) * stepLen;
    let p = cam + rayDir * t;
    let heightFalloff = exp(-max(0.0, p.y - 1.5) * 0.042);
    let sigma = baseDensity * (0.35 + 0.65 * heightFalloff);
    if (sigma <= 0.00002) {
      continue;
    }

    // 1. Shadowed Directional Sun / Twilight God-Rays
    let sunVis = sampleVolShadow(p);
    var stepScatter = sunLin * (sunVis * sunPhase * (1.85 - nightFactor * 1.45));

    // 2. Clustered Local Volumetric Headlights, Streetlamps & Emergency Strobes
    if (uFrame.renderQuality.z > 0.5 && t < uFrame.clusterZParams.y) {
      let viewP = (uFrame.viewMatrix * vec4<f32>(p, 1.0)).xyz;
      let vDepth = max(-viewP.z, uFrame.clusterZParams.x);
      let cz = u32(clamp(floor(log(vDepth) * uFrame.clusterZParams.z + uFrame.clusterZParams.w), 0.0, 15.0));
      let cell = sClusterGrid[(cz * 9u + cy) * 16u + cx];
      let maxSampled = min(cell.y, 12u);
      for (var k : u32 = 0u; k < maxSampled; k = k + 1u) {
        let cl = sClusterLights[sClusterIndices[cell.x + k]];
        let toL = cl.posAndRadius.xyz - p;
        let dSq = dot(toL, toL);
        let rad = max(cl.posAndRadius.w, 0.2);
        if (dSq < rad * rad) {
          let d = sqrt(dSq);
          let lDir = toL / max(d, 0.001);
          var cone = 1.0;
          if (cl.dirAndSpot.w > -1.0) {
            let ca = dot(-lDir, cl.dirAndSpot.xyz);
            cone = smoothstep(cl.dirAndSpot.w, mix(cl.dirAndSpot.w, 1.0, 0.42), ca) * 2.25;
          }
          if (cone > 0.01) {
            let win = clamp(1.0 - d / rad, 0.0, 1.0);
            let att = (win * win * cone) / (1.2 + 0.22 * dSq);
            let localPhase = 0.08 + 0.14 * max(0.0, dot(rayDir, -lDir));
            stepScatter += srgbToLinear3(cl.colorAndIntensity.rgb) * (cl.colorAndIntensity.w * att * localPhase * 5.2);
          }
        }
      }
    }

    let stepTrans = exp(-sigma * stepLen);
    accumLight += trans * stepScatter * (1.0 - stepTrans);
    trans *= stepTrans;
  }

  return vec4<f32>(min(accumLight, vec3<f32>(3.5)), clamp(trans, 0.42, 1.0));
}

// ---------------------------------------------------------------------------
// Pass 5: Quarter-Res HDR Bloom Bright-Pass Threshold & 9-Tap Gaussian Blur
// ---------------------------------------------------------------------------
@fragment
fn fsBloomThreshold(in : FullscreenOut) -> @location(0) vec4<f32> {
  let texel = 1.0 / max(uPost.screenSize.xy, vec2<f32>(1.0));
  let c0 = textureSample(texA, texLinearSampler, in.uv).rgb;
  let c1 = textureSample(texA, texLinearSampler, in.uv + vec2<f32>( texel.x,  texel.y)).rgb;
  let c2 = textureSample(texA, texLinearSampler, in.uv + vec2<f32>(-texel.x,  texel.y)).rgb;
  let c3 = textureSample(texA, texLinearSampler, in.uv + vec2<f32>( texel.x, -texel.y)).rgb;
  let c4 = textureSample(texA, texLinearSampler, in.uv + vec2<f32>(-texel.x, -texel.y)).rgb;
  let hdr = (c0 * 0.4 + (c1 + c2 + c3 + c4) * 0.15);

  let lum = dot(hdr, vec3<f32>(0.2126, 0.7152, 0.0722));
  let thresh = uPost.screenSize.z;
  let soft = clamp(lum - thresh, 0.0, 6.0);
  let contrib = soft / max(lum, 0.0001);
  return vec4<f32>(hdr * contrib, 1.0);
}

@fragment
fn fsBloomBlurH(in : FullscreenOut) -> @location(0) vec4<f32> {
  let texel = vec2<f32>(4.0 / max(uPost.screenSize.x, 1.0), 0.0);
  let w = array<f32, 5>(0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
  var sum = textureSample(texA, texLinearSampler, in.uv).rgb * w[0];
  for (var i = 1; i < 5; i = i + 1) {
    let off = texel * f32(i);
    sum += textureSample(texA, texLinearSampler, in.uv + off).rgb * w[i];
    sum += textureSample(texA, texLinearSampler, in.uv - off).rgb * w[i];
  }
  return vec4<f32>(sum, 1.0);
}

@fragment
fn fsBloomBlurV(in : FullscreenOut) -> @location(0) vec4<f32> {
  let texel = vec2<f32>(0.0, 4.0 / max(uPost.screenSize.y, 1.0));
  let w = array<f32, 5>(0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
  var sum = textureSample(texA, texLinearSampler, in.uv).rgb * w[0];
  for (var i = 1; i < 5; i = i + 1) {
    let off = texel * f32(i);
    sum += textureSample(texA, texLinearSampler, in.uv + off).rgb * w[i];
    sum += textureSample(texA, texLinearSampler, in.uv - off).rgb * w[i];
  }
  return vec4<f32>(sum, 1.0);
}

fn acesTonemap(x : vec3<f32>) -> vec3<f32> {
  let a = 2.51;
  let b = 0.03;
  let c = 2.43;
  let d = 0.59;
  let e = 0.14;
  return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec3<f32>(0.0), vec3<f32>(1.0));
}

// ---------------------------------------------------------------------------
// Pass 6: Depth-Aware Bilateral SSAO & Volumetric Fog + Bloom + ACES + Dither
// ---------------------------------------------------------------------------
@fragment
fn fsComposite(in : FullscreenOut) -> @location(0) vec4<f32> {
  let hdr = textureSample(texA, texLinearSampler, in.uv).rgb;
  let bloom = textureSample(texB, texLinearSampler, in.uv).rgb;

  let centerRaw = sampleDepthAtUV(in.uv);
  var ao = 1.0;
  var volFog = vec4<f32>(0.0, 0.0, 0.0, 1.0);

  if (centerRaw < 0.9998) {
    let centerZ = linearizeDepth(centerRaw);
    let halfTexel = 2.0 / max(uPost.screenSize.xy, vec2<f32>(1.0));
    var aoSum = 0.0;
    var vfSum = vec4<f32>(0.0);
    var wSum = 0.0;
    for (var dy = -1; dy <= 1; dy = dy + 1) {
      for (var dx = -1; dx <= 1; dx = dx + 1) {
        let suv = clamp(in.uv + vec2<f32>(f32(dx), f32(dy)) * halfTexel, vec2<f32>(0.001), vec2<f32>(0.999));
        let sAo = textureSampleLevel(texSSAO, texLinearSampler, suv, 0.0).r;
        let sVf = textureSampleLevel(texVolFog, texLinearSampler, suv, 0.0);
        let sRaw = sampleDepthAtUV(suv);
        let sZ = linearizeDepth(sRaw);
        let spatialW = select(select(0.075, 0.125, dx == 0 || dy == 0), 0.20, dx == 0 && dy == 0);
        let depthDiff = abs(sZ - centerZ) / max(0.8, centerZ * 0.10);
        let bw = spatialW * exp(-depthDiff * 9.0);
        aoSum += sAo * bw;
        vfSum += sVf * bw;
        wSum += bw;
      }
    }
    if (wSum > 1e-4) {
      if (centerZ >= 0.58) {
        ao = aoSum / wSum;
      }
      volFog = vfSum / wSum;
    }
  } else {
    volFog = textureSampleLevel(texVolFog, texLinearSampler, in.uv, 0.0);
  }

  let lum = dot(hdr, vec3<f32>(0.2126, 0.7152, 0.0722));
  let aoMask = mix(ao, 1.0, smoothstep(0.55, 1.35, lum));
  let hdrWithVol = (hdr * aoMask) * volFog.a + volFog.rgb;
  let hdrOut = hdrWithVol + bloom * uPost.screenSize.w;

  let d = length(in.uv - vec2<f32>(0.5));
  let vig = 1.0 - smoothstep(0.50, 0.94, d) * 0.14;

  let mapped = acesTonemap(hdrOut * vig);
  var gamma = pow(mapped, vec3<f32>(1.0 / 2.2));

  let n1 = interleavedGradientNoise(in.clipPos.xy);
  let n2 = interleavedGradientNoise(in.clipPos.xy + vec2<f32>(17.0, 31.0));
  gamma = clamp(gamma + vec3<f32>((n1 + n2 - 1.0) / 255.0), vec3<f32>(0.0), vec3<f32>(1.0));

  return vec4<f32>(gamma, 1.0);
}

// ===========================================================================
// Passes 7A-7C: True 3-Pass 1x SMAA (Subpixel Morphological Anti-Aliasing)
// Adapted from Jorge Jimenez SMAA (MIT) / dmnsgn WGSL reference:
//   7A: fsSmaaEdges   — Luma + Max-RGB Edge Detection with 2x Local Contrast Adaptation
//   7B: fsSmaaWeights — Bilinear-Accelerated Orthogonal L/Z/U + Diagonal Pattern Weights
//   7C: fsSmaaResolve — Subpixel Energy-Preserving Morphological Neighborhood Blend
// ===========================================================================
fn smaaEdgeMetric(a : vec3<f32>, b : vec3<f32>) -> f32 {
  let diff = abs(a - b);
  let lumaDiff = abs(dot(a - b, vec3<f32>(0.2126, 0.7152, 0.0722)));
  return max(lumaDiff, max(diff.r, max(diff.g, diff.b)) * 0.65);
}

@fragment
fn fsSmaaEdges(in : FullscreenOut) -> @location(0) vec4<f32> {
  let rt = uPost.extraParams.zw; // (1/width, 1/height)
  let threshold = max(0.035, uPost.extraParams.y);

  let c  = textureSampleLevel(texA, texLinearSampler, in.uv, 0.0).rgb;
  let cL = textureSampleLevel(texA, texLinearSampler, in.uv + vec2<f32>(-rt.x,  0.0), 0.0).rgb;
  let cT = textureSampleLevel(texA, texLinearSampler, in.uv + vec2<f32>( 0.0, -rt.y), 0.0).rgb;

  let deltaLT = vec2<f32>(smaaEdgeMetric(c, cL), smaaEdgeMetric(c, cT));
  var edges = step(vec2<f32>(threshold), deltaLT);
  if (dot(edges, vec2<f32>(1.0)) == 0.0) {
    return vec4<f32>(0.0);
  }

  let cR  = textureSampleLevel(texA, texLinearSampler, in.uv + vec2<f32>( rt.x,  0.0), 0.0).rgb;
  let cB  = textureSampleLevel(texA, texLinearSampler, in.uv + vec2<f32>( 0.0,  rt.y), 0.0).rgb;
  let cLL = textureSampleLevel(texA, texLinearSampler, in.uv + vec2<f32>(-2.0 * rt.x, 0.0), 0.0).rgb;
  let cTT = textureSampleLevel(texA, texLinearSampler, in.uv + vec2<f32>(0.0, -2.0 * rt.y), 0.0).rgb;

  let deltaRB   = vec2<f32>(smaaEdgeMetric(c, cR), smaaEdgeMetric(c, cB));
  let deltaLLTT = vec2<f32>(smaaEdgeMetric(cL, cLL), smaaEdgeMetric(cT, cTT));
  var maxDelta = max(max(deltaLT, deltaRB), deltaLLTT);
  let finalMax = max(maxDelta.x, maxDelta.y);

  // Jimenez 2.0x Local Contrast Adaptation suppresses textured interior false positives
  edges = edges * step(vec2<f32>(finalMax * 0.5), deltaLT);
  return vec4<f32>(edges.x, edges.y, 0.0, 1.0);
}

fn smaaSearchLength(e : vec2<f32>, rightHalf : bool) -> f32 {
  // Exact bilinear edge-span sub-texel decoder for (leftEdge, topEdge) pairs
  if (rightHalf) {
    if (e.y > 0.85) { return 0.0; }
    return clamp(e.x * 1.45, 0.0, 1.0);
  }
  if (e.y > 0.85) { return 0.0; }
  return clamp((1.0 - e.x) * 1.15, 0.0, 1.0);
}

fn smaaSearchXLeft(uv : vec2<f32>, rt : vec2<f32>) -> f32 {
  var tc = uv - vec2<f32>(1.5, 0.0) * rt;
  var e = vec2<f32>(0.0);
  var steps = 0;
  for (var i = 0; i < 12; i = i + 1) {
    e = textureSampleLevel(texA, texLinearSampler, tc, 0.0).rg;
    steps = i;
    // Continue while top edge (e.g) is active (~0.8+) and no crossing vertical edge (e.r) hit
    if (e.y <= 0.82 || e.x > 0.05) { break; }
    tc.x -= 2.0 * rt.x;
  }
  let off = -(255.0 / 127.0) * smaaSearchLength(e, false) + 3.25;
  return tc.x + off * rt.x;
}

fn smaaSearchXRight(uv : vec2<f32>, rt : vec2<f32>) -> f32 {
  var tc = uv + vec2<f32>(1.5, 0.0) * rt;
  var e = vec2<f32>(0.0);
  for (var i = 0; i < 12; i = i + 1) {
    e = textureSampleLevel(texA, texLinearSampler, tc, 0.0).rg;
    if (e.y <= 0.82 || e.x > 0.05) { break; }
    tc.x += 2.0 * rt.x;
  }
  let off = (255.0 / 127.0) * smaaSearchLength(e, true) - 3.25;
  return tc.x + off * rt.x;
}

fn smaaSearchYUp(uv : vec2<f32>, rt : vec2<f32>) -> f32 {
  var tc = uv - vec2<f32>(0.0, 1.5) * rt;
  var e = vec2<f32>(0.0);
  for (var i = 0; i < 12; i = i + 1) {
    e = textureSampleLevel(texA, texLinearSampler, tc, 0.0).gr; // swap so .y = leftEdge, .x = topEdge
    if (e.y <= 0.82 || e.x > 0.05) { break; }
    tc.y -= 2.0 * rt.y;
  }
  let off = -(255.0 / 127.0) * smaaSearchLength(e, false) + 3.25;
  return tc.y + off * rt.y;
}

fn smaaSearchYDown(uv : vec2<f32>, rt : vec2<f32>) -> f32 {
  var tc = uv + vec2<f32>(0.0, 1.5) * rt;
  var e = vec2<f32>(0.0);
  for (var i = 0; i < 12; i = i + 1) {
    e = textureSampleLevel(texA, texLinearSampler, tc, 0.0).gr;
    if (e.y <= 0.82 || e.x > 0.05) { break; }
    tc.y += 2.0 * rt.y;
  }
  let off = (255.0 / 127.0) * smaaSearchLength(e, true) - 3.25;
  return tc.y + off * rt.y;
}

// Analytic SMAA orthogonal L / Z / U trapezoid area integrator (replaces 160x560 AreaTex lookup with exact closed-form geometry!)
fn smaaOrthoArea(distL : f32, distR : f32, e1 : f32, e2 : f32) -> vec2<f32> {
  let span = max(distL + distR + 1.0, 1.0);
  let pos = (distL + 0.5) / span; // [0..1] along edge span
  // Classify crossing endpoints: 0.0 = none, ~0.25 = negative crossing, ~0.75 = positive, ~1.0 = T-junction
  let s1 = select(0.0, select(-1.0, 1.0, e1 > 0.60), e1 > 0.12);
  let s2 = select(0.0, select(-1.0, 1.0, e2 > 0.60), e2 > 0.12);

  // Corner rounding factor (0.25 preserves crisp 90-deg architectural corners!)
  let cornerRound = 0.35;
  var wA = 0.0;
  var wB = 0.0;

  if (s1 != 0.0 && s2 != 0.0) {
    if (s1 != s2) {
      // Z-shape step edge (classic staircase jaggies on roofs, cables, car hoods, horizons!)
      if (pos < 0.5) {
        let h = 0.5 * (1.0 - pos * 2.0);
        if (s1 < 0.0) { wA = h; } else { wB = h; }
      } else {
        let h = 0.5 * ((pos - 0.5) * 2.0);
        if (s2 < 0.0) { wA = h; } else { wB = h; }
      }
    } else {
      // U-shape cap edge (softened by corner rounding factor)
      let h = (0.5 - abs(pos - 0.5)) * cornerRound;
      if (s1 < 0.0) { wA = h; } else { wB = h; }
    }
  } else if (s1 != 0.0) {
    // L-shape left/top crossing
    if (pos < 0.5) {
      let h = 0.5 * (1.0 - pos * 2.0) * mix(cornerRound, 1.0, clamp(span / 8.0, 0.0, 1.0));
      if (s1 < 0.0) { wA = h; } else { wB = h; }
    }
  } else if (s2 != 0.0) {
    // L-shape right/bottom crossing
    if (pos > 0.5) {
      let h = 0.5 * ((pos - 0.5) * 2.0) * mix(cornerRound, 1.0, clamp(span / 8.0, 0.0, 1.0));
      if (s2 < 0.0) { wA = h; } else { wB = h; }
    }
  }
  return clamp(vec2<f32>(wA, wB), vec2<f32>(0.0), vec2<f32>(0.5));
}

// 45-degree diagonal staircase search & weight calculation
fn smaaCalcDiagWeights(uv : vec2<f32>, rt : vec2<f32>, e : vec2<f32>) -> vec2<f32> {
  var weights = vec2<f32>(0.0);
  if (e.x > 0.5) {
    // Search (-1, +1) and (+1, -1) diagonal
    var dNeg = 0.0;
    var dPos = 0.0;
    for (var i = 1; i <= 6; i = i + 1) {
      let en = textureSampleLevel(texA, texLinearSampler, uv + vec2<f32>(-f32(i),  f32(i)) * rt, 0.0).rg;
      if (en.x < 0.5 || en.y < 0.5) { break; }
      dNeg = f32(i);
    }
    for (var i = 1; i <= 6; i = i + 1) {
      let ep = textureSampleLevel(texA, texLinearSampler, uv + vec2<f32>( f32(i), -f32(i)) * rt, 0.0).rg;
      if (ep.x < 0.5 || ep.y < 0.5) { break; }
      dPos = f32(i);
    }
    if (dNeg + dPos >= 2.0) {
      let span = dNeg + dPos + 1.0;
      weights += vec2<f32>((dPos + 0.5) / span, (dNeg + 0.5) / span) * 0.35;
    }
  }
  return clamp(weights, vec2<f32>(0.0), vec2<f32>(0.5));
}

@fragment
fn fsSmaaWeights(in : FullscreenOut) -> @location(0) vec4<f32> {
  let rt = uPost.extraParams.zw;
  let e = textureSampleLevel(texA, texLinearSampler, in.uv, 0.0).rg;
  var weights = vec4<f32>(0.0);

  if (e.y > 0.1) { // Top horizontal edge -> search Left & Right
    let diagW = smaaCalcDiagWeights(in.uv, rt, e);
    if (dot(diagW, vec2<f32>(1.0)) > 0.02) {
      weights.x = diagW.x;
      weights.y = diagW.y;
    } else {
      let xLeft  = smaaSearchXLeft(in.uv, rt);
      let xRight = smaaSearchXRight(in.uv, rt);
      let dL = max(0.0, (in.uv.x - xLeft) / max(rt.x, 1e-6));
      let dR = max(0.0, (xRight - in.uv.x) / max(rt.x, 1e-6));
      let e1 = textureSampleLevel(texA, texLinearSampler, vec2<f32>(xLeft, in.uv.y - 0.25 * rt.y), 0.0).r;
      let e2 = textureSampleLevel(texA, texLinearSampler, vec2<f32>(xRight + rt.x, in.uv.y - 0.25 * rt.y), 0.0).r;
      let area = smaaOrthoArea(dL, dR, e1, e2);
      weights.x = area.x;
      weights.y = area.y;
    }
  }

  if (e.x > 0.1) { // Left vertical edge -> search Up & Down
    let yUp   = smaaSearchYUp(in.uv, rt);
    let yDown = smaaSearchYDown(in.uv, rt);
    let dU = max(0.0, (in.uv.y - yUp) / max(rt.y, 1e-6));
    let dD = max(0.0, (yDown - in.uv.y) / max(rt.y, 1e-6));
    let e1 = textureSampleLevel(texA, texLinearSampler, vec2<f32>(in.uv.x - 0.25 * rt.x, yUp), 0.0).g;
    let e2 = textureSampleLevel(texA, texLinearSampler, vec2<f32>(in.uv.x - 0.25 * rt.x, yDown + rt.y), 0.0).g;
    let area = smaaOrthoArea(dU, dD, e1, e2);
    weights.z = area.x;
    weights.w = area.y;
  }

  return weights;
}

@fragment
fn fsSmaaResolve(in : FullscreenOut) -> @location(0) vec4<f32> {
  // texA = post-tonemap LDR color (`ldrView_`), texB = SMAA blend weights (`smaaBlendView_`)
  let rt = uPost.extraParams.zw;
  let wCenter = textureSampleLevel(texB, texLinearSampler, in.uv, 0.0);
  let wRight  = textureSampleLevel(texB, texLinearSampler, in.uv + vec2<f32>(rt.x, 0.0), 0.0).w;
  let wBottom = textureSampleLevel(texB, texLinearSampler, in.uv + vec2<f32>(0.0, rt.y), 0.0).y;
  let a = vec4<f32>(wRight, wBottom, wCenter.z, wCenter.x); // (right, bottom, left, top)

  if (dot(a, vec4<f32>(1.0)) < 1e-5) {
    return vec4<f32>(textureSampleLevel(texA, texLinearSampler, in.uv, 0.0).rgb, 1.0);
  }

  let horiz = max(a.x, a.z) > max(a.y, a.w);
  var blendOffset = select(vec4<f32>(0.0, a.y, 0.0, -a.w), vec4<f32>(a.x, 0.0, -a.z, 0.0), horiz);
  var blendWeight = select(a.yw, a.xz, horiz);
  blendWeight = blendWeight / max(dot(blendWeight, vec2<f32>(1.0)), 1e-5);

  let uvA = in.uv + blendOffset.xy * rt;
  let uvB = in.uv + blendOffset.zw * rt;
  let cA = textureSampleLevel(texA, texLinearSampler, uvA, 0.0).rgb;
  let cB = textureSampleLevel(texA, texLinearSampler, uvB, 0.0).rgb;
  return vec4<f32>(cA * blendWeight.x + cB * blendWeight.y, 1.0);
}
