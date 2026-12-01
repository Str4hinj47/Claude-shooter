import * as THREE from "three";

/**
 * Vehicle reflection environment.
 *
 * Car paint is almost entirely a mirror: what sells a real car is *what it reflects*. The level's
 * IBL is a sky-only cubemap (no ground, no buildings), so a clearcoat panel ends up reflecting a
 * flat gradient and reads as injection-moulded plastic. This module captures the actual level —
 * road, facades, sky — from roughly car height at the player's position, prefilters it, and attaches
 * it as an explicit `envMap` on every vehicle material, leaving the scene's ambient IBL untouched.
 *
 * The probe is refreshed lazily (on the first frames of a level, when the player has driven far
 * enough, or when the time-of-day IBL is rebuilt), never more than once every few seconds.
 */

const registered = new Set<THREE.Material>();
let carEnv: THREE.Texture | null = null;
let carEnvVersion = 0;

/** Materials registered before the probe exists still pick it up as soon as it is captured. */
export function registerCarMaterial(mat: THREE.Material | undefined | null): void {
  if (!mat) return;
  registered.add(mat);
  if (carEnv) applyEnv(mat);
}

function applyEnv(mat: THREE.Material) {
  const m = mat as THREE.MeshStandardMaterial;
  if (!("envMap" in m)) return;
  if (m.envMap === carEnv) return;
  m.envMap = carEnv;
  m.needsUpdate = true;
}

export function setCarEnvironment(tex: THREE.Texture | null): void {
  const prev = carEnv;
  carEnv = tex;
  carEnvVersion++;
  for (const m of registered) applyEnv(m);
  // Re-captures replace the probe; drop the previous cube/prefiltered texture so a long drive does
  // not accumulate GPU memory.
  if (prev && prev !== tex) prev.dispose();
}

export function getCarEnvironment(): THREE.Texture | null {
  return carEnv;
}

export function carEnvironmentVersion(): number {
  return carEnvVersion;
}

/**
 * Render the live scene into a cube and prefilter it. Returns null when WebGL/cube capture is not
 * available (tests, servers) so callers can fall back to the scene environment.
 */
export function captureCarEnvironment(
  renderer: THREE.WebGLRenderer,
  scene: THREE.Scene,
  position: THREE.Vector3,
  options: { size?: number; near?: number; far?: number; hide?: THREE.Object3D[] } = {},
): THREE.Texture | null {
  if (!renderer || typeof renderer.setRenderTarget !== "function") return null;
  const size = options.size ?? 128;
  const rt = new THREE.WebGLCubeRenderTarget(size, { type: THREE.HalfFloatType });
  const cam = new THREE.CubeCamera(options.near ?? 0.6, options.far ?? 260, rt);
  const hidden: { obj: THREE.Object3D; visible: boolean }[] = [];
  for (const obj of options.hide ?? []) {
    if (!obj) continue;
    hidden.push({ obj, visible: obj.visible });
    obj.visible = false;
  }
  const prevTarget = renderer.getRenderTarget();
  const prevXr = renderer.xr.enabled;
  try {
    cam.position.copy(position);
    cam.update(renderer, scene);
    const pmrem = new THREE.PMREMGenerator(renderer);
    const pref = pmrem.fromCubemap(rt.texture);
    pmrem.dispose();
    return pref.texture;
  } catch {
    return null;
  } finally {
    for (const h of hidden) h.obj.visible = h.visible;
    renderer.setRenderTarget(prevTarget);
    renderer.xr.enabled = prevXr;
    rt.dispose();
  }
}
