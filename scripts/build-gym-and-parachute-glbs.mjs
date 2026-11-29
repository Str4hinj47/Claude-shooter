import fs from "node:fs";
import path from "node:path";

globalThis.document = {
  createElementNS: () => ({ addEventListener() {}, removeEventListener() {}, style: {} }),
};

import {
  THREE,
  MODELS_DIR,
  decodePngRgba,
  encodeRgbaPng,
  serializeThreeToGlb,
  gltfpackOptimize,
  mergeGeometries,
} from "./lib/glb-utils.mjs";

const { FBXLoader } = await import("three/examples/jsm/loaders/FBXLoader.js");

function makePngTexture(width, height, rgba) {
  const tex = new THREE.Texture();
  tex.userData.__pngBytes = encodeRgbaPng(width, height, rgba);
  tex.wrapS = THREE.RepeatWrapping;
  tex.wrapT = THREE.RepeatWrapping;
  return tex;
}

function writeOptimizedGlb(root, fileName, { vp = 14 } = {}) {
  root.updateMatrixWorld(true);
  const rawGlb = serializeThreeToGlb(root);
  const outPath = path.join(MODELS_DIR, fileName);
  const tmpPath = `/tmp/tmp_${fileName}`;
  fs.writeFileSync(tmpPath, rawGlb);
  try {
    gltfpackOptimize(tmpPath, outPath, { keepNames: false, vp });
    fs.unlinkSync(tmpPath);
  } catch {
    fs.copyFileSync(tmpPath, outPath);
    fs.unlinkSync(tmpPath);
  }
  const sz = fs.statSync(outPath).size;
  console.log(`  [OK] ${fileName.padEnd(26)} ${(sz / 1024).toFixed(1)} KB`);
}

// ---------------------------------------------------------------------------
// 1. Real Substance-Painter Heavy Bag + Swivel + Steel Chains (from Google Drive ZIP)
// ---------------------------------------------------------------------------
function buildPunchingBagGlb() {
  const fbxPath = "/tmp/gdrive_staging/bag_unzipped/source/punchingbag chainclean stitches.fbx";
  const baseColPath = "/tmp/gdrive_staging/bag_unzipped/textures/FINAL PUNCHING BAG MODEL FBX_lambert1_BaseColor.png";
  const heightPath = "/tmp/gdrive_staging/bag_unzipped/textures/FINAL PUNCHING BAG MODEL FBX_lambert1_Height.png";
  const roughPath = "/tmp/gdrive_staging/bag_unzipped/textures/FINAL PUNCHING BAG MODEL FBX_lambert1_Roughness.png";

  if (!fs.existsSync(fbxPath)) {
    throw new Error(`Missing extracted FBX at ${fbxPath}`);
  }

  console.log("Decoding 4K Substance Painter textures for punching_bag.glb...");
  const bc4k = decodePngRgba(fs.readFileSync(baseColPath));
  const ht4k = decodePngRgba(fs.readFileSync(heightPath));
  const rg4k = decodePngRgba(fs.readFileSync(roughPath));

  const S = 1024;
  const albRgba = new Uint8Array(S * S * 4);
  const hFloat = new Float32Array(S * S);
  const rFloat = new Float32Array(S * S);

  // Downsample 4096 -> 1024 with vertical flip (OpenGL/FBX bottom-left -> glTF top-left)
  const stepX = Math.max(1, Math.floor(bc4k.width / S));
  const stepY = Math.max(1, Math.floor(bc4k.height / S));
  for (let y = 0; y < S; y++) {
    for (let x = 0; x < S; x++) {
      let sr = 0, sg = 0, sb = 0, sh = 0, srg = 0, cnt = 0;
      for (let dy = 0; dy < stepY; dy++) {
        const sy = Math.min(bc4k.height - 1, Math.max(0, bc4k.height - 1 - (y * stepY + dy)));
        for (let dx = 0; dx < stepX; dx++) {
          const sx = Math.min(bc4k.width - 1, x * stepX + dx);
          const idx = (sy * bc4k.width + sx) * 4;
          sr += bc4k.rgba[idx];
          sg += bc4k.rgba[idx + 1];
          sb += bc4k.rgba[idx + 2];
          sh += ht4k.rgba[idx];
          srg += rg4k.rgba[idx];
          cnt++;
        }
      }
      const di = (y * S + x) * 4;
      albRgba[di] = Math.round(sr / cnt);
      albRgba[di + 1] = Math.round(sg / cnt);
      albRgba[di + 2] = Math.round(sb / cnt);
      albRgba[di + 3] = 255;
      hFloat[y * S + x] = sh / (cnt * 255);
      rFloat[y * S + x] = srg / (cnt * 255);
    }
  }

  // Synthesize tangent-space Normal map from Height + glTF ORM (R=AO, G=Roughness, B=Metallic)
  const nrmRgba = new Uint8Array(S * S * 4);
  const ormLeatherRgba = new Uint8Array(S * S * 4);
  const ormChainRgba = new Uint8Array(S * S * 4);
  const strength = 4.5;
  for (let y = 0; y < S; y++) {
    const ym = (y - 1 + S) % S;
    const yp = (y + 1) % S;
    for (let x = 0; x < S; x++) {
      const xm = (x - 1 + S) % S;
      const xp = (x + 1) % S;
      const hL = hFloat[y * S + xm];
      const hR = hFloat[y * S + xp];
      const hU = hFloat[ym * S + x];
      const hD = hFloat[yp * S + x];
      const hC = hFloat[y * S + x];
      let nx = (hL - hR) * strength;
      let ny = (hU - hD) * strength;
      let nz = 1.0;
      const len = Math.hypot(nx, ny, nz) || 1;
      nx /= len; ny /= len; nz /= len;
      const di = (y * S + x) * 4;
      nrmRgba[di] = Math.max(0, Math.min(255, Math.round((nx * 0.5 + 0.5) * 255)));
      nrmRgba[di + 1] = Math.max(0, Math.min(255, Math.round((ny * 0.5 + 0.5) * 255)));
      nrmRgba[di + 2] = Math.max(0, Math.min(255, Math.round((nz * 0.5 + 0.5) * 255)));
      nrmRgba[di + 3] = 255;

      const avgN = 0.25 * (hL + hR + hU + hD);
      const cavityAo = Math.max(145, Math.min(255, Math.round(245 + (hC - avgN) * 220)));
      const roughByte = Math.max(48, Math.min(242, Math.round(rFloat[y * S + x] * 255)));

      ormLeatherRgba[di] = cavityAo;
      ormLeatherRgba[di + 1] = roughByte;
      ormLeatherRgba[di + 2] = 10; // non-metallic top-grain cowhide leather
      ormLeatherRgba[di + 3] = 255;

      ormChainRgba[di] = cavityAo;
      ormChainRgba[di + 1] = Math.max(55, Math.round(roughByte * 0.62));
      ormChainRgba[di + 2] = 228; // galvanized forged steel chain & D-rings
      ormChainRgba[di + 3] = 255;
    }
  }

  const albTex = makePngTexture(S, S, albRgba);
  const nrmTex = makePngTexture(S, S, nrmRgba);
  const ormLeatherTex = makePngTexture(S, S, ormLeatherRgba);
  const ormChainTex = makePngTexture(S, S, ormChainRgba);

  const leatherMat = new THREE.MeshStandardMaterial({
    name: "bag_stitched_leather",
    color: 0xffffff,
    map: albTex,
    normalMap: nrmTex,
    roughnessMap: ormLeatherTex,
    metalness: 1.0,
    roughness: 1.0,
  });
  const chainMat = new THREE.MeshStandardMaterial({
    name: "bag_galvanized_chain",
    color: 0xdce2ea,
    map: albTex,
    normalMap: nrmTex,
    roughnessMap: ormChainTex,
    metalness: 1.0,
    roughness: 1.0,
  });

  const fbxBuf = fs.readFileSync(fbxPath);
  const loader = new FBXLoader();
  const fbxRoot = loader.parse(fbxBuf.buffer.slice(fbxBuf.byteOffset, fbxBuf.byteOffset + fbxBuf.byteLength), "");
  fbxRoot.updateMatrixWorld(true);

  const fullBox = new THREE.Box3().setFromObject(fbxRoot);
  const rawHeight = fullBox.max.y - fullBox.min.y; // ~7.327
  const targetHeightM = 1.92; // 1.92m total hang height (bag + straps + 4 chains + top swivel)
  const scale = targetHeightM / rawHeight;
  const cx = 0.5 * (fullBox.min.x + fullBox.max.x);
  const cz = 0.5 * (fullBox.min.z + fullBox.max.z);

  const outScene = new THREE.Scene();
  const leatherGeos = [];
  const metalGeos = [];

  fbxRoot.traverse((o) => {
    if (!o.isMesh || !o.geometry) return;
    const b = new THREE.Box3().setFromObject(o);
    const geo = o.geometry.index ? o.geometry.toNonIndexed() : o.geometry.clone();
    const pos = geo.getAttribute("position");
    const nrm = geo.getAttribute("normal");
    const v = new THREE.Vector3();
    const nMat = new THREE.Matrix3().getNormalMatrix(o.matrixWorld);
    for (let i = 0; i < pos.count; i++) {
      v.fromBufferAttribute(pos, i).applyMatrix4(o.matrixWorld);
      pos.setXYZ(i, (v.x - cx) * scale, (v.y - fullBox.min.y) * scale, (v.z - cz) * scale);
      if (nrm) {
        v.fromBufferAttribute(nrm, i).applyMatrix3(nMat).normalize();
        nrm.setXYZ(i, v.x, v.y, v.z);
      }
    }
    const clean = new THREE.BufferGeometry();
    clean.setAttribute("position", pos);
    if (nrm) clean.setAttribute("normal", nrm);
    else clean.computeVertexNormals();
    const uv = geo.getAttribute("uv");
    if (uv) clean.setAttribute("uv", uv);
    else clean.setAttribute("uv", new THREE.Float32BufferAttribute(new Float32Array(pos.count * 2), 2));

    // Bag cylinder + 4 stitched leather hanging straps vs steel chains/rings/swivel
    const isBagOrStrap = o.name === "polySurface138" || b.min.y < 9.0;
    if (isBagOrStrap) leatherGeos.push(clean);
    else metalGeos.push(clean);
  });

  if (leatherGeos.length) {
    const m = new THREE.Mesh(mergeGeometries(leatherGeos, false), leatherMat);
    m.name = "heavy_bag_leather";
    outScene.add(m);
  }
  if (metalGeos.length) {
    const m = new THREE.Mesh(mergeGeometries(metalGeos, false), chainMat);
    m.name = "heavy_bag_chains";
    outScene.add(m);
  }
  writeOptimizedGlb(outScene, "punching_bag.glb", { vp: 14 });
}

// ---------------------------------------------------------------------------
// Shared PBR Materials & Procedural Textures for Commercial Gym + Parachute
// ---------------------------------------------------------------------------
function makeSolidOrmTex(rough, metal, ao = 255) {
  const rgba = new Uint8Array([ao, Math.round(rough * 255), Math.round(metal * 255), 255]);
  return makePngTexture(1, 1, rgba);
}

function makeMat(name, hex, rough, metal, extra = {}) {
  const orm = makeSolidOrmTex(rough, metal);
  return new THREE.MeshStandardMaterial({
    name,
    color: hex,
    roughnessMap: orm,
    metalness: 1.0,
    roughness: 1.0,
    ...extra,
  });
}

function makeRingCanvasTex() {
  const S = 512;
  const rgba = new Uint8Array(S * S * 4);
  for (let y = 0; y < S; y++) {
    for (let x = 0; x < S; x++) {
      const u = x / S - 0.5;
      const v = y / S - 0.5;
      const r = Math.hypot(u, v);
      const weave = ((x + y) % 4 === 0 ? 6 : 0) + ((x * 3 ^ y * 5) & 7) - 3;
      let cr = 24, cg = 54, cb = 98; // deep championship navy-blue canvas
      // Outer rope boundary border line
      if (Math.abs(u) > 0.41 && Math.abs(u) < 0.425 && Math.abs(v) < 0.425 ||
          Math.abs(v) > 0.41 && Math.abs(v) < 0.425 && Math.abs(u) < 0.425) {
        cr = 225; cg = 228; cb = 235;
      }
      // Center championship circle emblem
      if (r > 0.145 && r < 0.168) {
        cr = 218; cg = 52; cb = 44; // crimson ring
      } else if (r <= 0.145 && r > 0.132) {
        cr = 236; cg = 238; cb = 242;
      } else if (r < 0.10 && Math.abs(v) < 0.022 && Math.abs(u) < 0.085) {
        cr = 236; cg = 186; cb = 62; // gold center bar
      }
      const i = (y * S + x) * 4;
      rgba[i] = Math.max(0, Math.min(255, cr + weave));
      rgba[i + 1] = Math.max(0, Math.min(255, cg + weave));
      rgba[i + 2] = Math.max(0, Math.min(255, cb + weave));
      rgba[i + 3] = 255;
    }
  }
  return makePngTexture(S, S, rgba);
}

function makeConsoleScreenTex(accentR = 40, accentG = 225, accentB = 180) {
  const W = 128, H = 64;
  const rgba = new Uint8Array(W * H * 4);
  for (let y = 0; y < H; y++) {
    for (let x = 0; x < W; x++) {
      const i = (y * W + x) * 4;
      let r = 8, g = 14, b = 22;
      if (x < 3 || x >= W - 3 || y < 3 || y >= H - 3) {
        r = 32; g = 42; b = 56;
      } else if (y > 14 && y < 22 && x > 12 && x < W - 12 && (x % 8 < 5)) {
        r = accentR; g = accentG; b = accentB;
      } else if (y > 32 && y < 50 && x > 12 && x < W - 12) {
        const barH = 32 + Math.round(16 * (0.5 + 0.45 * Math.sin(x * 0.22)));
        if (y >= barH) { r = accentR; g = Math.round(accentG * 0.85); b = accentB; }
      }
      rgba[i] = r; rgba[i + 1] = g; rgba[i + 2] = b; rgba[i + 3] = 255;
    }
  }
  return makePngTexture(W, H, rgba);
}

function addBox(parent, w, h, d, x, y, z, mat, rx = 0, ry = 0, rz = 0) {
  const m = new THREE.Mesh(new THREE.BoxGeometry(w, h, d), mat);
  m.position.set(x, y, z);
  if (rx || ry || rz) m.rotation.set(rx, ry, rz);
  parent.add(m);
  return m;
}

function addCyl(parent, rt, rb, h, segs, x, y, z, mat, rx = 0, ry = 0, rz = 0) {
  const m = new THREE.Mesh(new THREE.CylinderGeometry(rt, rb, h, segs), mat);
  m.position.set(x, y, z);
  if (rx || ry || rz) m.rotation.set(rx, ry, rz);
  parent.add(m);
  return m;
}

// ---------------------------------------------------------------------------
// 2. Competition Boxing Ring (gym_boxing_ring.glb — 6.0m x 6.0m)
// ---------------------------------------------------------------------------
function buildBoxingRingGlb() {
  const root = new THREE.Scene();
  const steelDark = makeMat("ring_steel", 0x1d2129, 0.42, 0.82);
  const chrome = makeMat("ring_chrome", 0xd8dee6, 0.22, 0.94);
  const skirtMat = makeMat("ring_skirt", 0x12151c, 0.78, 0.05);
  const padRed = makeMat("pad_red", 0xc8232c, 0.48, 0.05);
  const padBlue = makeMat("pad_blue", 0x1e56b8, 0.48, 0.05);
  const padWhite = makeMat("pad_white", 0xe8ecf2, 0.52, 0.05);
  const ropeRed = makeMat("rope_red", 0xb8222a, 0.58, 0.04);
  const ropeWhite = makeMat("rope_white", 0xe4e8ee, 0.58, 0.04);
  const ropeBlue = makeMat("rope_blue", 0x2058bc, 0.58, 0.04);

  const canvasTex = makeRingCanvasTex();
  const canvasOrm = makeSolidOrmTex(0.82, 0.02);
  const canvasMat = new THREE.MeshStandardMaterial({
    name: "ring_canvas",
    color: 0xffffff,
    map: canvasTex,
    roughnessMap: canvasOrm,
    metalness: 1.0,
    roughness: 1.0,
  });

  const W = 5.8, deckH = 0.72;
  // Base steel frame + canvas apron skirt + top padded canvas deck
  addBox(root, W - 0.12, deckH - 0.08, W - 0.12, 0, (deckH - 0.08) * 0.5, 0, skirtMat);
  addBox(root, W, 0.10, W, 0, deckH - 0.03, 0, canvasMat);

  // 4 corner posts + angled corner cushions
  const postOff = 2.62;
  const ropeSpan = postOff - 0.16;
  const corners = [
    [-postOff, -postOff, padRed],
    [postOff, postOff, padBlue],
    [-postOff, postOff, padWhite],
    [postOff, -postOff, padWhite],
  ];
  for (const [cx, cz, pMat] of corners) {
    addCyl(root, 0.075, 0.085, deckH + 1.48, 16, cx, (deckH + 1.48) * 0.5, cz, steelDark);
    const sx = -Math.sign(cx), sz = -Math.sign(cz);
    const padYaw = Math.atan2(sx, sz);
    addBox(root, 0.22, 1.18, 0.14, cx + sx * 0.16, deckH + 0.74, cz + sz * 0.16, pMat, 0, padYaw, 0);
  }

  // 4 tensioned ropes + chrome turnbuckles per side
  const ropeHeights = [deckH + 0.34, deckH + 0.64, deckH + 0.94, deckH + 1.24];
  const ropeMats = [ropeRed, ropeWhite, ropeBlue, ropeRed];
  for (let ri = 0; ri < 4; ri++) {
    const ry = ropeHeights[ri];
    const rm = ropeMats[ri];
    // North & South ropes (along X)
    addCyl(root, 0.019, 0.019, ropeSpan * 2, 12, 0, ry, -ropeSpan, rm, 0, 0, Math.PI * 0.5);
    addCyl(root, 0.019, 0.019, ropeSpan * 2, 12, 0, ry, ropeSpan, rm, 0, 0, Math.PI * 0.5);
    // East & West ropes (along Z)
    addCyl(root, 0.019, 0.019, ropeSpan * 2, 12, -ropeSpan, ry, 0, rm, Math.PI * 0.5, 0, 0);
    addCyl(root, 0.019, 0.019, ropeSpan * 2, 12, ropeSpan, ry, 0, rm, Math.PI * 0.5, 0, 0);
    for (const [cx, cz] of corners) {
      addCyl(root, 0.028, 0.028, 0.22, 8, cx - Math.sign(cx) * 0.14, ry, cz, chrome, 0, 0, Math.PI * 0.5);
      addCyl(root, 0.028, 0.028, 0.22, 8, cx, ry, cz - Math.sign(cz) * 0.14, chrome, Math.PI * 0.5, 0, 0);
    }
  }

  // Corner stairs on Red (-X,-Z) and Blue (+X,+Z) corners
  for (const sgn of [-1, 1]) {
    for (let st = 0; st < 3; st++) {
      const sh = 0.22;
      addBox(
        root,
        0.78,
        sh * (st + 1),
        0.30,
        sgn * 1.95,
        sh * (st + 1) * 0.5,
        sgn * (W * 0.5 + 0.16 + (2 - st) * 0.30),
        steelDark
      );
    }
  }
  writeOptimizedGlb(root, "gym_boxing_ring.glb");
}

// Helper: Competition Bumper Plate + Olympic Barbell builder
function addOlympicBarbell(parent, y, z, mats, plates = [0.225, 0.19, 0.16]) {
  const { chrome, brass, plateBlue, plateYellow, plateGreen, rubber } = mats;
  // 2.20m 28mm shaft + sleeves
  addCyl(parent, 0.0145, 0.0145, 1.32, 14, 0, y, z, chrome, 0, 0, Math.PI * 0.5);
  for (const s of [-1, 1]) {
    addCyl(parent, 0.027, 0.027, 0.032, 14, s * 0.675, y, z, brass, 0, 0, Math.PI * 0.5);
    addCyl(parent, 0.025, 0.025, 0.41, 14, s * 0.895, y, z, chrome, 0, 0, Math.PI * 0.5);
    let px = 0.72;
    const pMats = [plateBlue, plateYellow, plateGreen];
    for (let pi = 0; pi < plates.length; pi++) {
      const r = plates[pi];
      const thick = 0.052 - pi * 0.008;
      const pm = pMats[pi % pMats.length];
      addCyl(parent, r, r, thick, 22, s * (px + thick * 0.5), y, z, pm, 0, 0, Math.PI * 0.5);
      addCyl(parent, 0.052, 0.052, thick + 0.003, 14, s * (px + thick * 0.5), y, z, chrome, 0, 0, Math.PI * 0.5);
      px += thick + 0.008;
    }
    addCyl(parent, 0.036, 0.036, 0.038, 12, s * (px + 0.022), y, z, rubber, 0, 0, Math.PI * 0.5);
  }
}

function sharedGymMats() {
  return {
    frameBlack: makeMat("powder_black", 0x1a1d24, 0.46, 0.78),
    frameRed: makeMat("crimson_upright", 0xb62028, 0.36, 0.72),
    chrome: makeMat("knurled_chrome", 0xdce2ea, 0.20, 0.95),
    brass: makeMat("bushing_brass", 0xc89d46, 0.28, 0.90),
    rubber: makeMat("vulcan_rubber", 0x17191e, 0.84, 0.04),
    vinyl: makeMat("stitched_vinyl", 0x20242c, 0.54, 0.06),
    plateBlue: makeMat("bumper_45_blue", 0x1c58b8, 0.62, 0.08),
    plateYellow: makeMat("bumper_35_yel", 0xd6a21e, 0.62, 0.08),
    plateGreen: makeMat("bumper_25_grn", 0x1e8a48, 0.62, 0.08),
    plateRed: makeMat("bumper_55_red", 0xc4242b, 0.62, 0.08),
  };
}

// ---------------------------------------------------------------------------
// 3. REP PR-5000 Style 4-Post Power Rack + Loaded Squat Bar (gym_power_rack.glb)
// ---------------------------------------------------------------------------
function buildPowerRackGlb() {
  const root = new THREE.Scene();
  const m = sharedGymMats();
  const W = 1.24, D = 1.18, H = 2.34, post = 0.076;
  // Base rubber platform insert + oak lifting center
  const oak = makeMat("lifting_oak", 0x8b623b, 0.44, 0.04);
  addBox(root, 2.40, 0.045, 1.95, 0, 0.0225, 0.12, m.rubber);
  addBox(root, 1.06, 0.048, 1.85, 0, 0.024, 0.12, oak);

  // 4 Crimson 3x3 uprights + black crossmembers + pull-up bar
  for (const sx of [-1, 1]) {
    for (const sz of [-1, 1]) {
      addBox(root, post, H, post, sx * W * 0.5, H * 0.5 + 0.04, sz * D * 0.5, m.frameRed);
    }
    addBox(root, post, post, D, sx * W * 0.5, 0.08, 0, m.frameBlack);
    addBox(root, post, post, D, sx * W * 0.5, H, 0, m.frameBlack);
    // Safety spotter straps / arms
    addBox(root, 0.068, 0.055, D - 0.06, sx * W * 0.5, 0.86, 0, m.frameBlack);
    // J-cups on front uprights
    addBox(root, 0.09, 0.16, 0.14, sx * W * 0.5, 1.44, D * 0.5 + 0.05, m.frameBlack);
    // Rear weight storage horns + bumper plates
    for (const [hy, pm, pr] of [[0.52, m.plateRed, 0.225], [1.08, m.plateBlue, 0.225], [1.60, m.plateGreen, 0.18]]) {
      addCyl(root, 0.024, 0.024, 0.28, 12, sx * (W * 0.5 + 0.15), hy, -D * 0.5, m.chrome, 0, 0, Math.PI * 0.5);
      addCyl(root, pr, pr, 0.052, 20, sx * (W * 0.5 + 0.10), hy, -D * 0.5, pm, 0, 0, Math.PI * 0.5);
    }
  }
  addBox(root, W + post, 0.11, 0.065, 0, H - 0.04, -D * 0.5, m.frameBlack);
  addCyl(root, 0.018, 0.018, W, 14, 0, H - 0.04, D * 0.5, m.chrome, 0, 0, Math.PI * 0.5);
  addOlympicBarbell(root, 1.46, D * 0.5 + 0.08, m, [0.225, 0.225, 0.175]);
  writeOptimizedGlb(root, "gym_power_rack.glb");
}

// ---------------------------------------------------------------------------
// 4. Competition Flat Bench Press Station (gym_bench_press.glb)
// ---------------------------------------------------------------------------
function buildBenchPressGlb() {
  const root = new THREE.Scene();
  const m = sharedGymMats();
  // Uprights + base frame
  for (const sx of [-1, 1]) {
    addBox(root, 0.07, 1.12, 0.07, sx * 0.58, 0.56, -0.46, m.frameBlack);
    addBox(root, 0.07, 0.06, 1.38, sx * 0.58, 0.03, 0.08, m.frameBlack);
    addBox(root, 0.08, 0.12, 0.13, sx * 0.58, 0.98, -0.40, m.frameRed);
  }
  addBox(root, 1.24, 0.06, 0.07, 0, 0.22, -0.46, m.frameBlack);
  // Central spine + upholstered bench pad
  addBox(root, 0.08, 0.40, 0.08, 0, 0.20, 0.52, m.frameBlack);
  addBox(root, 0.08, 0.06, 1.22, 0, 0.40, 0.14, m.frameBlack);
  addBox(root, 0.31, 0.075, 1.26, 0, 0.46, 0.14, m.vinyl);
  addOlympicBarbell(root, 1.02, -0.39, m, [0.225, 0.19]);
  writeOptimizedGlb(root, "gym_bench_press.glb");
}

// ---------------------------------------------------------------------------
// 5. 2-Tier Commercial Dumbbell Rack + Single Hand Dumbbell
// ---------------------------------------------------------------------------
function addDumbbellMesh(parent, x, y, z, headR, headW, mats) {
  addCyl(parent, 0.016, 0.016, 0.15, 10, x, y, z, mats.chrome, 0, 0, Math.PI * 0.5);
  for (const s of [-1, 1]) {
    addCyl(parent, headR, headR, headW, 8, x + s * (0.075 + headW * 0.5), y, z, mats.rubber, 0, 0, Math.PI * 0.5);
    addCyl(parent, headR * 0.45, headR * 0.45, headW + 0.004, 10, x + s * (0.075 + headW * 0.5), y, z, mats.chrome, 0, 0, Math.PI * 0.5);
  }
}

function buildDumbbellRackAndHandGlb() {
  const m = sharedGymMats();
  // Single 45lb hand dumbbell (centered at grip for character hand socket)
  const handScene = new THREE.Scene();
  // Grounded slightly so loadGlbBatch keeps handle near center
  addDumbbellMesh(handScene, 0, 0.095, 0, 0.092, 0.072, m);
  writeOptimizedGlb(handScene, "gym_dumbbell_hand.glb");

  // 2.3m 2-Tier Rack with 8 pairs of graduated dumbbells
  const root = new THREE.Scene();
  const W = 2.28;
  for (const sx of [-1, 1]) {
    addBox(root, 0.065, 0.84, 0.56, sx * (W * 0.5), 0.42, 0, m.frameBlack);
  }
  addBox(root, W, 0.045, 0.34, 0, 0.40, 0.05, m.frameBlack, 0.18, 0, 0);
  addBox(root, W, 0.045, 0.34, 0, 0.76, -0.04, m.frameBlack, 0.18, 0, 0);

  for (let i = 0; i < 6; i++) {
    const x = -0.92 + i * 0.368;
    // Top tier: lighter pairs
    const rTop = 0.062 + i * 0.0045;
    const gTop = new THREE.Group();
    gTop.position.set(x, 0.84, -0.04);
    gTop.rotation.y = Math.PI * 0.5;
    addDumbbellMesh(gTop, 0, 0, 0, rTop, 0.052, m);
    root.add(gTop);
    // Bottom tier: heavier pairs
    const rBot = 0.085 + i * 0.0055;
    const gBot = new THREE.Group();
    gBot.position.set(x, 0.49, 0.05);
    gBot.rotation.y = Math.PI * 0.5;
    addDumbbellMesh(gBot, 0, 0, 0, rBot, 0.068, m);
    root.add(gBot);
  }
  writeOptimizedGlb(root, "gym_dumbbell_rack.glb");
}

// ---------------------------------------------------------------------------
// 6. Heavy Deadlift Olympic Barbell + Competition Kettlebell Set + Cable Tower
// ---------------------------------------------------------------------------
function buildBarbellKettlebellAndCableGlbs() {
  const m = sharedGymMats();

  // Heavy Floor Deadlift Barbell
  const barScene = new THREE.Scene();
  addOlympicBarbell(barScene, 0.225, 0, m, [0.225, 0.225, 0.19]);
  writeOptimizedGlb(barScene, "gym_barbell_heavy.glb");

  // Competition Kettlebell Set on rubber mat
  const kbScene = new THREE.Scene();
  addBox(kbScene, 1.65, 0.025, 0.52, 0, 0.0125, 0, m.rubber);
  const kbColors = [m.plateBlue, m.plateYellow, m.plateGreen, m.plateRed, m.frameBlack];
  for (let i = 0; i < 5; i++) {
    const x = -0.60 + i * 0.30;
    const r = 0.088 + i * 0.008;
    const bell = new THREE.Mesh(new THREE.SphereGeometry(r, 16, 12), kbColors[i]);
    bell.position.set(x, 0.025 + r * 0.92, 0);
    bell.scale.set(1, 0.94, 1);
    kbScene.add(bell);
    // Kettlebell handle arch
    const torus = new THREE.Mesh(new THREE.TorusGeometry(r * 0.62, 0.015, 10, 18, Math.PI), m.chrome);
    torus.position.set(x, 0.025 + r * 1.72, 0);
    kbScene.add(torus);
  }
  writeOptimizedGlb(kbScene, "gym_kettlebell_set.glb");

  // Dual-Stack Functional Cable Crossover Tower
  const cabScene = new THREE.Scene();
  const span = 2.56, H = 2.26;
  for (const sx of [-1, 1]) {
    const cx = sx * (span * 0.5);
    addBox(cabScene, 0.42, 0.06, 0.78, cx, 0.03, 0, m.frameBlack);
    addBox(cabScene, 0.07, H, 0.07, cx, H * 0.5, -0.22, m.frameBlack);
    addBox(cabScene, 0.07, H, 0.07, cx, H * 0.5, 0.22, m.frameRed);
    // Chrome guide rods + 14 weight plates stack
    for (const gz of [-0.08, 0.08]) {
      addCyl(cabScene, 0.012, 0.012, H - 0.16, 10, cx, H * 0.5, gz, m.chrome);
    }
    for (let p = 0; p < 14; p++) {
      addBox(cabScene, 0.28, 0.036, 0.28, cx, 0.12 + p * 0.044, 0, m.rubber);
    }
    // Adjustable pulley trolley + D-handle
    addBox(cabScene, 0.11, 0.18, 0.12, cx, 1.32, 0.28, m.brass);
    addCyl(cabScene, 0.065, 0.065, 0.026, 14, cx, 1.32, 0.36, m.frameBlack, 0, 0, Math.PI * 0.5);
  }
  // Overhead bridge + multi-grip chin-up handles
  addBox(cabScene, span + 0.12, 0.11, 0.48, 0, H - 0.03, 0, m.frameBlack);
  addCyl(cabScene, 0.016, 0.016, 0.96, 12, 0, H - 0.12, 0.24, m.chrome, 0, 0, Math.PI * 0.5);
  writeOptimizedGlb(cabScene, "gym_cable_tower.glb");
}

// ---------------------------------------------------------------------------
// 7. Cardio & Reflex Machines (Treadmill, Concept Rower, LED Reflex Board)
// ---------------------------------------------------------------------------
function buildCardioAndReflexGlbs() {
  const m = sharedGymMats();
  const screenTex = makeConsoleScreenTex(38, 224, 196);
  const screenMat = new THREE.MeshStandardMaterial({
    name: "console_led",
    color: 0xffffff,
    map: screenTex,
    emissive: new THREE.Color(0x18a898),
    emissiveMap: screenTex,
    emissiveIntensity: 0.95,
    roughness: 0.22,
    metalness: 0.1,
  });

  // Commercial Slat-Belt Treadmill (gym_treadmill.glb)
  const tm = new THREE.Scene();
  addBox(tm, 0.92, 0.18, 2.04, 0, 0.11, 0, m.frameBlack);
  addBox(tm, 0.62, 0.04, 1.62, 0, 0.205, 0.14, m.rubber); // running belt
  addBox(tm, 0.88, 0.28, 0.42, 0, 0.24, -0.78, m.vinyl); // motor hood
  for (const sx of [-1, 1]) {
    addBox(tm, 0.11, 0.05, 1.66, sx * 0.39, 0.21, 0.14, m.chrome); // foot rails
    addBox(tm, 0.065, 1.24, 0.09, sx * 0.40, 0.78, -0.72, m.frameBlack, -0.14, 0, 0);
    addBox(tm, 0.05, 0.05, 0.56, sx * 0.40, 1.14, -0.44, m.rubber); // handrails
  }
  addBox(tm, 0.86, 0.36, 0.12, 0, 1.42, -0.80, m.frameBlack, -0.42, 0, 0);
  addBox(tm, 0.54, 0.24, 0.02, 0, 1.44, -0.74, screenMat, -0.42, 0, 0);
  writeOptimizedGlb(tm, "gym_treadmill.glb");

  // Concept-Style Rowing Ergometer (gym_rower.glb)
  const rw = new THREE.Scene();
  addBox(rw, 0.08, 0.07, 2.32, 0, 0.34, 0.08, m.chrome); // stainless monorail
  addBox(rw, 0.56, 0.34, 0.12, 0, 0.17, 1.12, m.frameBlack); // rear leg
  addBox(rw, 0.62, 0.42, 0.16, 0, 0.21, -0.84, m.frameBlack); // front leg
  addCyl(rw, 0.26, 0.26, 0.15, 22, 0, 0.56, -0.96, m.frameBlack, 0, 0, Math.PI * 0.5); // flywheel cage
  addCyl(rw, 0.20, 0.20, 0.16, 18, 0, 0.56, -0.96, m.chrome, 0, 0, Math.PI * 0.5);
  addBox(rw, 0.32, 0.06, 0.26, 0, 0.40, 0.38, m.vinyl); // sliding seat
  for (const sx of [-1, 1]) {
    addBox(rw, 0.13, 0.28, 0.04, sx * 0.16, 0.34, -0.58, m.rubber, 0.45, 0, 0); // foot stretchers
  }
  addCyl(rw, 0.016, 0.016, 0.44, 10, 0, 0.58, -0.52, m.rubber, 0, 0, Math.PI * 0.5); // pull handle
  addBox(rw, 0.04, 0.46, 0.04, 0.18, 0.78, -0.82, m.frameBlack, -0.25, 0, 0);
  addBox(rw, 0.22, 0.24, 0.04, 0.18, 1.02, -0.88, screenMat, -0.30, 0, 0); // PM5 monitor
  writeOptimizedGlb(rw, "gym_rower.glb");

  // Electronic LED Reflex Strike Board (gym_reflex_station.glb)
  const rf = new THREE.Scene();
  for (const sx of [-1, 1]) {
    addBox(rf, 0.08, 2.02, 0.08, sx * 0.78, 1.01, 0, m.frameBlack);
    addBox(rf, 0.12, 0.06, 0.76, sx * 0.78, 0.03, 0.10, m.frameBlack);
  }
  addBox(rf, 1.54, 1.18, 0.07, 0, 1.36, 0, m.vinyl);
  addBox(rf, 0.88, 0.20, 0.08, 0, 1.88, 0.03, screenMat);
  const podGlowCyan = new THREE.MeshStandardMaterial({
    name: "pod_cyan",
    color: 0x22e6ff,
    emissive: new THREE.Color(0x14b8e6),
    emissiveIntensity: 1.2,
    roughness: 0.22,
    metalness: 0.1,
  });
  const podGlowGold = new THREE.MeshStandardMaterial({
    name: "pod_gold",
    color: 0xffb82e,
    emissive: new THREE.Color(0xe68a14),
    emissiveIntensity: 1.2,
    roughness: 0.22,
    metalness: 0.1,
  });
  const podCoords = [
    [-0.52, 1.62], [0.0, 1.66], [0.52, 1.62],
    [-0.58, 1.32], [0.58, 1.32],
    [-0.36, 1.02], [0.0, 0.98], [0.36, 1.02],
  ];
  podCoords.forEach(([px, py], idx) => {
    addCyl(rf, 0.088, 0.095, 0.045, 18, px, py, 0.05, m.frameRed, Math.PI * 0.5, 0, 0);
    addCyl(rf, 0.068, 0.068, 0.055, 18, px, py, 0.056, idx % 3 === 0 ? podGlowGold : podGlowCyan, Math.PI * 0.5, 0, 0);
  });
  writeOptimizedGlb(rf, "gym_reflex_station.glb");
}

// ---------------------------------------------------------------------------
// 8. 9-Cell Tactical Ram-Air Parachute Canopy + Risers (parachute_canopy.glb)
// ---------------------------------------------------------------------------
function buildParachuteCanopyGlb() {
  const root = new THREE.Scene();
  const nylonBlack = makeMat("ripstop_black", 0x1b202b, 0.58, 0.05, { side: THREE.DoubleSide });
  const nylonCrimson = makeMat("ripstop_crimson", 0xc8242e, 0.55, 0.05, { side: THREE.DoubleSide });
  const nylonAmber = makeMat("ripstop_amber", 0xe69d24, 0.55, 0.05, { side: THREE.DoubleSide });
  const cordMat = makeMat("kevlar_cord", 0x262b34, 0.65, 0.15);

  // Span ~4.4m, chord ~1.65m, canopy arched above riser harness convergence at y=0
  const cells = 9;
  const span = 4.4;
  const chord = 1.68;
  const baseY = 3.15;
  for (let c = 0; c < cells; c++) {
    const t0 = c / cells - 0.5;
    const t1 = (c + 1) / cells - 0.5;
    const tm = 0.5 * (t0 + t1);
    const x = tm * span;
    const cellW = (span / cells) * 0.98;
    const archY = baseY - (tm * tm) * 1.45;
    const bankZ = -tm * 0.56;
    const mat = (c === 0 || c === cells - 1) ? nylonCrimson : (c === 4 ? nylonAmber : nylonBlack);

    const cellGrp = new THREE.Group();
    cellGrp.position.set(x, archY, 0);
    cellGrp.rotation.z = bankZ;
    // Upper & lower airfoil skins + leading/trailing taper
    addBox(cellGrp, cellW, 0.19, chord, 0, 0, 0, mat);
    addCyl(cellGrp, 0.095, 0.095, cellW, 12, 0, 0, chord * 0.5, mat, 0, 0, Math.PI * 0.5);
    root.add(cellGrp);

    // Front & rear suspension lines converging down to shoulder harness y = 0.05, x = +-0.26
    for (const zOff of [-chord * 0.42, chord * 0.42]) {
      const topPt = new THREE.Vector3(x, archY - 0.08, zOff);
      const botPt = new THREE.Vector3(tm < 0 ? -0.24 : 0.24, 0.04, zOff * 0.14);
      const dir = new THREE.Vector3().subVectors(topPt, botPt);
      const len = dir.length();
      const mid = new THREE.Vector3().addVectors(topPt, botPt).multiplyScalar(0.5);
      const line = new THREE.Mesh(new THREE.CylinderGeometry(0.006, 0.006, len, 6), cordMat);
      line.position.copy(mid);
      line.quaternion.setFromUnitVectors(new THREE.Vector3(0, 1, 0), dir.normalize());
      root.add(line);
    }
  }
  writeOptimizedGlb(root, "parachute_canopy.glb");
}

console.log("=== Building Westgate Bay Native 3D Gym & Parachute GLBs ===");
buildPunchingBagGlb();
buildBoxingRingGlb();
buildPowerRackGlb();
buildBenchPressGlb();
buildDumbbellRackAndHandGlb();
buildBarbellKettlebellAndCableGlbs();
buildCardioAndReflexGlbs();
buildParachuteCanopyGlb();
console.log("=== All 12 GLBs built cleanly! ===");
