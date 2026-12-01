import * as THREE from "three";

/**
 * Guidance beacon: the volumetric light column, ground pool and floor ring that mark an
 * objective, extraction zone or rescue target.
 *
 * The old markers were flat additive cylinders with a constant 0.16 alpha, which read as a
 * translucent plastic tube. This builds the column out of three cooperating layers:
 *
 *  1. a fresnel-shaded shell that fades out at the silhouette and brightens at the core,
 *  2. a scrolling fbm noise field that makes the shaft read as dust in a light beam,
 *  3. a rising energy band so the column has direction without strobing,
 *
 * and grounds it on a radial light pool plus a rotating dashed ring, so the marker still
 * reads when the column is seen from directly above or from far away.
 */

const BEAM_VERT = /* glsl */ `
  uniform float uHeight;
  varying vec2 vUv;
  varying vec3 vViewNormal;
  varying vec3 vViewDir;
  varying float vWorldY;

  void main() {
    vUv = uv;
    vec4 world = modelMatrix * vec4(position, 1.0);
    vWorldY = world.y;
    vec4 viewPos = viewMatrix * world;
    vViewNormal = normalize(normalMatrix * normal);
    vViewDir = normalize(-viewPos.xyz);
    gl_Position = projectionMatrix * viewPos;
  }
`;

const BEAM_FRAG = /* glsl */ `
  uniform float uTime;
  uniform float uIntensity;
  uniform float uAlphaScale;
  uniform vec3 uCoreColor;
  uniform vec3 uEdgeColor;
  uniform float uHeight;

  varying vec2 vUv;
  varying vec3 vViewNormal;
  varying vec3 vViewDir;
  varying float vWorldY;

  float hash(vec2 p) {
    return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453);
  }

  float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(
      mix(hash(i), hash(i + vec2(1.0, 0.0)), u.x),
      mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), u.x),
      u.y
    );
  }

  float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.55;
    for (int i = 0; i < 4; i++) {
      v += a * noise(p);
      p *= 2.03;
      a *= 0.5;
    }
    return v;
  }

  void main() {
    // 0 at the ground, 1 at the top of the column
    float h = clamp(vUv.y, 0.0, 1.0);

    // Vertical profile: a bright foot, a steady shaft, then a soft dissolve into the sky.
    float foot = smoothstep(0.0, 0.06, h);
    float body = 1.0 - smoothstep(0.22, 1.0, h) * 0.82;
    float head = 1.0 - smoothstep(0.72, 1.0, h);

    // Fresnel: bright through the middle of the cylinder, transparent at the silhouette.
    float facing = abs(dot(normalize(vViewNormal), normalize(vViewDir)));
    float core = pow(facing, 1.35);

    // Dust: two noise fields scrolling at different rates so it never looks like a loop.
    float drift = fbm(vec2(vUv.x * 7.0, h * 3.2 - uTime * 0.35));
    float fine = fbm(vec2(vUv.x * 26.0 + 3.7, h * 9.0 - uTime * 0.9));
    float dust = 0.62 + 0.55 * drift + 0.18 * fine;

    // A soft energy band climbing the column.
    float bandPos = fract(uTime * 0.16);
    float band = smoothstep(0.09, 0.0, abs(h - bandPos)) * 0.5;

    // Keep the peak well under 1.0: with additive blending anything brighter than ~0.35
    // clips to white and the marker loses its colour entirely.
    float alpha = (0.05 + core * 0.30 + band * 0.12) * foot * body * head * dust;
    alpha *= uIntensity * uAlphaScale;
    alpha = min(alpha, 0.55);

    // Bias strongly toward the marker tint; only the very core is allowed to whiten.
    float coreMix = clamp(core * 0.85 + band * 0.35, 0.0, 1.0);
    vec3 color = mix(uEdgeColor, uCoreColor, coreMix * 0.55);
    color *= 0.8 + 0.5 * core;
    // Fade the very bottom of the shaft into the ground glow so there is no hard cut.
    color *= 0.85 + 0.35 * foot;

    gl_FragColor = vec4(color, clamp(alpha, 0.0, 1.0));
    #include <colorspace_fragment>
  }
`;

const POOL_VERT = /* glsl */ `
  varying vec2 vUv;
  void main() {
    vUv = uv;
    gl_Position = projectionMatrix * modelViewMatrix * vec4(position, 1.0);
  }
`;

const POOL_FRAG = /* glsl */ `
  uniform float uTime;
  uniform float uIntensity;
  uniform vec3 uColor;
  uniform float uPulse;
  varying vec2 vUv;

  void main() {
    vec2 p = vUv * 2.0 - 1.0;
    float r = length(p);
    if (r > 1.0) discard;

    // Radial falloff with a hot centre.
    float glow = pow(1.0 - r, 2.2);
    float hot = pow(1.0 - r, 9.0) * 1.6;

    // Dashed ring that rotates, so the marker has motion at a glance.
    float ang = atan(p.y, p.x);
    float ring = smoothstep(0.10, 0.0, abs(r - 0.80));
    float dashes = step(0.45, fract((ang / 6.2831853) * 18.0 + uTime * 0.10));
    float ringGlow = ring * (0.35 + 0.65 * dashes);

    // Slow breathing so it stays alive without strobing.
    float breathe = 0.82 + 0.18 * sin(uTime * 1.6 + uPulse * 6.2831);

    float alpha = (glow * 0.42 + hot * 0.75 + ringGlow * 0.62) * uIntensity * breathe;
    alpha = min(alpha, 0.85);
    gl_FragColor = vec4(uColor * (0.9 + hot * 0.6), alpha);
    #include <colorspace_fragment>
  }
`;

export interface BeaconOptions {
  /** Marker tint (also drives the ground pool). */
  color: THREE.ColorRepresentation;
  /** Ground radius of the pool and ring. */
  radius?: number;
  /** Height of the light column. */
  height?: number;
  /** Overall strength multiplier. */
  intensity?: number;
  /** Start hidden until the objective goes live. */
  visible?: boolean;
}

export class GuidanceBeacon {
  readonly group = new THREE.Group();
  private beamMats: THREE.ShaderMaterial[] = [];
  private poolMat: THREE.ShaderMaterial;
  private beams: THREE.Mesh[] = [];
  private pool: THREE.Mesh;
  private color = new THREE.Color(0x34d399);
  private baseIntensity: number;
  private time = 0;
  private pulseSeed = Math.random();

  constructor(opts: BeaconOptions) {
    const radius = opts.radius ?? 1.6;
    const height = opts.height ?? 24;
    this.baseIntensity = opts.intensity ?? 1;

    const core = new THREE.Color(opts.color);
    const edge = core.clone().lerp(new THREE.Color(0xffffff), 0.12);
    this.color.copy(core);

    const makeBeamMaterial = (opts: { alphaScale: number; blending: THREE.Blending }) =>
      new THREE.ShaderMaterial({
        uniforms: {
          uTime: { value: 0 },
          uIntensity: { value: this.baseIntensity },
          uAlphaScale: { value: opts.alphaScale },
          uCoreColor: { value: edge.clone().multiplyScalar(1.05) },
          uEdgeColor: { value: core.clone() },
          uHeight: { value: height },
        },
        vertexShader: BEAM_VERT,
        fragmentShader: BEAM_FRAG,
        transparent: true,
        depthWrite: false,
        side: THREE.DoubleSide,
        blending: opts.blending,
        toneMapped: false,
      });

    // Two cooperating shells. The haze shell uses normal blending so the column keeps its
    // colour against a bright sky (additive can only ever wash out to white there); the inner
    // shell is additive and supplies the actual "light" reading, especially after bloom.
    const hazeMat = makeBeamMaterial({ alphaScale: 1.0, blending: THREE.NormalBlending });
    const glowMat = makeBeamMaterial({ alphaScale: 0.85, blending: THREE.AdditiveBlending });
    this.beamMats.push(hazeMat, glowMat);

    const makeShell = (mat: THREE.ShaderMaterial, radiusScale: number) => {
      // Slight upward flare: a shaft of light widens as it loses focus, and a straight tube
      // reads as geometry.
      const geo = new THREE.CylinderGeometry(
        Math.max(0.14, radius * 0.30 * radiusScale),
        Math.max(0.2, radius * 0.46 * radiusScale),
        height,
        24,
        1,
        true,
      );
      geo.translate(0, height * 0.5, 0);
      const mesh = new THREE.Mesh(geo, mat);
      mesh.frustumCulled = false;
      mesh.renderOrder = 4;
      this.group.add(mesh);
      this.beams.push(mesh);
      return mesh;
    };
    makeShell(hazeMat, 1.0);
    makeShell(glowMat, 0.55);

    this.poolMat = new THREE.ShaderMaterial({
      uniforms: {
        uTime: { value: 0 },
        uIntensity: { value: this.baseIntensity },
        uColor: { value: core.clone() },
        uPulse: { value: this.pulseSeed },
      },
      vertexShader: POOL_VERT,
      fragmentShader: POOL_FRAG,
      transparent: true,
      depthWrite: false,
      blending: THREE.AdditiveBlending,
      toneMapped: false,
    });
    const poolGeo = new THREE.PlaneGeometry(radius * 2.6, radius * 2.6);
    poolGeo.rotateX(-Math.PI / 2);
    this.pool = new THREE.Mesh(poolGeo, this.poolMat);
    this.pool.position.y = 0.03;
    this.pool.frustumCulled = false;
    this.pool.renderOrder = 3;
    this.group.add(this.pool);

    this.group.visible = opts.visible ?? true;
  }

  get visible(): boolean {
    return this.group.visible;
  }

  set visible(v: boolean) {
    this.group.visible = v;
  }

  /** Retint the marker without rebuilding it (used when an objective flips to "ready"). */
  setColor(color: THREE.ColorRepresentation): void {
    const core = new THREE.Color(color);
    if (core.equals(this.color)) return;
    this.color.copy(core);
    for (const mat of this.beamMats) {
      (mat.uniforms.uEdgeColor.value as THREE.Color).copy(core);
      (mat.uniforms.uCoreColor.value as THREE.Color).copy(core).lerp(new THREE.Color(0xffffff), 0.12);
    }
    (this.poolMat.uniforms.uColor.value as THREE.Color).copy(core);
  }

  /** 0..n strength multiplier; fade a beacon in or out as its objective becomes relevant. */
  setIntensity(intensity: number): void {
    for (const mat of this.beamMats) mat.uniforms.uIntensity.value = intensity;
    this.poolMat.uniforms.uIntensity.value = intensity;
  }

  /** Vertical bob of the whole column, used for the compact rescue marker. */
  setLift(y: number): void {
    this.group.position.y = y;
  }

  update(dt: number): void {
    if (!this.group.visible) return;
    this.time += dt;
    for (const mat of this.beamMats) mat.uniforms.uTime.value = this.time;
    this.poolMat.uniforms.uTime.value = this.time;
  }

  dispose(): void {
    for (const mesh of this.beams) mesh.geometry.dispose();
    this.beams.length = 0;
    for (const mat of this.beamMats) mat.dispose();
    this.beamMats.length = 0;
    this.pool.geometry.dispose();
    this.poolMat.dispose();
    this.group.clear();
  }
}
