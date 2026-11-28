import * as THREE from "three";
import { materialFor } from "../kit/surface";
import type { CityChunk } from "./ChunkStreamer";
import type { RoadNetwork } from "./RoadNetwork";
import type { WorldHeightSystem } from "./HeightSystem";
import {
  CityChunkDispatcher,
  addDetailedHouse,
  addFacadeRelief,
  addHiddenColliderBox,
  addLodBox,
  addPavedPlazaApron,
  addRooftopDetails,
  addSolidBox,
  addStorefrontBay,
  addVisualBox,
  isFootprintClearOfRoads,
  registerNightGlowMaterial,
  type FacadeStyle,
} from "./CityBuildingKit";
import { buildGrammarFacadeShell } from "./FacadeGrammar";
import { buildPlayerSafehouse, SAFEHOUSE_ORIGIN } from "./SafehouseResidence";
import { attachGlbToGroup } from "./PropModels";

interface HouseSpec {
  id: string;
  x: number;
  z: number;
  w: number;
  d: number;
  h: number;
  wallColor: number;
  roofColor: number;
  yaw: number;
}

const SUBURBAN_HOMES: HouseSpec[] = [
  { id: "oq_home_3", x: -395, z: 345, w: 12, d: 11, h: 4.6, wallColor: 0xc9d6cf, roofColor: 0x5c3a2e, yaw: -0.75 },
  { id: "oq_home_4", x: -435, z: 425, w: 13, d: 10, h: 5.2, wallColor: 0xead8c0, roofColor: 0x7c3e2c, yaw: -1.1 },
  { id: "oq_home_5", x: -355, z: 465, w: 12, d: 10, h: 4.8, wallColor: 0xd6cfc2, roofColor: 0x3f4c59, yaw: 1.9 },
  { id: "oq_home_6", x: -438, z: 535, w: 14, d: 11, h: 5.2, wallColor: 0xe5d3b3, roofColor: 0x6d3b2c, yaw: 0.7 },
  { id: "oq_home_7", x: -378, z: 575, w: 13, d: 10, h: 4.9, wallColor: 0xc8d2d9, roofColor: 0x454e57, yaw: 0.3 },
  { id: "oq_home_8", x: -275, z: 598, w: 13, d: 11, h: 5.0, wallColor: 0xecdcc7, roofColor: 0x754130, yaw: -0.4 },
  { id: "oq_home_9", x: -265, z: 510, w: 12, d: 10, h: 4.8, wallColor: 0xdfd3c3, roofColor: 0x52463d, yaw: 2.3 },
  { id: "oq_home_10", x: -195, z: 345, w: 12, d: 10, h: 5.0, wallColor: 0xd7c7b2, roofColor: 0x65382a, yaw: 0.2 },
  { id: "oq_home_11", x: -195, z: 515, w: 13, d: 10, h: 4.8, wallColor: 0xe4d9c6, roofColor: 0x47525e, yaw: -0.2 },
  { id: "oq_home_12", x: -125, z: 545, w: 14, d: 11, h: 5.2, wallColor: 0xd2dad3, roofColor: 0x693b2d, yaw: 0.1 },
];

function addGableRoof(
  parent: THREE.Object3D,
  x: number,
  yBase: number,
  z: number,
  w: number,
  d: number,
  ridgeH: number,
  mat: THREE.Material,
  yaw: number,
): void {
  // Pyramid/hip roof approximated with rotated 4-sided cone stretched to footprint
  const cone = new THREE.Mesh(new THREE.ConeGeometry(Math.SQRT1_2, ridgeH, 4), mat);
  cone.scale.set(w + 1.0, 1, d + 1.0);
  cone.rotation.y = Math.PI * 0.25 + yaw;
  cone.position.set(x, yBase + ridgeH * 0.5, z);
  cone.castShadow = true;
  cone.receiveShadow = true;
  parent.add(cone);
}

function buildSuburbanHouse(chunk: CityChunk, spec: HouseSpec, groundY: number): void {
  const wallMat = materialFor(spec.wallColor, { roughness: 0.86, metalness: 0.02, family: "plaster", seed: 511, repeat: 2 });
  const roofMat = materialFor(spec.roofColor, { roughness: 0.76, metalness: 0.06, family: "roof-tile", seed: 512, repeat: 3 });
  const lawnMat = materialFor(0x4a783d, { roughness: 0.94, family: "grass", seed: 513, repeat: 4 });

  addDetailedHouse(chunk, {
    x: spec.x,
    yBase: groundY,
    z: spec.z,
    w: spec.w,
    d: spec.d,
    h: spec.h,
    wallMat,
    roofMat,
    lawnMat,
    yaw: spec.yaw,
    seed: Math.round(Math.abs(spec.x)),
    district: "old_quarter",
  });

  addLodBox(chunk, spec.x, groundY, spec.z, spec.w, spec.h + 2.2, spec.d, spec.wallColor, spec.yaw);
}

/** Mirror Central Park: Reflection Pond, Pedestrian Bridge, Gazebo & Tennis Courts (`x=-115, z=395`) */
function buildMirrorCentralPark(chunk: CityChunk, terrainAt: (wx: number, wz: number) => number): void {
  const x = -115;
  const z = 395;
  const pathMat = materialFor(0xc2b8a3, { roughness: 0.88, family: "stone", seed: 522, repeat: 12 });
  const pondMat = new THREE.MeshStandardMaterial({
    color: 0x165e78,
    roughness: 0.06,
    metalness: 0.22,
    emissive: 0x082636,
    emissiveIntensity: 0.18,
  });
  const woodMat = materialFor(0x7c5338, { roughness: 0.82, family: "wood", seed: 523, repeat: 3 });
  const stoneMat = materialFor(0xd6d3cd, { roughness: 0.8, family: "stone", seed: 524, repeat: 4 });
  const courtMat = materialFor(0x25634b, { roughness: 0.84, family: "concrete", seed: 525, repeat: 6 });
  const courtInnerMat = materialFor(0x1e4e79, { roughness: 0.82, family: "concrete", seed: 527, repeat: 6 });
  const lineMat = new THREE.MeshStandardMaterial({ color: 0xf8fafc, roughness: 0.65 });
  const netMeshMat = materialFor(0x1f242b, { roughness: 0.78, metalness: 0.25, family: "metal", seed: 528 });
  const darkMetal = materialFor(0x262c34, { roughness: 0.45, metalness: 0.75, family: "metal", seed: 526 });

  const sampleMaxMin = (cx: number, cz: number, hw: number, hd: number): { minY: number; maxY: number } => {
    let minY = Infinity;
    let maxY = -Infinity;
    for (const dx of [-hw, 0, hw]) {
      for (const dz of [-hd, 0, hd]) {
        const h = terrainAt(cx + dx, cz + dz);
        if (h < minY) minY = h;
        if (h > maxY) maxY = h;
      }
    }
    return { minY, maxY };
  };

  // 1. Limestone Reflecting Pond + Raised Coping Rim + Footbridge (`px = -129, pz = 395`)
  const px = x - 14;
  const pz = z;
  const pondBounds = sampleMaxMin(px, pz, 23, 14);
  const pondFloorY = pondBounds.maxY + 0.06;
  const pondBaseH = Math.max(0.8, pondFloorY - pondBounds.minY + 0.65);
  // Solid walkable limestone basin bed (top = pondFloorY)
  addSolidBox(chunk, px, pondFloorY - pondBaseH, pz, 46, pondBaseH, 28, stoneMat, 0, "concrete", false, true);
  // Carved limestone coping rim walls (0.30m tall around perimeter -> shallow 0.22m reflecting water inside)
  addSolidBox(chunk, px, pondFloorY, pz - 13.55, 46, 0.30, 0.9, stoneMat, 0, "concrete");
  addSolidBox(chunk, px, pondFloorY, pz + 13.55, 46, 0.30, 0.9, stoneMat, 0, "concrete");
  addSolidBox(chunk, px - 22.55, pondFloorY, pz, 0.9, 0.30, 26.2, stoneMat, 0, "concrete");
  addSolidBox(chunk, px + 22.55, pondFloorY, pz, 0.9, 0.30, 26.2, stoneMat, 0, "concrete");
  // Reflecting water sheet (top = pondFloorY + 0.22)
  addVisualBox(chunk.nearGroup, px, pondFloorY + 0.20, pz, 44.2, 0.04, 26.2, pondMat, 0, false, true);

  // Central fountain stone pedestal + 2-tier basin & finial
  addSolidBox(chunk, px, pondFloorY, pz, 3.2, 1.45, 3.2, stoneMat, 0, "concrete");
  const fTier = new THREE.Mesh(new THREE.CylinderGeometry(2.4, 2.0, 0.35, 14), stoneMat);
  fTier.position.set(px, pondFloorY + 1.62, pz);
  chunk.nearGroup.add(fTier);
  addVisualBox(chunk.nearGroup, px, pondFloorY + 2.25, pz, 0.65, 1.1, 0.65, stoneMat, 0);

  // Wooden footbridge spanning pond east-center (`bx = x + 1`) with solid approach steps & side handrails
  const bridgeDeckY = pondFloorY + 0.56;
  addSolidBox(chunk, x + 1, pondFloorY + 0.22, pz, 4.5, 0.34, 28.4, woodMat, 0, "wood");
  for (const sgn of [-1, 1]) {
    const endZ = pz + sgn * 15.1;
    const bankY = terrainAt(x + 1, endZ);
    const stepMidY = 0.5 * (bankY + bridgeDeckY);
    addSolidBox(chunk, x + 1, Math.min(bankY, stepMidY) - 0.35, pz + sgn * 14.9, 4.5, Math.max(0.38, stepMidY - Math.min(bankY, stepMidY) + 0.35), 1.6, stoneMat, 0, "concrete");
  }
  for (const railX of [x - 1.05, x + 3.05]) {
    addSolidBox(chunk, railX, bridgeDeckY + 0.88, pz, 0.14, 0.12, 28.2, woodMat, 0, "wood");
    for (let rz = pz - 13; rz <= pz + 13; rz += 6.5) {
      addVisualBox(chunk.nearGroup, railX, bridgeDeckY + 0.44, rz, 0.14, 0.88, 0.14, woodMat, 0);
    }
  }

  // 2. Terrain-conforming Park Promenade Paths, Bollard Lanterns & Benches
  const parkLampGlow = registerNightGlowMaterial(
    new THREE.MeshStandardMaterial({
      color: 0xffedd5,
      emissive: 0xfbbf24,
      emissiveIntensity: 0.25,
      roughness: 0.25,
    }),
    0.25,
    3.2,
  );
  for (let segX = x - 42; segX <= x + 42; segX += 12) {
    for (const pathZ of [z - 28, z + 28]) {
      const py = terrainAt(segX, pathZ);
      addSolidBox(chunk, segX, py - 0.22, pathZ, 12.2, 0.30, 4.4, pathMat, 0, "concrete", false, true);
    }
  }
  for (const lx of [x - 36, x - 18, x, x + 18, x + 36]) {
    for (const lz of [z - 25.2, z + 25.2]) {
      const ly = terrainAt(lx, lz);
      addVisualBox(chunk.nearGroup, lx, ly + 0.45, lz, 0.26, 0.90, 0.26, darkMetal, 0);
      addVisualBox(chunk.nearGroup, lx, ly + 0.98, lz, 0.24, 0.22, 0.24, parkLampGlow, 0);
    }
  }
  for (const bx of [x - 28, x - 14, x + 15]) {
    const bz = z - 17.5;
    const by = terrainAt(bx, bz);
    addSolidBox(chunk, bx, by + 0.38, bz, 2.0, 0.12, 0.56, woodMat, 0, "wood");
    addVisualBox(chunk.nearGroup, bx, by + 0.66, bz - 0.24, 2.0, 0.40, 0.08, woodMat, 0);
    addVisualBox(chunk.nearGroup, bx - 0.8, by + 0.18, bz, 0.10, 0.36, 0.48, darkMetal, 0);
    addVisualBox(chunk.nearGroup, bx + 0.8, by + 0.18, bz, 0.10, 0.36, 0.48, darkMetal, 0);
  }

  // 3. Classical Park Gazebo Pavilion (`gx = -155, gz = 367`) with terrain-anchored stone plinth
  const gx = x - 40;
  const gz = z - 28;
  const gazBounds = sampleMaxMin(gx, gz, 4.8, 4.8);
  const gazTopY = gazBounds.maxY + 0.42;
  const gazFoundH = Math.max(0.65, gazTopY - gazBounds.minY + 0.55);
  addSolidBox(chunk, gx, gazTopY - gazFoundH, gz, 9.2, gazFoundH, 9.2, stoneMat, 0, "concrete");
  for (const pxOff of [-3.6, 3.6]) {
    for (const pzOff of [-3.6, 3.6]) {
      addSolidBox(chunk, gx + pxOff, gazTopY, gz + pzOff, 0.5, 3.6, 0.5, stoneMat, 0, "concrete");
    }
  }
  addGableRoof(chunk.nearGroup, gx, gazTopY + 3.6, gz, 9.5, 9.5, 2.8, woodMat, 0);
  addVisualBox(chunk.nearGroup, gx, gazTopY + 6.7, gz, 0.55, 0.85, 0.55, darkMetal, 0);

  // 4. Terraced Championship Tennis Court (`tx = -83, tz = 403`) — 100% proud of sloped hillside grass!
  const tx = x + 32;
  const tz = z + 8;
  const courtBounds = sampleMaxMin(tx, tz, 14.5, 17.5);
  const courtTopY = courtBounds.maxY + 0.28;
  const terraceH = Math.max(0.85, courtTopY - 0.16 - courtBounds.minY + 0.75);
  // Retaining stone foundation terrace + emerald outer hardcourt + US-Open blue inner playing surface
  addSolidBox(chunk, tx, courtTopY - 0.16 - terraceH, tz, 29.2, terraceH, 35.2, stoneMat, 0, "concrete");
  addSolidBox(chunk, tx, courtTopY - 0.16, tz, 28.4, 0.16, 34.4, courtMat, 0, "concrete", false, true);
  addVisualBox(chunk.nearGroup, tx, courtTopY + 0.008, tz, 11.2, 0.016, 23.8, courtInnerMat, 0, false, true);
  // West-side stone entry steps from park lawn onto the court terrace
  const westGroundY = terrainAt(tx - 15.2, tz - 6.0);
  const stepRise = Math.max(0.18, (courtTopY - westGroundY) * 0.5);
  addSolidBox(chunk, tx - 14.9, courtTopY - stepRise, tz - 6.0, 1.4, stepRise + 0.35, 3.4, stoneMat, 0, "concrete");
  addSolidBox(chunk, tx - 15.9, courtTopY - stepRise * 2.0, tz - 6.0, 1.2, stepRise + 0.35, 3.4, stoneMat, 0, "concrete");

  // Regulation white court markings (baselines, doubles/singles sidelines, service lines & center service line)
  const lineY = courtTopY + 0.022;
  for (const bz of [tz - 11.9, tz + 11.9]) {
    addVisualBox(chunk.nearGroup, tx, lineY, bz, 11.0, 0.015, 0.12, lineMat, 0, false, false);
  }
  for (const sz of [tz - 6.4, tz + 6.4]) {
    addVisualBox(chunk.nearGroup, tx, lineY, sz, 8.24, 0.015, 0.10, lineMat, 0, false, false);
  }
  for (const sx of [tx - 5.48, tx + 5.48, tx - 4.11, tx + 4.11]) {
    addVisualBox(chunk.nearGroup, sx, lineY, tz, 0.10, 0.015, 23.8, lineMat, 0, false, false);
  }
  addVisualBox(chunk.nearGroup, tx, lineY, tz, 0.10, 0.015, 12.8, lineMat, 0, false, false);

  // Authentic Woven Tennis Net (dark steel net posts + white top headland tape + open-weave horizontal cords)
  addSolidBox(chunk, tx - 6.4, courtTopY, tz, 0.14, 1.07, 0.14, darkMetal, 0, "metal");
  addSolidBox(chunk, tx + 6.4, courtTopY, tz, 0.14, 1.07, 0.14, darkMetal, 0, "metal");
  addSolidBox(chunk, tx, courtTopY + 0.92, tz, 12.8, 0.08, 0.05, lineMat, 0, "metal"); // Crisp white net tape
  addVisualBox(chunk.nearGroup, tx, courtTopY + 0.48, tz, 0.07, 0.92, 0.06, lineMat, 0); // White center strap
  for (let ny = 0.16; ny <= 0.84; ny += 0.17) {
    addVisualBox(chunk.nearGroup, tx, courtTopY + ny, tz, 12.6, 0.035, 0.03, netMeshMat, 0);
  }
  for (let nx = tx - 5.6; nx <= tx + 5.6; nx += 0.8) {
    addVisualBox(chunk.nearGroup, nx, courtTopY + 0.48, tz, 0.025, 0.86, 0.025, netMeshMat, 0);
  }

  // Stepped Steel Umpire Chair (4 slender legs, ladder rungs, elevated seat & backrest — no solid black cube!)
  const ux = tx - 7.3;
  for (const lxOff of [-0.34, 0.34]) {
    for (const lzOff of [-0.36, 0.36]) {
      addVisualBox(chunk.nearGroup, ux + lxOff, courtTopY + 0.92, tz + lzOff, 0.07, 1.84, 0.07, darkMetal, 0);
    }
  }
  for (let ry = 0.42; ry <= 1.50; ry += 0.36) {
    addVisualBox(chunk.nearGroup, ux - 0.34, courtTopY + ry, tz, 0.06, 0.05, 0.68, darkMetal, 0);
  }
  addSolidBox(chunk, ux, courtTopY + 1.78, tz, 0.78, 0.09, 0.76, woodMat, 0, "wood");
  addVisualBox(chunk.nearGroup, ux - 0.34, courtTopY + 2.12, tz, 0.08, 0.56, 0.74, woodMat, 0);

  // Full Perimeter Court Enclosure Fencing (posts + continuous top, middle, and bottom rails + west entry gate gap)
  for (const fx of [tx - 13.8, tx + 13.8]) {
    for (let fz = tz - 16.8; fz <= tz + 16.8; fz += 5.6) {
      addSolidBox(chunk, fx, courtTopY, fz, 0.12, 3.0, 0.12, darkMetal, 0, "metal");
    }
    if (fx > tx) {
      for (const railY of [0.15, 1.45, 2.92]) {
        addVisualBox(chunk.nearGroup, fx, courtTopY + railY, tz, 0.07, 0.07, 33.6, darkMetal, 0);
      }
    } else {
      // West fence leaves a clean 3.4m gate opening at `tz - 6.0` aligned with the entry steps
      for (const railY of [0.15, 1.45, 2.92]) {
        addVisualBox(chunk.nearGroup, fx, courtTopY + railY, tz - 12.3, 0.07, 0.07, 9.0, darkMetal, 0);
        addVisualBox(chunk.nearGroup, fx, courtTopY + railY, tz + 4.3, 0.07, 0.07, 25.0, darkMetal, 0);
      }
    }
  }
  for (const fz of [tz - 16.8, tz + 16.8]) {
    for (let fx = tx - 8.2; fx <= tx + 8.2; fx += 5.5) {
      addSolidBox(chunk, fx, courtTopY, fz, 0.12, 3.0, 0.12, darkMetal, 0, "metal");
    }
    for (const railY of [0.15, 1.45, 2.92]) {
      addVisualBox(chunk.nearGroup, tx, courtTopY + railY, fz, 27.6, 0.07, 0.07, darkMetal, 0);
    }
  }

  addLodBox(chunk, gx, gazTopY - 0.4, gz, 9, 6.5, 9, 0x8b7355);
}

/** Old Quarter Historic Brick Townhouses & Corner Bistro (`x=-360, z=180`) */
function buildOldQuarterTownhouses(chunk: CityChunk, groundY: number): void {
  const x = -360;
  const z = 180;
  const roofDark = materialFor(0x3b4048, { roughness: 0.76, family: "roof-tile", seed: 530 });
  const awningGreen = materialFor(0x166534, { roughness: 0.78, family: "fabric", seed: 531 });
  const awningRed = materialFor(0x991b1b, { roughness: 0.78, family: "fabric", seed: 532 });

  const specs: Array<{ dx: number; w: number; h: number; d: number; style: FacadeStyle; lod: number; awning: THREE.Material; tower: boolean }> = [
    { dx: -26, w: 12, h: 10.5, d: 14, style: "brick_red", lod: 0x824438, awning: awningGreen, tower: true },
    { dx: -13, w: 12, h: 12.0, d: 14, style: "brick_tan", lod: 0x968166, awning: awningRed, tower: false },
    { dx: 0, w: 12, h: 10.5, d: 14, style: "stucco_warm", lod: 0xc2aa8a, awning: awningRed, tower: false },
    { dx: 13, w: 12, h: 11.5, d: 14, style: "brick_red", lod: 0x824438, awning: awningGreen, tower: true },
    { dx: 26, w: 12, h: 9.8, d: 14, style: "brick_tan", lod: 0x968166, awning: awningGreen, tower: false },
  ];

  addPavedPlazaApron(chunk.nearGroup, x, groundY, z, 64, 15, 0);
  for (const s of specs) {
    addHiddenColliderBox(chunk, x + s.dx, groundY, z, s.w, s.h, s.d, 0, "concrete");
    buildGrammarFacadeShell(chunk.nearGroup, {
      x: x + s.dx,
      yBase: groundY,
      z,
      w: s.w,
      h: s.h,
      d: s.d,
      style: s.style,
      kindOverride: "grid",
      storefront: true,
      maxFloors: 3,
      maxBays: 4,
    });
    addSolidBox(chunk, x + s.dx, groundY + s.h, z, s.w + 0.6, 0.7, s.d + 0.6, roofDark, 0, "concrete");
    addFacadeRelief(chunk.nearGroup, x + s.dx, groundY, z, s.w, s.h, s.d, 0, { balconies: true });
    addStorefrontBay(chunk.nearGroup, x + s.dx, groundY, z, s.w, s.d, 0, s.awning);
    addRooftopDetails(chunk.nearGroup, x + s.dx, groundY + s.h + 0.7, z, s.w, s.d, 0, { waterTower: s.tower });
    addLodBox(chunk, x + s.dx, groundY, z, s.w, s.h + 0.8, s.d, s.lod);
  }
}

/** Neighborhood Elementary School & Playground (`x=-268, z=415`) */
function buildNeighborhoodSchool(chunk: CityChunk, groundY: number): void {
  const x = -268;
  const z = 415;
  const roofMat = materialFor(0x9e3b24, { roughness: 0.76, family: "roof-tile", seed: 533 });
  const barkMat = new THREE.MeshStandardMaterial({ color: 0x855e3c, roughness: 0.94 });
  const playRed = new THREE.MeshStandardMaterial({ color: 0xef4444, roughness: 0.45 });
  const playBlue = new THREE.MeshStandardMaterial({ color: 0x3b82f6, roughness: 0.45 });
  const playYellow = new THREE.MeshStandardMaterial({ color: 0xfacc15, roughness: 0.45 });

  // Single-story school + 3D brick grammar + peaked roof + front awning
  addHiddenColliderBox(chunk, x, groundY, z - 8, 28, 6.2, 16, 0, "concrete");
  buildGrammarFacadeShell(chunk.nearGroup, {
    x,
    yBase: groundY,
    z: z - 8,
    w: 28,
    h: 6.2,
    d: 16,
    style: "brick_tan",
    kindOverride: "grid",
    storefront: false,
    maxFloors: 2,
    maxBays: 7,
  });
  addGableRoof(chunk.nearGroup, x, groundY + 6.2, z - 8, 28, 16, 3.2, roofMat, 0);
  addStorefrontBay(chunk.nearGroup, x, groundY, z - 8, 28, 16, 0, roofMat);

  // Playground mulch pad + jungle gym structures + Swing Set & Basketball Half-Court
  addSolidBox(chunk, x, groundY - 0.1, z + 14, 24, 0.22, 18, barkMat, 0, "dirt", false, true);
  addSolidBox(chunk, x - 5, groundY, z + 14, 3.5, 2.8, 3.5, playRed, 0, "metal");
  addSolidBox(chunk, x + 2, groundY, z + 14, 3.5, 2.8, 3.5, playBlue, 0, "metal");
  addSolidBox(chunk, x - 1.5, groundY + 1.8, z + 14, 7.5, 0.4, 1.4, playYellow, 0, "metal");
  // Basketball hoop & backboard on east playground edge
  addSolidBox(chunk, x + 9.5, groundY, z + 14, 0.26, 3.6, 0.26, playBlue, 0, "metal");
  addVisualBox(chunk.nearGroup, x + 9.2, groundY + 3.4, z + 14, 0.14, 1.2, 1.8, new THREE.MeshStandardMaterial({ color: 0xf8fafc }), 0);

  addLodBox(chunk, x, groundY, z - 8, 28, 9, 16, 0x998468);
}

/** Community Library & Gas Station (`x=-385, z=255` & `x=-18, z=305`) */
function buildSuburbServices(chunk: CityChunk, groundY: number, mode: "library" | "gas"): void {
  if (mode === "library") {
    const x = -18;
    const z = 305;
    const roof = materialFor(0x334155, { roughness: 0.72, family: "roof-tile", seed: 534 });
    const colMat = materialFor(0xe7e1d4, { roughness: 0.76, family: "stone", seed: 535 });
    addPavedPlazaApron(chunk.nearGroup, x, groundY, z, 32, 24, 0);
    addHiddenColliderBox(chunk, x, groundY, z, 26, 8.5, 18, 0, "concrete");
    buildGrammarFacadeShell(chunk.nearGroup, {
      x,
      yBase: groundY,
      z,
      w: 26,
      h: 8.5,
      d: 18,
      style: "limestone",
      kindOverride: "classical",
      storefront: false,
      maxFloors: 2,
      maxBays: 7,
    });
    addGableRoof(chunk.nearGroup, x, groundY + 8.5, z, 26, 18, 3.4, roof, 0);
    // Classical 4-column front portico + entry stairs
    for (const cx of [-6, -2, 2, 6]) {
      const col = new THREE.Mesh(new THREE.CylinderGeometry(0.36, 0.44, 7.4, 12), colMat);
      col.position.set(x + cx, groundY + 3.7, z + 10.6);
      col.castShadow = true;
      chunk.nearGroup.add(col);
    }
    addVisualBox(chunk.nearGroup, x, groundY + 7.6, z + 10.2, 15, 0.9, 2.8, colMat, 0);
    addVisualBox(chunk.nearGroup, x, groundY + 0.2, z + 10.8, 12, 0.38, 2.2, colMat, 0);
    addLodBox(chunk, x, groundY, z, 26, 11, 18, 0xb5ab98);
  } else {
    const x = -385;
    const z = 255;
    const padMat = materialFor(0x3b4046, { roughness: 0.88, family: "asphalt", seed: 536 });
    const canopyMat = materialFor(0xf8fafc, { roughness: 0.5, metalness: 0.15, family: "metal", seed: 537 });
    const stripeMat = registerNightGlowMaterial(
      new THREE.MeshStandardMaterial({
        color: 0x0ea5e9,
        emissive: 0x0284c7,
        emissiveIntensity: 0.35,
        roughness: 0.35,
      }),
      0.35,
      2.8,
    );
    const pumpMat = materialFor(0xdc2626, { roughness: 0.45, family: "metal", seed: 538 });

    addSolidBox(chunk, x, groundY - 0.1, z, 32, 0.24, 24, padMat, 0, "concrete", false, true);
    addHiddenColliderBox(chunk, x - 8, groundY, z - 6, 14, 4.8, 9, 0, "concrete");
    buildGrammarFacadeShell(chunk.nearGroup, {
      x: x - 8,
      yBase: groundY,
      z: z - 6,
      w: 14,
      h: 4.8,
      d: 9,
      style: "concrete_mod",
      kindOverride: "louver",
      storefront: true,
      maxFloors: 1,
      maxBays: 4,
    });
    addStorefrontBay(chunk.nearGroup, x - 8, groundY, z - 6, 14, 9, 0, stripeMat);
    // Fuel canopy, lit price totem sign & protective yellow bollards
    addSolidBox(chunk, x + 6, groundY + 4.4, z + 3, 14, 0.6, 10, canopyMat, 0, "metal");
    addVisualBox(chunk.nearGroup, x + 6, groundY + 4.5, z + 8.1, 14.2, 0.4, 0.2, stripeMat, 0);
    addVisualBox(chunk.nearGroup, x + 6, groundY + 4.32, z + 3, 10.5, 0.1, 0.6, canopyMat, 0);
    addSolidBox(chunk, x - 14, groundY, z + 9, 1.4, 6.2, 0.6, canopyMat, 0, "metal");
    addVisualBox(chunk.nearGroup, x - 14, groundY + 4.2, z + 9, 1.5, 2.2, 0.72, stripeMat, 0);
    const guardBollard = new THREE.MeshStandardMaterial({ color: 0xfacc15, roughness: 0.45 });
    for (const px of [x + 2, x + 10]) {
      addSolidBox(chunk, px, groundY, z + 3, 0.6, 4.4, 0.6, canopyMat, 0, "metal");
      addSolidBox(chunk, px + 2, groundY, z + 3, 0.9, 1.5, 0.8, pumpMat, 0, "metal");
      addVisualBox(chunk.nearGroup, px + 2, groundY + 0.1, z + 4.1, 0.18, 0.9, 0.18, guardBollard, 0);
      addVisualBox(chunk.nearGroup, px + 2, groundY + 0.1, z + 1.9, 0.18, 0.9, 0.18, guardBollard, 0);
    }
    attachGlbToGroup(chunk.nearGroup, "gas_can.glb", x + 1, groundY + 0.14, z + 3.8, { axis: "y", targetMeters: 0.72, yaw: 0.4 });
    attachGlbToGroup(chunk.nearGroup, "trash_bin.glb", x - 1.5, groundY + 0.14, z - 1.2, { axis: "y", targetMeters: 0.95 });
    attachGlbToGroup(chunk.nearGroup, "traffic_cone.glb", x + 13.4, groundY + 0.14, z + 7.2, { axis: "y", targetMeters: 0.65 });
    addLodBox(chunk, x, groundY, z, 28, 5.5, 20, 0xd1d5db);
  }
}

/**
 * Registers Phase 4 Old Quarter, Residential Suburbs & Central Park onto the chunk dispatcher.
 */
export function registerOldQuarterDistrict(
  dispatcher: CityChunkDispatcher,
  roads: RoadNetwork,
  heightSystem?: WorldHeightSystem,
  worldMin = -1200,
  chunkSize = 160,
): void {
  // 0. Player's Personal Safehouse Residence + 2-Car Garage + Pool Patio
  dispatcher.registerAtPoint(SAFEHOUSE_ORIGIN.x, SAFEHOUSE_ORIGIN.z, worldMin, chunkSize, (chunk, terrainAt) => {
    if (heightSystem) {
      buildPlayerSafehouse(chunk, terrainAt(SAFEHOUSE_ORIGIN.x, SAFEHOUSE_ORIGIN.z), heightSystem);
    }
  });

  // 1. Suburban single-family homes hugging Mirror Park Crescent
  for (const home of SUBURBAN_HOMES) {
    const clearR = Math.hypot(home.w, home.d) * 0.5 + 3.0;
    if (!isFootprintClearOfRoads(roads, home.x, home.z, clearR)) continue;
    dispatcher.registerAtPoint(home.x, home.z, worldMin, chunkSize, (chunk, terrainAt) => {
      buildSuburbanHouse(chunk, home, terrainAt(home.x, home.z));
    });
  }

  // 2. Mirror Central Park, Pond, Gazebo & Tennis Courts
  dispatcher.registerAtPoint(-115, 395, worldMin, chunkSize, (chunk, terrainAt) => {
    buildMirrorCentralPark(chunk, terrainAt);
  });

  // 3. Old Quarter Brick Townhouses & Shops (placed clear of M1 Old Quarter compound at x=-210, z=175)
  dispatcher.registerAtPoint(-360, 180, worldMin, chunkSize, (chunk, terrainAt) => {
    buildOldQuarterTownhouses(chunk, terrainAt(-360, 180));
  });

  // 4. Neighborhood Elementary School & Playground
  dispatcher.registerAtPoint(-268, 415, worldMin, chunkSize, (chunk, terrainAt) => {
    buildNeighborhoodSchool(chunk, terrainAt(-268, 415));
  });

  // 5. Community Library & Neighborhood Gas Station
  dispatcher.registerAtPoint(-18, 305, worldMin, chunkSize, (chunk, terrainAt) => {
    buildSuburbServices(chunk, terrainAt(-18, 305), "library");
  });
  dispatcher.registerAtPoint(-385, 255, worldMin, chunkSize, (chunk, terrainAt) => {
    buildSuburbServices(chunk, terrainAt(-385, 255), "gas");
  });
}

export const OLD_QUARTER_LANDMARKS = [
  { id: "player_safehouse", name: "Player Safehouse (420 Crescent)", x: SAFEHOUSE_ORIGIN.x, z: SAFEHOUSE_ORIGIN.z },
  { id: "mirror_park", name: "Mirror Central Park & Pond", x: -115, z: 395 },
  { id: "old_townhouses", name: "Old Quarter Brick Townhouses", x: -360, z: 180 },
  { id: "elem_school", name: "Mirror Park Elementary & Playground", x: -268, z: 415 },
  { id: "community_lib", name: "Old Quarter Community Library", x: -18, z: 305 },
  { id: "suburb_gas", name: "Crescent Service Station", x: -385, z: 255 },
];
