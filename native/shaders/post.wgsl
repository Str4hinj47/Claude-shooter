// Post-Processing Pipelines: Symmetric Disocclusion-Safe SSAO, HDR Bloom, ACES Tonemap + Dither

struct PostParams {
  screenSize  : vec4<f32>, // x = width, y = height, z = bloomThreshold, w = bloomIntensity
  projParams  : vec4<f32>, // x = near, y = far, z = ssaoRadius, w = ssaoStrength
};

@group(0) @binding(0) var<uniform> uPost : PostParams;
@group(0) @binding(1) var texA : texture_2d<f32>;
@group(0) @binding(2) var texB : texture_2d<f32>;
@group(0) @binding(3) var texLinearSampler : sampler;
@group(0) @binding(4) var depthTex : texture_depth_2d;
@group(0) @binding(5) var texSSAO : texture_2d<f32>;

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

// Sin-free Interleaved Gradient Noise (Jorge Jimenez) — zero IEEE-754 float32 sin() banding at any resolution!
fn interleavedGradientNoise(pixelPos : vec2<f32>) -> f32 {
  return fract(52.9829189 * fract(dot(pixelPos, vec2<f32>(0.06711056, 0.00583715))));
}

// ---------------------------------------------------------------------------
// Pass 4: Half-Res Symmetric Paired Screen-Space Ambient Occlusion (SSAO)
// Uses 4 symmetric opposite tap pairs (+off & -off): on ANY flat road, hill,
// floor, or angled wall, 0.5 * (zPos + zNeg) == centerZ -> 0.0% self-occlusion
// and ZERO screen-locked ("burnt-in") horizontal/diagonal contour lines!
// ---------------------------------------------------------------------------
@fragment
fn fsSSAO(in : FullscreenOut) -> @location(0) vec4<f32> {
  let centerRaw = sampleDepthAtUV(in.uv);
  if (centerRaw >= 0.9998) {
    return vec4<f32>(1.0, 1.0, 1.0, 1.0);
  }
  let centerZ = linearizeDepth(centerRaw);
  // Skip near-clip viewmodel range & ultra-distant horizon so FP hands/guns and sky edges stay 100% clean
  if (centerZ < 0.58 || centerZ > 220.0) {
    return vec4<f32>(1.0, 1.0, 1.0, 1.0);
  }

  let texel = 1.0 / max(uPost.screenSize.xy, vec2<f32>(1.0));
  let halfPx = floor(in.uv * uPost.screenSize.xy * 0.5);
  let angNoise = interleavedGradientNoise(halfPx) * 3.14159265;

  let radiusPx = clamp((uPost.projParams.z * 2.2) / max(centerZ, 2.4), 2.5, 13.0);
  let maxThickness = clamp(0.42 + centerZ * 0.025, 0.45, 1.35);
  let minConcavity = 0.035 + centerZ * 0.0035;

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

    // Reject disoccluded foreground/background jumps so silhouettes never ghost onto streets
    if (abs(zP - centerZ) > maxThickness || abs(zN - centerZ) > maxThickness) {
      continue;
    }

    // True 2nd-derivative concavity: identically ZERO on every flat plane regardless of camera tilt!
    let avgNeighborZ = 0.5 * (zP + zN);
    let concavity = centerZ - avgNeighborZ;
    if (concavity > minConcavity) {
      let w = smoothstep(minConcavity, minConcavity + 0.24, concavity) *
              (1.0 - smoothstep(maxThickness * 0.55, maxThickness, concavity));
      occ += w;
    }
  }

  let distFade = 1.0 - smoothstep(140.0, 220.0, centerZ);
  let ao = clamp(1.0 - (occ / 4.0) * uPost.projParams.w * distFade, 0.48, 1.0);
  return vec4<f32>(ao, ao, ao, 1.0);
}

// ---------------------------------------------------------------------------
// Pass 5: Quarter-Res HDR Bloom Bright-Pass Threshold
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

// ---------------------------------------------------------------------------
// Pass 6: Separable 9-Tap Gaussian Bloom Blur (H & V via texel direction)
// ---------------------------------------------------------------------------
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
// Pass 7: HDR + Depth-Aware Bilateral 9-Tap SSAO + Bloom + ACES + 8-Bit Dither
// ---------------------------------------------------------------------------
@fragment
fn fsComposite(in : FullscreenOut) -> @location(0) vec4<f32> {
  let hdr = textureSample(texA, texLinearSampler, in.uv).rgb;
  let bloom = textureSample(texB, texLinearSampler, in.uv).rgb;

  let centerRaw = sampleDepthAtUV(in.uv);
  var ao = 1.0;
  if (centerRaw < 0.9998) {
    let centerZ = linearizeDepth(centerRaw);
    if (centerZ >= 0.58) {
      let ssaoTexel = 2.0 / max(uPost.screenSize.xy, vec2<f32>(1.0));
      var aoSum = 0.0;
      var wSum = 0.0;
      for (var dy = -1; dy <= 1; dy = dy + 1) {
        for (var dx = -1; dx <= 1; dx = dx + 1) {
          let suv = clamp(in.uv + vec2<f32>(f32(dx), f32(dy)) * ssaoTexel, vec2<f32>(0.001), vec2<f32>(0.999));
          let sAo = textureSample(texSSAO, texLinearSampler, suv).r;
          let sRaw = sampleDepthAtUV(suv);
          let sZ = linearizeDepth(sRaw);
          let spatialW = select(select(0.075, 0.125, dx == 0 || dy == 0), 0.20, dx == 0 && dy == 0);
          let depthDiff = abs(sZ - centerZ) / max(0.8, centerZ * 0.10);
          let bw = spatialW * exp(-depthDiff * 9.0);
          aoSum += sAo * bw;
          wSum += bw;
        }
      }
      ao = select(1.0, aoSum / wSum, wSum > 1e-4);
    }
  }

  let lum = dot(hdr, vec3<f32>(0.2126, 0.7152, 0.0722));
  let aoMask = mix(ao, 1.0, smoothstep(0.55, 1.35, lum));
  let hdrOut = hdr * aoMask + bloom * uPost.screenSize.w;

  // Subtle cinematic edge vignette
  let d = length(in.uv - vec2<f32>(0.5));
  let vig = 1.0 - smoothstep(0.50, 0.94, d) * 0.14;

  let mapped = acesTonemap(hdrOut * vig);
  var gamma = pow(mapped, vec3<f32>(1.0 / 2.2));

  // Sub-LSB triangular dither eliminates 8-bit sky/fog Mach banding lines
  let n1 = interleavedGradientNoise(in.clipPos.xy);
  let n2 = interleavedGradientNoise(in.clipPos.xy + vec2<f32>(17.0, 31.0));
  gamma = clamp(gamma + vec3<f32>((n1 + n2 - 1.0) / 255.0), vec3<f32>(0.0), vec3<f32>(1.0));

  return vec4<f32>(gamma, 1.0);
}
