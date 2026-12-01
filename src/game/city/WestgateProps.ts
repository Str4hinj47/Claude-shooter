import * as THREE from "three";
import { mergeGeometries } from "three/examples/jsm/utils/BufferGeometryUtils.js";
import { materialFor } from "../kit/surface";
import type { PropBatcher } from "./PropBatcher";
import type { RoadNetwork } from "./RoadNetwork";
import type { TerrainHeightFn } from "./HeightSystem";
import { getDistrictAt } from "./WestgateTerrain";
import type { WestgateTeleportSpot } from "./WestgateWorld";
import { loadInstancedPartsFromGlb } from "./PropModels";
import { OPEN_WORLD_MISSION_SITES } from "./OpenWorldMissions";
import { westgateEngine } from "../../engine/WestgateCore";

function mulberry32(seed: number): () => number {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

/** Cheap deterministic value noise used to knock procedural foliage out of perfect symmetry. */
function propNoise(x: number, y: number, z: number, seed: number): number {
  const s = Math.sin(x * 12.9898 + y * 78.233 + z * 37.719 + seed * 4.117) * 43758.5453;
  return s - Math.floor(s);
}

/** Displaces vertices along their radial direction so a primitive reads as organic. */
function roughenSurface(geo: THREE.BufferGeometry, amount: number, freq: number, seed: number): THREE.BufferGeometry {
  const pos = geo.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    const x = pos.getX(i);
    const y = pos.getY(i);
    const z = pos.getZ(i);
    const n = propNoise(Math.round(x * freq), Math.round(y * freq), Math.round(z * freq), seed);
    const k = 1 + (n - 0.5) * 2 * amount;
    pos.setXYZ(i, x * k, y * k, z * k);
  }
  pos.needsUpdate = true;
  geo.computeVertexNormals();
  return geo;
}

/** Bakes a soft vertical gradient into vertex colours so foliage darkens toward the ground. */
function shadeByHeight(geo: THREE.BufferGeometry, low: number, high: number, baseY: number, spanY: number): THREE.BufferGeometry {
  const pos = geo.attributes.position;
  const colors = new Float32Array(pos.count * 3);
  for (let i = 0; i < pos.count; i++) {
    const t = THREE.MathUtils.clamp((pos.getY(i) - baseY) / Math.max(0.001, spanY), 0, 1);
    const v = low + (high - low) * (0.35 + 0.65 * t);
    colors[i * 3] = v;
    colors[i * 3 + 1] = v;
    colors[i * 3 + 2] = v;
  }
  geo.setAttribute("color", new THREE.BufferAttribute(colors, 3));
  return geo;
}

const streetlightGlowMats: THREE.MeshStandardMaterial[] = [];

export function setStreetlightDarkness(darkness: number): void {
  const d = Math.max(0, Math.min(1, darkness));
  const intensity = 0.2 + d * 4.0;
  for (let i = 0; i < streetlightGlowMats.length; i++) {
    streetlightGlowMats[i].emissiveIntensity = intensity;
  }
}

export function registerWestgatePropPrototypes(batcher: PropBatcher): void {
  const barkMat = materialFor(0x694932, { roughness: 0.9, family: "wood", seed: 19, repeat: 2 });
  const palmCrownMat = materialFor(0x3a7a36, { roughness: 0.78, family: "grass", seed: 23, doubleSide: true });
  const oakCrownMat = materialFor(0x376d34, { roughness: 0.84, family: "grass", seed: 29, repeat: 2 });
  // Same foliage look, but honours the per-vertex height gradient baked into the canopy meshes.
  const oakCrownLitMat = oakCrownMat.clone();
  oakCrownLitMat.vertexColors = true;
  const darkPoleMat = materialFor(0x232931, { roughness: 0.4, metalness: 0.78, family: "metal", seed: 31 });
  const alumMat = materialFor(0x8893a0, { roughness: 0.36, metalness: 0.82, family: "metal", seed: 33 });
  const signBladeMat = new THREE.MeshStandardMaterial({ color: 0x166534, roughness: 0.52, metalness: 0.15 });
  const lampGlowMat = new THREE.MeshStandardMaterial({
    color: 0xfff3d4,
    emissive: 0xffd27d,
    emissiveIntensity: 0.25,
    roughness: 0.18,
  });
  streetlightGlowMats.push(lampGlowMat);
  const carPaintMat = new THREE.MeshStandardMaterial({ color: 0xd1d5db, roughness: 0.18, metalness: 0.65 });
  const cabinGlassMat = new THREE.MeshStandardMaterial({ color: 0x0f1824, roughness: 0.08, metalness: 0.85 });
  const tireMat = new THREE.MeshStandardMaterial({ color: 0x14161a, roughness: 0.88, metalness: 0.05 });
  const alloyMat = materialFor(0xcbd5e1, { roughness: 0.25, metalness: 0.88, family: "metal", seed: 37 });
  const hydrantRed = materialFor(0xc81e1e, { roughness: 0.38, metalness: 0.42, family: "metal", seed: 41 });
  const coconutMat = materialFor(0x52361f, { roughness: 0.85, family: "wood", seed: 43 });

  // 1. California Fan / Date Palm Tree (9.2m tall, 9-segment ringed trunk, crownshaft, coconut cluster & 14 layered fronds)
  const palmTrunkSegs: THREE.BufferGeometry[] = [];
  for (let i = 0; i < 9; i++) {
    const t0 = i / 9;
    const t1 = (i + 1) / 9;
    const rBot = THREE.MathUtils.lerp(0.34, 0.16, t0);
    const rTop = THREE.MathUtils.lerp(0.32, 0.15, t1);
    const seg = new THREE.CylinderGeometry(rTop, rBot, 0.96, 10);
    const leanX = Math.sin(t0 * 1.55) * 0.26;
    const leanZ = Math.cos(t0 * 1.1) * 0.08 - 0.08;
    seg.translate(leanX, i * 0.92 + 0.48, leanZ);
    palmTrunkSegs.push(seg);
  }
  const crownShaft = new THREE.CylinderGeometry(0.19, 0.16, 0.62, 10);
  crownShaft.translate(0.26, 8.45, -0.04);
  palmTrunkSegs.push(crownShaft);
  const palmTrunk = mergeGeometries(palmTrunkSegs, false);

  const coconutParts: THREE.BufferGeometry[] = [];
  for (let c = 0; c < 5; c++) {
    const a = (c / 5) * Math.PI * 2;
    const nut = new THREE.SphereGeometry(0.12, 8, 6);
    nut.scale(0.9, 1.15, 0.9);
    nut.translate(0.26 + Math.cos(a) * 0.22, 8.22, -0.04 + Math.sin(a) * 0.22);
    coconutParts.push(nut);
  }
  const palmCoconuts = mergeGeometries(coconutParts, false);

  const frondShape = new THREE.Shape();
  frondShape.moveTo(0, 0);
  frondShape.quadraticCurveTo(1.2, 0.56, 2.95, -0.45);
  frondShape.quadraticCurveTo(2.1, -0.18, 1.2, 0.02);
  frondShape.lineTo(0, -0.07);
  frondShape.closePath();
  const palmFronds: THREE.BufferGeometry[] = [];
  for (let i = 0; i < 18; i++) {
    const tier = i % 3; // 0: upper shoot, 1: mid arch, 2: lower droop
    const frond = new THREE.ExtrudeGeometry(frondShape, {
      depth: tier === 0 ? 0.22 : 0.28,
      bevelEnabled: true,
      bevelThickness: 0.03,
      bevelSize: 0.025,
      bevelSegments: 1,
    });
    frond.translate(0, 0, tier === 0 ? -0.11 : -0.14);
    frond.rotateX((i % 2 === 0 ? 0.16 : -0.16));
    frond.rotateZ(tier === 0 ? 0.38 : tier === 1 ? 0.04 : -0.28);
    frond.rotateY((i / 18) * Math.PI * 2 + tier * 0.24);
    frond.translate(0.26, 8.65 + (2 - tier) * 0.18, -0.04);
    palmFronds.push(frond);
  }
  const palmCrown = mergeGeometries(palmFronds, false);
  const palmRingCurb = new THREE.CylinderGeometry(0.68, 0.72, 0.14, 12);
  palmRingCurb.translate(0, 0.07, 0);
  batcher.registerPrototype({
    id: "palm_tree",
    colliderSize: [0.65, 6.2, 0.65],
    parts: [
      { geometry: palmTrunk, material: barkMat, preserveBaseColor: true },
      { geometry: palmCoconuts, material: coconutMat, preserveBaseColor: true },
      { geometry: palmCrown, material: palmCrownMat },
      { geometry: palmRingCurb, material: alumMat, preserveBaseColor: true },
    ],
  });

  // 2. Mature Urban Oak / Sycamore Tree (root buttress, multi-bough skeleton & 9 organic foliage clusters)
  const rootFlare = new THREE.CylinderGeometry(0.36, 0.58, 0.65, 10);
  rootFlare.translate(0, 0.32, 0);
  const trunkBase = new THREE.CylinderGeometry(0.25, 0.37, 2.9, 10);
  trunkBase.translate(0, 1.9, 0);
  const boughs: Array<[number, number, number, number, number, number, number]> = [
    [-0.48, 3.45, 0.15, 0.48, 0.2, 1.9, 0.16],
    [0.44, 3.55, -0.18, -0.44, 0.9, 1.85, 0.15],
    [0.12, 3.65, 0.45, 0.38, -1.2, 1.7, 0.14],
    [-0.18, 3.7, -0.42, -0.36, 2.1, 1.65, 0.13],
  ];
  const branchGeos = boughs.map(([bx, by, bz, rz, ry, len, rad]) => {
    const b = new THREE.CylinderGeometry(rad * 0.65, rad, len, 8);
    b.rotateZ(rz);
    b.rotateY(ry);
    b.translate(bx, by, bz);
    return b;
  });
  const oakTrunk = mergeGeometries([rootFlare, trunkBase, ...branchGeos], false);

  // Canopy = a dense inner mass plus a scattering of smaller outer clumps. The outer clumps are
  // detail-1 icosahedra on purpose: they are what breaks the silhouette into leaf-like lobes,
  // while the four detail-2 cores keep the crown reading as one solid mass from across a street.
  const canopyClusters: Array<[number, number, number, number, number, number]> = [
    [0, 4.78, 0, 1.86, 1.38, 1.86],
    [1.2, 4.92, -0.58, 1.28, 1.04, 1.24],
    [-1.16, 4.66, 0.6, 1.3, 1.0, 1.28],
    [0.2, 5.74, 0.24, 1.16, 0.94, 1.14],
    [1.72, 5.22, 0.6, 0.7, 0.6, 0.68],
    [-1.76, 5.08, -0.52, 0.74, 0.62, 0.7],
    [0.38, 4.44, 1.6, 0.78, 0.64, 0.74],
    [-0.54, 4.5, -1.58, 0.76, 0.62, 0.72],
    [1.14, 4.12, -1.26, 0.7, 0.58, 0.66],
    [-1.1, 4.22, 1.3, 0.72, 0.6, 0.68],
    [0.74, 5.98, -0.86, 0.68, 0.56, 0.64],
    [-0.76, 6.02, 0.72, 0.66, 0.55, 0.62],
    [0.06, 6.5, 0.06, 0.6, 0.5, 0.58],
    [1.9, 4.38, -0.18, 0.6, 0.5, 0.58],
    [-1.92, 4.32, -0.06, 0.58, 0.49, 0.56],
  ];
  const oakFoliageParts = canopyClusters.map(([cx, cy, cz, sx, sy, sz], idx) => {
    // Every lobe stays at icosahedron detail 2: coarser shells read as boulders, not leaves.
    const g = new THREE.IcosahedronGeometry(1, 2);
    g.rotateY(idx * 0.71);
    const p = g.attributes.position;
    for (let k = 0; k < p.count; k++) {
      const vx = p.getX(k);
      const vy = p.getY(k);
      const vz = p.getZ(k);
      const bump = 1 + 0.11 * Math.sin(vx * 5.4 + vy * 3.9 + idx) * Math.cos(vz * 4.7 - idx * 0.7);
      p.setXYZ(k, vx * sx * bump, vy * sy * bump, vz * sz * bump);
    }
    g.computeVertexNormals();
    g.translate(cx, cy, cz);
    shadeByHeight(g, 0.62, 1.08, 3.6, 3.2);
    return g;
  });
  const oakCanopy = mergeGeometries(oakFoliageParts, false);
  const oakGrate = new THREE.BoxGeometry(1.42, 0.06, 1.42);
  oakGrate.translate(0, 0.03, 0);
  batcher.registerPrototype({
    id: "oak_tree",
    colliderSize: [0.85, 4.6, 0.85],
    parts: [
      { geometry: oakTrunk, material: barkMat, preserveBaseColor: true },
      { geometry: oakCanopy, material: oakCrownLitMat },
      { geometry: oakGrate, material: darkPoleMat, preserveBaseColor: true },
    ],
  });

  // 3. Detailed Architectural Streetlight (fluted base plinth, tapered mast, curved bracket, cobrahead hood + ped globe)
  const poleBase = new THREE.CylinderGeometry(0.22, 0.3, 0.72, 12);
  poleBase.translate(0, 0.36, 0);
  const poleCollar = new THREE.CylinderGeometry(0.18, 0.22, 0.22, 12);
  poleCollar.translate(0, 0.82, 0);
  const poleShaft = new THREE.CylinderGeometry(0.085, 0.14, 5.95, 10);
  poleShaft.translate(0, 3.88, 0);
  const armBracket = new THREE.BoxGeometry(2.05, 0.1, 0.12);
  armBracket.rotateZ(0.14);
  armBracket.translate(0.96, 6.72, 0);
  const gussetBrace = new THREE.CylinderGeometry(0.03, 0.03, 0.85, 6);
  gussetBrace.rotateZ(-0.78);
  gussetBrace.translate(0.36, 6.38, 0);
  const pedArm = new THREE.BoxGeometry(0.65, 0.07, 0.08);
  pedArm.translate(-0.34, 4.2, 0);
  // Decorative boulevard banner brackets on streetlight shaft
  const bannerArmTop = new THREE.BoxGeometry(0.68, 0.05, 0.05);
  bannerArmTop.translate(0.36, 5.45, 0);
  const bannerArmBot = new THREE.BoxGeometry(0.68, 0.05, 0.05);
  bannerArmBot.translate(0.36, 4.15, 0);
  const streetPoleGeo = mergeGeometries(
    [poleBase, poleCollar, poleShaft, armBracket, gussetBrace, pedArm, bannerArmTop, bannerArmBot],
    false,
  );

  const cobraHood = new THREE.CylinderGeometry(0.22, 0.32, 0.72, 8);
  cobraHood.rotateZ(Math.PI * 0.5);
  cobraHood.scale(1, 0.36, 1.15);
  cobraHood.translate(1.94, 6.84, 0);
  const pedCap = new THREE.CylinderGeometry(0.16, 0.22, 0.12, 10);
  pedCap.translate(-0.62, 4.14, 0);
  const streetAlumGeo = mergeGeometries([cobraHood, pedCap], false);

  const cobraLens = new THREE.BoxGeometry(0.56, 0.06, 0.28);
  cobraLens.translate(1.96, 6.74, 0);
  const pedGlobe = new THREE.CylinderGeometry(0.13, 0.1, 0.24, 10);
  pedGlobe.translate(-0.62, 3.98, 0);
  const streetGlowGeo = mergeGeometries([cobraLens, pedGlobe], false);

  const bannerFabric = new THREE.BoxGeometry(0.54, 1.24, 0.04);
  bannerFabric.translate(0.4, 4.8, 0);

  batcher.registerPrototype({
    id: "streetlight",
    colliderSize: [0.38, 6.4, 0.38],
    parts: [
      { geometry: streetPoleGeo, material: darkPoleMat, preserveBaseColor: true },
      { geometry: streetAlumGeo, material: alumMat, preserveBaseColor: true },
      { geometry: streetGlowGeo, material: lampGlowMat, preserveBaseColor: true, castShadow: false },
      { geometry: bannerFabric, material: signBladeMat, preserveBaseColor: true },
    ],
  });

  // 4. Signal Intersection Mast (base flange, mast, street sign blade, twin 3-aspect visored signal heads, ped box)
  const sigBase = new THREE.CylinderGeometry(0.26, 0.32, 0.55, 12);
  sigBase.translate(0, 0.275, 0);
  const sigMast = new THREE.CylinderGeometry(0.13, 0.2, 5.75, 10);
  sigMast.translate(0, 3.15, 0);
  const sigArm = new THREE.CylinderGeometry(0.08, 0.11, 5.4, 8);
  sigArm.rotateZ(-Math.PI * 0.5);
  sigArm.translate(2.65, 5.82, 0);
  const sigBoxA = new THREE.BoxGeometry(0.42, 1.15, 0.34);
  sigBoxA.translate(3.15, 5.25, 0);
  const sigBoxB = new THREE.BoxGeometry(0.42, 1.15, 0.34);
  sigBoxB.translate(4.75, 5.25, 0);
  const pedBox = new THREE.BoxGeometry(0.24, 0.36, 0.22);
  pedBox.translate(0.18, 1.25, 0);
  const walkSignalHead = new THREE.BoxGeometry(0.34, 0.42, 0.28);
  walkSignalHead.translate(0, 2.75, 0.26);
  const sigCtrlCabinet = new THREE.BoxGeometry(0.42, 0.95, 0.34);
  sigCtrlCabinet.translate(-0.46, 0.48, 0);
  // Signal visors above each lens
  const visorParts: THREE.BufferGeometry[] = [];
  for (const sx of [3.15, 4.75]) {
    for (const sy of [5.58, 5.25, 4.92]) {
      const visor = new THREE.CylinderGeometry(0.13, 0.13, 0.26, 8, 1, true, -Math.PI * 0.5, Math.PI);
      visor.rotateX(Math.PI * 0.5);
      visor.translate(sx, sy + 0.02, 0.22);
      visorParts.push(visor);
    }
  }
  const sigMetalGeo = mergeGeometries(
    [sigBase, sigMast, sigArm, sigBoxA, sigBoxB, pedBox, walkSignalHead, sigCtrlCabinet, ...visorParts],
    false,
  );

  const streetBlade = new THREE.BoxGeometry(1.55, 0.34, 0.06);
  streetBlade.translate(1.55, 5.82, 0.1);

  // Static mast housings kept unlit so TrafficSignalManager's live phase pods control Red/Amber/Green state
  const sigRed = new THREE.MeshStandardMaterial({ color: 0x261214, emissive: 0x450a0a, emissiveIntensity: 0.08 });
  const sigAmber = new THREE.MeshStandardMaterial({ color: 0x261d10, emissive: 0x451a03, emissiveIntensity: 0.06 });
  const sigGreen = new THREE.MeshStandardMaterial({ color: 0x0f2618, emissive: 0x052e16, emissiveIntensity: 0.08 });
  const redGeo = mergeGeometries(
    [3.15, 4.75].map((sx) => {
      const g = new THREE.CylinderGeometry(0.1, 0.1, 0.08, 10);
      g.rotateX(Math.PI * 0.5);
      g.translate(sx, 5.58, 0.17);
      return g;
    }),
    false,
  );
  const ambGeo = mergeGeometries(
    [3.15, 4.75].map((sx) => {
      const g = new THREE.CylinderGeometry(0.1, 0.1, 0.08, 10);
      g.rotateX(Math.PI * 0.5);
      g.translate(sx, 5.25, 0.17);
      return g;
    }),
    false,
  );
  const grnGeo = mergeGeometries(
    [3.15, 4.75].map((sx) => {
      const g = new THREE.CylinderGeometry(0.1, 0.1, 0.08, 10);
      g.rotateX(Math.PI * 0.5);
      g.translate(sx, 4.92, 0.17);
      return g;
    }),
    false,
  );

  batcher.registerPrototype({
    id: "traffic_light",
    colliderSize: [0.48, 5.8, 0.48],
    parts: [
      { geometry: sigMetalGeo, material: darkPoleMat, preserveBaseColor: true },
      { geometry: streetBlade, material: signBladeMat, preserveBaseColor: true },
      { geometry: redGeo, material: sigRed, preserveBaseColor: true, castShadow: false },
      { geometry: ambGeo, material: sigAmber, preserveBaseColor: true, castShadow: false },
      { geometry: grnGeo, material: sigGreen, preserveBaseColor: true, castShadow: false },
    ],
  });

  // 5. Prototype 5 kept for PropBatcher registry parity (never spawned on streets)
  const stubBody = new THREE.BoxGeometry(1.8, 1.1, 4.1);
  stubBody.translate(0, 0.6, 0);
  const stubGlass = new THREE.BoxGeometry(1.5, 0.45, 1.9);
  stubGlass.translate(0, 1.2, -0.1);
  batcher.registerPrototype({
    id: "parked_car",
    colliderSize: [1.85, 1.4, 4.1],
    parts: [
      { geometry: stubBody, material: carPaintMat },
      { geometry: stubGlass, material: cabinGlassMat, preserveBaseColor: true },
      { geometry: new THREE.CylinderGeometry(0.32, 0.32, 0.24, 10), material: tireMat, localOffset: [0, 0.32, 0], preserveBaseColor: true },
    ],
  });

  // 6. Detailed Sidewalk Fire Hydrant (bolted base flange, fluted barrel, dome, pentagonal nut, side caps & steamer port)
  const hydFlange = new THREE.CylinderGeometry(0.24, 0.26, 0.08, 12);
  hydFlange.translate(0, 0.04, 0);
  const hydBody = new THREE.CylinderGeometry(0.17, 0.19, 0.72, 12);
  hydBody.translate(0, 0.42, 0);
  const hydCollar = new THREE.CylinderGeometry(0.21, 0.21, 0.07, 12);
  hydCollar.translate(0, 0.76, 0);
  const hydCap = new THREE.SphereGeometry(0.18, 12, 8);
  hydCap.translate(0, 0.8, 0);
  const hydRedGeo = mergeGeometries([hydFlange, hydBody, hydCollar, hydCap], false);

  const hydNut = new THREE.CylinderGeometry(0.05, 0.06, 0.09, 5);
  hydNut.translate(0, 1.0, 0);
  const hydSideNozzle = new THREE.CylinderGeometry(0.055, 0.055, 0.46, 10);
  hydSideNozzle.rotateZ(Math.PI * 0.5);
  hydSideNozzle.translate(0, 0.58, 0);
  const hydFrontNozzle = new THREE.CylinderGeometry(0.075, 0.075, 0.24, 10);
  hydFrontNozzle.rotateX(Math.PI * 0.5);
  hydFrontNozzle.translate(0, 0.52, 0.13);
  const hydBrassGeo = mergeGeometries([hydNut, hydSideNozzle, hydFrontNozzle], false);

  batcher.registerPrototype({
    id: "hydrant",
    colliderSize: [0.44, 1.05, 0.44],
    parts: [
      { geometry: hydRedGeo, material: hydrantRed, preserveBaseColor: true },
      { geometry: hydBrassGeo, material: alloyMat, preserveBaseColor: true },
    ],
  });

  // 7. Foothills Conifer Pine Tree: eight ragged bough tiers over a visible trunk, each ring
  // jittered so the tree never reads as three stacked ice-cream cones.
  const pineTrunk = new THREE.CylinderGeometry(0.16, 0.36, 3.1, 9);
  pineTrunk.translate(0, 1.55, 0);
  const pineBoughs: THREE.BufferGeometry[] = [];
  const pineTiers = 9;
  for (let t = 0; t < pineTiers; t++) {
    const f = t / (pineTiers - 1);
    const y = 1.55 + f * 5.15;
    const radius = THREE.MathUtils.lerp(2.05, 0.26, f * f * 0.85 + f * 0.15);
    const height = THREE.MathUtils.lerp(1.25, 0.55, f);
    // Open-ended cones: a closed cone shows a flat, dark disc from below, which is what made
    // the old pines read as stacked plates. Drooping the bottom rim gives a branch-line edge.
    const tier = new THREE.ConeGeometry(radius, height, 16, 1, true);
    const tp = tier.attributes.position;
    for (let k = 0; k < tp.count; k++) {
      if (tp.getY(k) > -height * 0.45) continue;
      const vx = tp.getX(k);
      const vz = tp.getZ(k);
      const wobble = 0.86 + propNoise(Math.round(vx * 6), t * 3.1, Math.round(vz * 6), t) * 0.28;
      tp.setXYZ(k, vx * wobble * 1.04, tp.getY(k) - height * 0.24, vz * wobble * 1.04);
    }
    tp.needsUpdate = true;
    tier.rotateY(t * 0.42);
    tier.translate(0, y, 0);
    tier.computeVertexNormals();
    shadeByHeight(tier, 0.58, 1.05, y - height * 0.5, height + 0.4);
    pineBoughs.push(tier);
  }
  const pineCanopy = mergeGeometries(pineBoughs, false);
  batcher.registerPrototype({
    id: "pine_tree",
    colliderSize: [0.7, 5.2, 0.7],
    parts: [
      { geometry: pineTrunk, material: barkMat, preserveBaseColor: true },
      { geometry: pineCanopy, material: oakCrownLitMat },
    ],
  });

  // 8. Roadside / Park Shrub Bush: five overlapping clumps instead of one faceted ball.
  const bushLobes: THREE.BufferGeometry[] = [];
  const bushClumps: Array<[number, number, number, number]> = [
    [0, 0.5, 0, 0.62],
    [0.46, 0.38, 0.2, 0.44],
    [-0.42, 0.4, -0.24, 0.46],
    [0.1, 0.34, -0.48, 0.4],
    [-0.16, 0.62, 0.44, 0.38],
  ];
  bushClumps.forEach(([bx, by, bz, br], i) => {
    const lobe = new THREE.IcosahedronGeometry(br, 1);
    roughenSurface(lobe, 0.18, 2.6, i * 7.1 + 5);
    lobe.scale(1.18, 0.92, 1.12);
    lobe.translate(bx, by, bz);
    shadeByHeight(lobe, 0.6, 1.05, by - br, br * 2);
    bushLobes.push(lobe);
  });
  const bushGeo = mergeGeometries(bushLobes, false);
  batcher.registerPrototype({
    id: "bush",
    parts: [{ geometry: bushGeo, material: oakCrownLitMat }],
  });

  // 9. Foothills / Coastal Rock Boulder: subdivided and weathered instead of a flat pebble.
  const rockGeo = new THREE.DodecahedronGeometry(0.65, 1);
  roughenSurface(rockGeo, 0.085, 1.7, 13.7);
  rockGeo.scale(1.25, 0.85, 1.05);
  rockGeo.translate(0, 0.42, 0);
  const rockMat = materialFor(0x78716c, { roughness: 0.92, family: "stone", seed: 51 });
  batcher.registerPrototype({
    id: "rock",
    parts: [{ geometry: rockGeo, material: rockMat }],
  });

  // 10. Park / Boardwalk / Plaza Bench: four seat slats, three back slats on a cast frame
  const benchWoodParts: THREE.BufferGeometry[] = [];
  for (let i = 0; i < 4; i++) {
    const slat = new THREE.BoxGeometry(1.62, 0.045, 0.105);
    slat.translate(0, 0.455, -0.205 + i * 0.14);
    benchWoodParts.push(slat);
  }
  for (let i = 0; i < 3; i++) {
    const slat = new THREE.BoxGeometry(1.62, 0.1, 0.042);
    slat.rotateX(-0.16);
    slat.translate(0, 0.62 + i * 0.13, -0.27 - i * 0.022);
    benchWoodParts.push(slat);
  }
  const benchSeatFront = new THREE.BoxGeometry(1.66, 0.06, 0.06);
  benchSeatFront.translate(0, 0.43, 0.27);
  benchWoodParts.push(benchSeatFront);
  const benchWood = mergeGeometries(benchWoodParts, false);

  const benchFrameParts: THREE.BufferGeometry[] = [];
  for (const sx of [-0.72, 0.72]) {
    const legFront = new THREE.BoxGeometry(0.05, 0.44, 0.06);
    legFront.translate(sx, 0.22, 0.22);
    const legRear = new THREE.BoxGeometry(0.05, 0.44, 0.06);
    legRear.translate(sx, 0.22, -0.22);
    const rail = new THREE.BoxGeometry(0.05, 0.05, 0.5);
    rail.translate(sx, 0.44, 0);
    const backPost = new THREE.BoxGeometry(0.05, 0.56, 0.05);
    backPost.rotateX(-0.16);
    backPost.translate(sx, 0.66, -0.3);
    const armRest = new THREE.BoxGeometry(0.05, 0.045, 0.46);
    armRest.translate(sx, 0.68, -0.02);
    const armPost = new THREE.BoxGeometry(0.045, 0.24, 0.045);
    armPost.translate(sx, 0.56, 0.2);
    benchFrameParts.push(legFront, legRear, rail, backPost, armRest, armPost);
  }
  const benchLegs = mergeGeometries(benchFrameParts, false);
  batcher.registerPrototype({
    id: "park_bench",
    colliderSize: [1.65, 0.95, 0.62],
    parts: [
      { geometry: benchWood, material: barkMat, preserveBaseColor: true },
      { geometry: benchLegs, material: darkPoleMat, preserveBaseColor: true },
    ],
  });

  // 11. Sidewalk Metal Trash Can: tapered fluted body, rim ring, domed lid with swing flap
  const canBody = new THREE.CylinderGeometry(0.29, 0.24, 0.86, 14);
  canBody.translate(0, 0.45, 0);
  const canRim = new THREE.CylinderGeometry(0.315, 0.315, 0.055, 14);
  canRim.translate(0, 0.9, 0);
  const canFoot = new THREE.CylinderGeometry(0.245, 0.265, 0.05, 14);
  canFoot.translate(0, 0.025, 0);
  const canLid = new THREE.SphereGeometry(0.305, 14, 6, 0, Math.PI * 2, 0, Math.PI * 0.42);
  canLid.scale(1, 0.62, 1);
  canLid.translate(0, 0.93, 0);
  const canFlutes: THREE.BufferGeometry[] = [];
  for (let i = 0; i < 10; i++) {
    const a = (i / 10) * Math.PI * 2;
    const flute = new THREE.BoxGeometry(0.022, 0.78, 0.022);
    flute.translate(Math.cos(a) * 0.283, 0.45, Math.sin(a) * 0.283);
    canFlutes.push(flute);
  }
  const canGeo = mergeGeometries([canBody, canRim, canFoot, ...canFlutes], false);
  const canLidGeo = mergeGeometries([canLid], false);
  batcher.registerPrototype({
    id: "trashcan",
    colliderSize: [0.58, 0.98, 0.58],
    parts: [
      { geometry: canGeo, material: darkPoleMat, preserveBaseColor: true },
      { geometry: canLidGeo, material: alumMat, preserveBaseColor: true },
    ],
  });

  // 12. Commercial / Alley Dumpster: ribbed body, hinged sloped lids, pocket bar, castors
  // Flat painted steel: the procedural "metal" texture tiles into wide stripes across a 1.6 m
  // face, which read as corrugated siding. The rib geometry carries the detail instead.
  const dumpMat = new THREE.MeshStandardMaterial({ color: 0x1c6b3a, roughness: 0.62, metalness: 0.18 });
  const dumpBodyParts: THREE.BufferGeometry[] = [];
  const dumpBody = new THREE.BoxGeometry(1.62, 1.12, 1.12);
  dumpBody.translate(0, 0.62, 0);
  dumpBodyParts.push(dumpBody);
  for (let i = 0; i < 4; i++) {
    const rib = new THREE.BoxGeometry(1.66, 0.06, 0.05);
    rib.translate(0, 0.22 + i * 0.29, i % 2 === 0 ? -0.56 : 0.56);
    dumpBodyParts.push(rib);
  }
  for (const sx of [-0.81, 0.81]) {
    const sideRib = new THREE.BoxGeometry(0.04, 1.0, 0.06);
    sideRib.translate(sx, 0.62, 0.34);
    const sideRibB = new THREE.BoxGeometry(0.04, 1.0, 0.06);
    sideRibB.translate(sx, 0.62, -0.34);
    dumpBodyParts.push(sideRib, sideRibB);
  }
  const dumpPocket = new THREE.BoxGeometry(0.5, 0.16, 0.12);
  dumpPocket.translate(0, 0.36, 0.58);
  const dumpKick = new THREE.BoxGeometry(1.62, 0.12, 1.12);
  dumpKick.translate(0, 0.1, 0);
  const dumpBodyGeo = mergeGeometries([...dumpBodyParts, dumpPocket, dumpKick], false);

  const dumpLidParts: THREE.BufferGeometry[] = [];
  for (const side of [-1, 1]) {
    const lid = new THREE.BoxGeometry(1.58, 0.055, 0.56);
    lid.rotateX(side * 0.13);
    lid.translate(0, 1.2, side * 0.28);
    dumpLidParts.push(lid);
    const lidLip = new THREE.BoxGeometry(1.58, 0.06, 0.05);
    lidLip.translate(0, 1.16, side * 0.55);
    dumpLidParts.push(lidLip);
  }
  const dumpLidGeo = mergeGeometries(dumpLidParts, false);

  const dumpWheelParts: THREE.BufferGeometry[] = [];
  for (const sx of [-0.62, 0.62]) {
    for (const sz of [-0.42, 0.42]) {
      const wheel = new THREE.CylinderGeometry(0.09, 0.09, 0.07, 10);
      wheel.rotateZ(Math.PI * 0.5);
      wheel.translate(sx, 0.09, sz);
      dumpWheelParts.push(wheel);
    }
  }
  const dumpWheelGeo = mergeGeometries(dumpWheelParts, false);

  batcher.registerPrototype({
    id: "dumpster",
    colliderSize: [1.65, 1.35, 1.15],
    parts: [
      { geometry: dumpBodyGeo, material: dumpMat, preserveBaseColor: true },
      { geometry: dumpLidGeo, material: darkPoleMat, preserveBaseColor: true },
      { geometry: dumpWheelGeo, material: tireMat, preserveBaseColor: true },
    ],
  });

  // 13. Side-Street Stop Sign: octagon with a white retro-reflective border ring
  const stopPost = new THREE.CylinderGeometry(0.045, 0.055, 2.2, 8);
  stopPost.translate(0, 1.1, 0);
  const stopPlate = new THREE.CylinderGeometry(0.385, 0.385, 0.03, 8);
  stopPlate.rotateX(Math.PI * 0.5);
  stopPlate.rotateZ(Math.PI / 8);
  stopPlate.translate(0, 2.16, 0.012);
  const stopBorder = new THREE.CylinderGeometry(0.385, 0.385, 0.022, 8);
  stopBorder.rotateX(Math.PI * 0.5);
  stopBorder.rotateZ(Math.PI / 8);
  stopBorder.translate(0, 2.16, -0.012);
  const stopWhite = new THREE.MeshStandardMaterial({ color: 0xf1f5f9, roughness: 0.45, metalness: 0.05 });
  batcher.registerPrototype({
    id: "stop_sign",
    colliderSize: [0.3, 2.4, 0.3],
    parts: [
      { geometry: stopPost, material: alumMat, preserveBaseColor: true },
      { geometry: stopPlate, material: hydrantRed, preserveBaseColor: true },
      { geometry: stopBorder, material: stopWhite, preserveBaseColor: true },
    ],
  });
}

export interface StreetlightPoint {
  x: number;
  y: number;
  z: number;
}

/**
 * Populates citywide street furniture, district-themed trees, traffic signals,
 * and hydrants into `PropBatcher` (all strictly off-carriageway).
 * Returns elevated lamp bulb positions for pooled real night streetlights.
 */
export function populateWestgateProps(
  batcher: PropBatcher,
  roads: RoadNetwork,
  terrainAt: TerrainHeightFn,
  teleports: readonly WestgateTeleportSpot[],
): StreetlightPoint[] {
  registerWestgatePropPrototypes(batcher);
  const rng = mulberry32(20261122);
  const streetlightPoints: StreetlightPoint[] = [];

  const missionSites = Object.values(OPEN_WORLD_MISSION_SITES);
  const isNearTeleport = (x: number, z: number, minDist = 8.5): boolean => {
    for (let i = 0; i < teleports.length; i++) {
      const tp = teleports[i];
      if ((x - tp.x) * (x - tp.x) + (z - tp.z) * (z - tp.z) < minDist * minDist) return true;
    }
    for (let i = 0; i < missionSites.length; i++) {
      const ms = missionSites[i];
      const r = ms.clearRadius + 2;
      if ((x - ms.x) * (x - ms.x) + (z - ms.z) * (z - ms.z) < r * r) return true;
    }
    return false;
  };

  // Track placed poles/trees on a coarse 5.5m grid so crossing roads don't double-place
  const occupied = new Set<string>();
  const tryReserve = (x: number, z: number): boolean => {
    const key = `${Math.round(x / 5.5)},${Math.round(z / 5.5)}`;
    if (occupied.has(key)) return false;
    occupied.add(key);
    return true;
  };

  // 1. Streetlights & District Trees along Arterial / Collector / Local curbs
  for (const seg of roads.getSegments()) {
    if (seg.spec.isBridge || seg.spec.tier === "freeway" || seg.spec.tier === "ramp") continue;
    const samples = seg.samples;
    if (samples.length < 4) continue;

    const halfW = seg.totalWidth * 0.5;
    let nextLampS = 18;
    let nextTreeS = 12;
    let lampSide = 1;

    for (let i = 1; i < samples.length - 1; i++) {
      const sp = samples[i];
      // Streetlights alternating/paired along road curbs (dense urban spacing)
      if (sp.s >= nextLampS) {
        nextLampS = sp.s + (seg.spec.tier === "arterial" ? 20 : seg.spec.tier === "collector" ? 24 : 26);
        for (const side of seg.spec.tier === "arterial" ? [-1, 1] : [lampSide]) {
          const lx = sp.x + sp.rx * (halfW + 0.85) * side;
          const lz = sp.z + sp.rz * (halfW + 0.85) * side;
          const gy = terrainAt(lx, lz);
          if (gy >= 2.0 && !isNearTeleport(lx, lz) && tryReserve(lx, lz)) {
            const inf = roads.getRoadInfluence(lx, lz, 14, true);
            if (!inf || inf.edgeDist >= 0.4) {
              const ry = Math.atan2(sp.rz * side, -sp.rx * side);
              batcher.addInstance("streetlight", { x: lx, y: gy, z: lz, ry });
              streetlightPoints.push({
                x: lx + Math.sin(ry) * 1.4,
                y: gy + 5.7,
                z: lz + Math.cos(ry) * 1.4,
              });
            }
          }
        }
        lampSide *= -1;
      }

      // Palms & Oaks behind sidewalk apron (dense boulevard canopy)
      if (sp.s >= nextTreeS) {
        nextTreeS = sp.s + (seg.spec.tier === "arterial" ? 13.5 : seg.spec.tier === "collector" ? 15 : 17);
        const treeSides = seg.spec.tier === "arterial" ? [-1, 1] : [rng() > 0.45 ? 1 : -1];
        for (const side of treeSides) {
          const tx = sp.x + sp.rx * (halfW + 3.4) * side;
          const tz = sp.z + sp.rz * (halfW + 3.4) * side;
          const gy = terrainAt(tx, tz);
          if (gy >= 2.1 && !isNearTeleport(tx, tz, 9.5) && tryReserve(tx, tz)) {
            const inf = roads.getRoadInfluence(tx, tz, 16, true);
            if (!inf || inf.edgeDist >= 2.0) {
              const dist = getDistrictAt(tx, tz).id;
              const usePalm =
                dist === "west_coast" || dist === "downtown" || dist === "south_airport" || (dist === "midtown" && rng() > 0.45);
              const usePine = dist === "foothills" && rng() < 0.55;
              const scale = 0.85 + rng() * 0.38;
              batcher.addInstance(usePalm ? "palm_tree" : usePine ? "pine_tree" : "oak_tree", {
                x: tx,
                y: gy,
                z: tz,
                ry: rng() * Math.PI * 2,
                scale,
                hueShift: (rng() - 0.5) * 0.08,
              });
            }
          }
        }
      }
    }
  }

  // 2. Signalized Intersection Traffic Lights (4-corner signal masts)
  for (const node of roads.getNodes()) {
    if (node.kind !== "signal") continue;
    for (const [ox, oz, ry] of [
      [11.5, 11.5, Math.PI * 0.75],
      [-11.5, -11.5, -Math.PI * 0.25],
      [11.5, -11.5, Math.PI * 0.25],
      [-11.5, 11.5, -Math.PI * 0.75],
    ] as const) {
      const sx = node.x + ox;
      const sz = node.z + oz;
      const gy = terrainAt(sx, sz);
      if (gy >= 2.0 && !isNearTeleport(sx, sz) && tryReserve(sx, sz)) {
        batcher.addInstance("traffic_light", { x: sx, y: gy, z: sz, ry });
      }
    }
  }

  // 3. Mirror Central Park, University Quad, Venice Canals, Foothills, Arena, Coast & Airport Groves
  const parkZones = [
    { cx: -115, cz: 395, rx: 56, rz: 52, count: 96, palmChance: 0.16, avoidCenterR: 26 },
    { cx: -165, cz: -362, rx: 44, rz: 34, count: 54, palmChance: 0.25, avoidCenterR: 15 },
    { cx: -220, cz: -790, rx: 280, rz: 110, count: 140, palmChance: 0.12, avoidCenterR: 0 },
    { cx: -640, cz: 220, rx: 88, rz: 88, count: 68, palmChance: 0.78, avoidCenterR: 18 },
    { cx: -415, cz: 615, rx: 70, rz: 55, count: 40, palmChance: 0.85, avoidCenterR: 38 },
    { cx: -700, cz: -20, rx: 32, rz: 240, count: 45, palmChance: 0.96, avoidCenterR: 0 },
    { cx: -125, cz: 880, rx: 65, rz: 32, count: 32, palmChance: 0.92, avoidCenterR: 0 },
  ];
  const isInsideMirrorParkStructure = (wx: number, wz: number): boolean => {
    // Exclude Mirror Pond + coping, Twin Tennis Courts + terrace, and Gazebo Pavilion
    if (wx >= -154 && wx <= -104 && wz >= 379 && wz <= 411) return true;
    if (wx >= -100 && wx <= -66 && wz >= 384 && wz <= 422) return true;
    if (wx >= -161 && wx <= -149 && wz >= 361 && wz <= 373) return true;
    return false;
  };
  for (const pz of parkZones) {
    for (let i = 0; i < pz.count; i++) {
      const ox = (rng() - 0.5) * 2 * pz.rx;
      const oz = (rng() - 0.5) * 2 * pz.rz;
      if (pz.avoidCenterR > 0 && Math.hypot(ox, oz) < pz.avoidCenterR) continue;
      const tx = pz.cx + ox;
      const tz = pz.cz + oz;
      if (isInsideMirrorParkStructure(tx, tz)) continue;
      const gy = terrainAt(tx, tz);
      if (gy < 2.2 || isNearTeleport(tx, tz, 10)) continue;
      const inf = roads.getRoadInfluence(tx, tz, 18, true);
      if (inf && inf.edgeDist < 3.5) continue;
      if (!tryReserve(tx, tz)) continue;
      const dist = getDistrictAt(tx, tz).id;
      const treeProto =
        rng() < pz.palmChance
          ? "palm_tree"
          : dist === "foothills" && rng() < 0.62
            ? "pine_tree"
            : "oak_tree";
      batcher.addInstance(treeProto, {
        x: tx,
        y: gy,
        z: tz,
        ry: rng() * Math.PI * 2,
        scale: 0.85 + rng() * 0.42,
        hueShift: (rng() - 0.5) * 0.08,
      });
    }
  }

  // 3b. Park & Foothills Shrubs / Rocks + Boardwalk & Park Benches
  for (const pz of parkZones) {
    const bushCount = Math.round(pz.count * 0.45);
    for (let i = 0; i < bushCount; i++) {
      const ox = (rng() - 0.5) * 2 * pz.rx;
      const oz = (rng() - 0.5) * 2 * pz.rz;
      if (pz.avoidCenterR > 0 && Math.hypot(ox, oz) < pz.avoidCenterR) continue;
      const bx = pz.cx + ox;
      const bz = pz.cz + oz;
      if (isInsideMirrorParkStructure(bx, bz)) continue;
      const gy = terrainAt(bx, bz);
      if (gy < 2.2 || isNearTeleport(bx, bz, 9)) continue;
      const inf = roads.getRoadInfluence(bx, bz, 14, true);
      if (inf && inf.edgeDist < 2.5) continue;
      if (!tryReserve(bx, bz)) continue;
      batcher.addInstance("bush", {
        x: bx,
        y: gy,
        z: bz,
        ry: rng() * Math.PI * 2,
        scale: 0.8 + rng() * 0.45,
        hueShift: (rng() - 0.5) * 0.07,
      });
    }
  }

  // Foothills & Gorge Boulders
  for (let i = 0; i < 64; i++) {
    const rx = -460 + rng() * 880;
    const rz = -980 + rng() * 340;
    const gy = terrainAt(rx, rz);
    if (gy < 8.0 || isNearTeleport(rx, rz, 12)) continue;
    const inf = roads.getRoadInfluence(rx, rz, 16, true);
    if (inf && inf.edgeDist < 4.0) continue;
    if (!tryReserve(rx, rz)) continue;
    batcher.addInstance("rock", {
      x: rx,
      y: gy,
      z: rz,
      ry: rng() * Math.PI * 2,
      scale: 0.85 + rng() * 0.75,
    });
  }

  // Scenic Park & Boardwalk Benches (Del Sol Boardwalk, Mirror Park, Venice Canals, University Quad)
  const benchSpots: Array<{ x: number; z: number; ry: number }> = [
    // Del Sol Boardwalk overlooking ocean
    ...[-140, -100, -60, -20, 20, 60, 100, 140].map((bz) => ({ x: -708, z: bz, ry: Math.PI * 0.5 })),
    // Mirror Central Park lakefront paths
    { x: -132, z: 378, ry: Math.PI * 0.25 },
    { x: -98, z: 378, ry: -Math.PI * 0.25 },
    { x: -132, z: 412, ry: Math.PI * 0.75 },
    { x: -98, z: 412, ry: -Math.PI * 0.75 },
    // University Quad
    { x: -152, z: -346, ry: Math.PI },
    { x: -178, z: -346, ry: Math.PI },
  ];
  for (const bs of benchSpots) {
    const gy = terrainAt(bs.x, bs.z);
    if (gy >= 2.0 && !isNearTeleport(bs.x, bs.z, 6) && tryReserve(bs.x, bs.z)) {
      batcher.addInstance("park_bench", { x: bs.x, y: gy, z: bs.z, ry: bs.ry });
    }
  }

  // 4. Sidewalk Fire Hydrants, Trash Cans, Stop Signs & Commercial Dumpsters along urban arterials & collectors
  for (const node of roads.getNodes()) {
    if (node.kind === "signal") continue;
    const sx = node.x + 8.5;
    const sz = node.z + 8.5;
    const gy = terrainAt(sx, sz);
    if (gy >= 2.0 && !isNearTeleport(sx, sz, 7) && tryReserve(sx, sz)) {
      const inf = roads.getRoadInfluence(sx, sz, 12, true);
      if (!inf || inf.edgeDist >= 0.7) {
        batcher.addInstance("stop_sign", { x: sx, y: gy, z: sz, ry: 0 });
      }
    }
  }

  for (const seg of roads.getSegments()) {
    if (seg.spec.isBridge || (seg.spec.tier !== "arterial" && seg.spec.tier !== "collector")) continue;
    for (let i = 2; i < seg.samples.length - 2; i += 5) {
      const sp = seg.samples[i];
      const dist = getDistrictAt(sp.x, sp.z).id;
      if (dist !== "downtown" && dist !== "midtown" && dist !== "old_quarter" && dist !== "west_coast" && dist !== "east_port") continue;
      const hx = sp.x + sp.rx * (seg.totalWidth * 0.5 + 1.15);
      const hz = sp.z + sp.rz * (seg.totalWidth * 0.5 + 1.15);
      const gy = terrainAt(hx, hz);
      if (gy >= 2.2 && !isNearTeleport(hx, hz, 8) && tryReserve(hx, hz)) {
        const inf = roads.getRoadInfluence(hx, hz, 14, true);
        if (!inf || inf.edgeDist >= 0.7) {
          batcher.addInstance(i % 10 === 2 ? "hydrant" : "trashcan", { x: hx, y: gy, z: hz });
        }
      }
      if ((dist === "east_port" || dist === "midtown" || dist === "downtown") && i % 15 === 7) {
        const dx = sp.x - sp.rx * (seg.totalWidth * 0.5 + 4.8);
        const dz = sp.z - sp.rz * (seg.totalWidth * 0.5 + 4.8);
        const dgy = terrainAt(dx, dz);
        if (dgy >= 2.2 && !isNearTeleport(dx, dz, 10) && tryReserve(dx, dz)) {
          const dinf = roads.getRoadInfluence(dx, dz, 14, true);
          if (!dinf || dinf.edgeDist >= 2.6) {
            batcher.addInstance("dumpster", { x: dx, y: dgy, z: dz, ry: Math.atan2(sp.rz, -sp.rx) });
          }
        }
      }
    }
  }
  return streetlightPoints;
}

/**
 * Upgrades built instanced city trees & street furniture in-place to high-detail
 * self-contained Quaternius GLBs in the browser while preserving GPU instancing.
 */
export function upgradeWestgatePropsWithGlbs(batcher: PropBatcher): void {
  if (typeof window === "undefined" || typeof fetch !== "function") return;
  if (westgateEngine.activeProfile.id === "safe") return;

  // No GLB swaps: every candidate regressed.
  //
  //  * Trees (tree_palm/tree_oak/tree_pine/bush/rock) are single-lobe lollipops with ~6 fronds
  //    and metallicFactor 0.4, so they read as toony plastic and catch white specular highlights.
  //    The procedural builds carry 18 fronds, a bark texture, boughs and per-instance hue.
  //  * The furniture GLBs (park_bench/trashcan_metal/dumpster_bin/sign_stop) are meshopt +
  //    KHR_mesh_quantization exports. Their positions arrive normalized into 0..1 while the
  //    dequantization scale lives on the node, so after fitGlbToDimension every vertex collapses
  //    onto the origin and the prop silently disappears from the street. Verified with
  //    test/prop-probe.html?glb=1: the fitted bench measures 0.00 m wide.
  const specs: Array<{ proto: string; file: string; axis: "y" | "z" | "max"; meters: number }> = [];

  for (const sp of specs) {
    void loadInstancedPartsFromGlb(sp.file, sp.axis, sp.meters, 0).then((parts) => {
      if (!parts) return;
      westgateEngine.jobs.enqueue({
        key: `prop_upgrade:${sp.proto}`,
        priority: 2,
        label: `upgrade_${sp.proto}`,
        run: () => batcher.upgradePrototypeMeshes(sp.proto, parts),
      });
    });
  }
}
