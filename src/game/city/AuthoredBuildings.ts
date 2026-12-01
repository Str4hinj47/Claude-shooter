/* ------------------------------------------------------------------ */
/*  Authored downtown buildings                                        */
/*                                                                     */
/*  Hand-authored architectural assets (6 typologies, one hero variant */
/*  each) replace the procedural shell at eight fixed sites in the      */
/*  downtown core: the fire station, City Hall, the Union Depository,   */
/*  the riverside hotel, a heritage corner block, the viaduct flats,    */
/*  a riverfront foundry and the civic annex theatre.                  */
/*                                                                     */
/*  Everything else about a site stays procedural — the collider, the   */
/*  LOD slab and the landmark entry are built here so a swap never      */
/*  opens a hole in the physics, the minimap or the stream culler.      */
/* ------------------------------------------------------------------ */
import * as THREE from "three";
import type { CityChunk } from "./ChunkStreamer";
import type { RoadNetwork } from "./RoadNetwork";
import { addHiddenColliderBox, addLodBox } from "./CityBuildingKit";
import { attachGlbToGroup } from "./PropModels";

export interface AuthoredBuildingSpec {
  /** path under `public/models/` */
  file: string;
  /** authored footprint and height, metres — the model is placed at 1:1, never squashed */
  w: number;
  d: number;
  h: number;
  /** flat colour the far LOD slab uses */
  lodColor: number;
  /** what the asset is, for docs and probes */
  label: string;
}

/**
 * One hero variant per typology from the 3d-Human architectural set. The `b`/`c` variants
 * (brownstone, obsidian, nordic, marble, watertower, navy, terracotta, moderne…) are each
 * 20–40 MB of texture for 2–6 k triangles, so they stay in the source repo.
 */
export const AUTHORED_BUILDINGS: Record<string, AuthoredBuildingSpec> = {
  mercer_exchange: {
    file: "buildings/bldg_01_mercer_exchange.glb",
    w: 20.9,
    d: 18.3,
    h: 23.4,
    lodColor: 0x7a4a3c,
    label: "heritage-modern corner commercial block",
  },
  meridian_financial: {
    file: "buildings/bldg_02_meridian_financial.glb",
    w: 29.0,
    d: 25.0,
    h: 54.8,
    lodColor: 0x4a5a68,
    label: "class-A curtain-wall office tower",
  },
  linden_courtyard: {
    file: "buildings/bldg_03_linden_courtyard.glb",
    w: 26.0,
    d: 22.0,
    h: 23.9,
    lodColor: 0x8a8578,
    label: "contemporary residential courtyard flats",
  },
  civic_athenaeum: {
    file: "buildings/bldg_04_civic_athenaeum.glb",
    w: 32.0,
    d: 22.0,
    h: 18.6,
    lodColor: 0xb3ab98,
    label: "monumental civic athenaeum and metro hub",
  },
  foundry_works: {
    file: "buildings/bldg_05_foundry_works.glb",
    w: 26.0,
    d: 18.0,
    h: 24.3,
    lodColor: 0x6d4034,
    label: "adaptive-reuse industrial loft and loading dock",
  },
  precinct7_ems: {
    file: "buildings/bldg_06_precinct7_ems.glb",
    w: 22.0,
    d: 18.0,
    h: 19.6,
    lodColor: 0x8f7a6a,
    label: "urgent care and fire-EMS corner station",
  },
  grand_astoria_hotel: {
    file: "buildings/bldg_07_grand_astoria_hotel.glb",
    w: 24.0,
    d: 20.0,
    h: 32.4,
    lodColor: 0x8a6a4a,
    label: "grand hotel",
  },
  orpheum_theater: {
    file: "buildings/bldg_08_orpheum_theater.glb",
    w: 24.0,
    d: 22.0,
    h: 22.8,
    lodColor: 0x6a4a58,
    label: "orpheum theatre",
  },
};

export type AuthoredBuildingId = keyof typeof AUTHORED_BUILDINGS;

export interface AuthoredSite {
  /** id of the procedural landmark or tower this asset stands in for */
  site: string;
  building: AuthoredBuildingId;
  x: number;
  z: number;
  /** explicit world yaw of the frontage; omitted means "face the nearest road" (see facingYawForSite) */
  yaw?: number;
  /** nudge, only where the authored site apron does not line up with the curb */
  dx?: number;
  dz?: number;
}

/**
 * Fixed downtown sites. `yaw` follows the same convention as the procedural street wall
 * (local +Z is the frontage), so a site keeps the facing it had before the swap.
 */
export const AUTHORED_SITES: AuthoredSite[] = [
  { site: "fire_station", building: "precinct7_ems", x: 132, z: 128 },
  { site: "city_hall", building: "civic_athenaeum", x: 158, z: -162 },
  { site: "union_depository", building: "meridian_financial", x: 132, z: -252 },
  { site: "river_hotel", building: "grand_astoria_hotel", x: 358, z: 145 },
  { site: "corner_heritage", building: "mercer_exchange", x: 18, z: 12 },
  { site: "viaduct_annex_2", building: "linden_courtyard", x: -175, z: 68 },
  // The foundry's frontage faces the walkable riverfront alley (-X), not a road centreline.
  { site: "riverfront_foundry", building: "foundry_works", x: 384, z: 44, yaw: -Math.PI * 0.5 },
  { site: "civic_annex", building: "orpheum_theater", x: 214, z: -214 },
];

const SITE_BY_ID = new Map(AUTHORED_SITES.map((s) => [s.site, s]));

/** the authored asset standing at this procedural site, if any */
export function authoredSiteFor(siteId: string): AuthoredSite | null {
  return SITE_BY_ID.get(siteId) ?? null;
}

/**
 * Stand an authored building on a site: collider, far LOD slab, then the GLB itself at 1:1.
 *
 * The assets carry their own site work (granite curb, tactile paving, tree grates, street
 * furniture) over a ~2.5 m apron, so no plaza apron is generated underneath — the authored
 * pavement is the pavement.
 */
export function buildAuthoredSite(chunk: CityChunk, site: AuthoredSite, yBase: number, roads?: RoadNetwork | null): void {
  const spec = AUTHORED_BUILDINGS[site.building];
  const x = site.x + (site.dx ?? 0);
  const z = site.z + (site.dz ?? 0);
  const yaw = site.yaw ?? (roads ? facingYawForSite(roads, x, z) : 0);
  addHiddenColliderBox(chunk, x, yBase, z, spec.w, spec.h, spec.d, yaw, "concrete");
  addLodBox(chunk, x, yBase, z, spec.w, spec.h, spec.d, spec.lodColor, yaw);
  attachGlbToGroup(chunk.nearGroup, spec.file, x, yBase, z, {
    fitFootprint: { maxW: spec.w, maxD: spec.d, maxH: spec.h },
    yaw,
    yawOffset: 0,
    castShadow: true,
    receiveShadow: true,
    hero: true,
  });
}

/**
 * Yaw that turns the frontage (local +Z) toward the nearest road. Every authored asset puts its
 * entrance, canopy and street furniture on +Z, and the sites sit at different corners of the
 * grid, so the facing is measured from the road network instead of hand-tuned per site.
 */
export function facingYawForSite(roads: RoadNetwork, x: number, z: number, fallback = 0): number {
  let best = Infinity;
  let bx = 0;
  let bz = 0;
  for (const seg of roads.getSegments()) {
    const samples = seg.samples;
    for (let i = 0; i < samples.length; i++) {
      const s = samples[i];
      const dx = s.x - x;
      const dz = s.z - z;
      const d = dx * dx + dz * dz;
      if (d < best) {
        best = d;
        bx = dx;
        bz = dz;
      }
    }
  }
  if (!Number.isFinite(best) || best < 0.25) return fallback;
  return Math.atan2(bx, bz);
}

/** footprint circle a site needs kept clear of roads, same rule the towers use */
export function authoredSiteClearRadius(site: AuthoredSite): number {
  const spec = AUTHORED_BUILDINGS[site.building];
  return Math.hypot(spec.w, spec.d) * 0.5 + 2.0;
}

/** bounding box of an attached authored building, for probes and the render culler */
export function authoredBounds(spec: AuthoredBuildingSpec): THREE.Box3 {
  const b = new THREE.Box3();
  b.min.set(-spec.w * 0.5, 0, -spec.d * 0.5);
  b.max.set(spec.w * 0.5, spec.h, spec.d * 0.5);
  return b;
}
