import * as THREE from "three";

function isQuaterniusNpc(id: string): boolean {
  return id === "compact" || id === "hatch" || id === "crossover" || id === "taxi" || id === "police_cruiser";
}

function isKenneyNpc(id: string): boolean {
  return id === "van" || id === "delivery" || id === "garbage_truck" || id === "ambulance" || id === "firetruck";
}

function rotates(id: string, mesh: THREE.Mesh): boolean {
  if (Array.isArray(mesh.material)) return false;
  const name = mesh.material.name;
  if (/^wheel__police/i.test(name)) return true;
  if (id === "golf") return /^(tire__New-Tyre|rim__Alloys|brake__Brake-discs|other__Wheel-nuts)$/.test(name);
  if (id === "mercedes") return /^(tire__W222 - Wheel|rim__W222 - Rims(?:#2)?|brake__W222_Disc)$/.test(name);
  if (id === "audi") return /^(tire__tire\.001|rim__RIM BRIGHT|rim__RIM DARK|carbon__carbon disk brake)$/.test(name);
  if (id === "mustang") return /^(tire__M_Tire1|rim__M_Rim[12]|brake__M_BrakePad2)$/.test(name);
  if (id === "ferrari") return /^(tire__Tire\.00[02]|rim__Rims\.000|brake__Break_Discs\.000)$/.test(name);
  if (id === "r8") return name === "tire__r8" || name === "rim__r8" || name === "rim__r8_cap" || name === "brake__r8_Disc" || /^metal_2(?:_(?:[1-5]|1[1-6]))?$/.test(mesh.name);
  if (id === "rangerover") return /^(tire__RangeRover|rim__RangeRover|brake__RangeRover_Disc)$/i.test(name);
  if (id === "sedan" || id === "offroad") return /^(tire|rim)__(sedan|offroad)$/.test(name) || /^tire_wheel_/.test(mesh.name) || /^rim_wheel_/.test(mesh.name);
  if (isQuaterniusNpc(id)) return /^(tire|rim)__/.test(name) || /^brake__.*_Disc$/.test(name) || mesh.name === "Black" || mesh.name === "Grey";
  if (id === "semi") return /^(tire__TireRubber|tire__TireTreads|chrome__Chrome|brake__semi_Disc)$/.test(name);
  if (id === "kraz") return /^(tire__tire|chrome__wheel|brake__kraz_Disc)$/.test(name);
  if (id === "challenger") {
    if (name === "tire__challenger" || name === "brake__challenger_Disc") return true;
    if (name === "rim__challenger" || name === "trim__challenger") {
      // Measure in world/root space because challenger nodes carry a root scale transform
      const bb = new THREE.Box3().setFromObject(mesh);
      if (!bb.isEmpty()) {
        const sx = bb.max.x - bb.min.x;
        const sy = bb.max.y - bb.min.y;
        const sz = bb.max.z - bb.min.z;
        const cx = (bb.max.x + bb.min.x) * 0.5;
        const cy = (bb.max.y + bb.min.y) * 0.5;
        if (name === "rim__challenger") return sy < 0.85 && sz < 0.85 && sx < 0.45 && Math.abs(cx) > 0.4;
        // Match circular brake discs (~0.38m) and wheel center caps (~0.15m) at axle height; exclude mirrors/trim
        return cy < 0.55 && sx < 0.14 && sy > 0.12 && sy < 0.46 && Math.abs(sy - sz) < 0.04 && Math.abs(cx) > 0.55;
      }
    }
    return /^Volkswagen_Touareg_Hybrid_Wheel_OBJ(?:004|007|014|015|010|011|002|005)(?:_|$)/.test(mesh.name);
  }
  return false;
}

export function rigWheels(root: THREE.Group, id: string): void {
  root.updateMatrixWorld(true);
  const meshes: THREE.Mesh[] = [];
  root.traverse((o) => {
    if ((o as THREE.Mesh).isMesh) meshes.push(o as THREE.Mesh);
  });
  const point = new THREE.Vector3();
  const truck = id === "semi" || id === "kraz";
  const qNpc = isQuaterniusNpc(id);
  if (isKenneyNpc(id)) {
    const wheelMeshes = meshes.filter((m) => /^wheel-/.test(m.name));
    for (let i = 0; i < wheelMeshes.length; i++) {
      const wm = wheelMeshes[i];
      const box = new THREE.Box3().setFromObject(wm);
      const center = box.getCenter(new THREE.Vector3());
      const radius = Math.max(0.24, (box.max.y - box.min.y) * 0.5);
      const pivot = new THREE.Group();
      pivot.name = `wheel_pivot_${i}`;
      pivot.position.copy(center);
      pivot.userData.wheelRadius = radius;
      pivot.userData.isFront = center.z < 0;
      root.add(pivot);
      pivot.attach(wm);
    }
    return;
  }
  let centers: THREE.Vector3[];
  let radii: number[];

  if (truck) {
    const axles = id === "semi" ? [-7.36, -2.985, -2.055, 6.245, 7.195] : [-2.965, 1.345, 2.865];
    const radius = id === "semi" ? 0.397 : 0.695;
    centers = axles.flatMap((z) => [-1, 1].map((side) => new THREE.Vector3(side, radius, z)));
    radii = centers.map(() => radius);
  } else {
    const bounds = Array.from({ length: 4 }, () => new THREE.Box3().makeEmpty());
    for (const mesh of meshes) {
      // Most assets tag rubber as tire__; the converted pursuit cruiser keeps tyre, steel wheel and
      // disc in one hand-named wheel__ atlas.
      if (Array.isArray(mesh.material) || !/^(tire|wheel)__/.test(mesh.material.name)) continue;
      const pos = mesh.geometry.getAttribute("position");
      if (!pos) continue;
      for (let i = 0; i < pos.count; i++) {
        point.fromBufferAttribute(pos, i).applyMatrix4(mesh.matrixWorld);
        if (qNpc) {
          if (point.y > 0.62 || Math.abs(point.x) < 0.56 || Math.abs(point.z) < 0.72) continue;
        } else {
          if (point.y > 0.85 || Math.abs(point.x) < 0.3 || Math.abs(point.z) < 0.4) continue;
        }
        bounds[(point.x > 0 ? 1 : 0) + (point.z > 0 ? 2 : 0)].expandByPoint(point);
      }
    }
    if (bounds.some((b) => b.isEmpty())) return;
    centers = bounds.map((b) => b.getCenter(new THREE.Vector3()));
    radii = bounds.map((b) => Math.max(0.22, (b.max.y - b.min.y) / 2));
  }

  const pivots = centers.map((center, i) => {
    const pivot = new THREE.Group();
    pivot.name = `wheel_pivot_${i}`;
    pivot.position.copy(center);
    pivot.userData.wheelRadius = radii[i];
    pivot.userData.isFront = center.z < 0;
    root.add(pivot);
    return pivot;
  });

  root.updateMatrixWorld(true);
  for (const mesh of meshes) {
    if (!rotates(id, mesh)) continue;
    const geometry = mesh.geometry;
    const pos = geometry.getAttribute("position");
    const index = geometry.index;
    if (!pos) continue;
    const triangles: number[][] = centers.map(() => []);
    const stationary: number[] = [];
    const mixedAudi = id === "audi" && !Array.isArray(mesh.material) && mesh.material.name === "rim__RIM DARK";
    const vertices = [new THREE.Vector3(), new THREE.Vector3(), new THREE.Vector3()];
    const count = index ? index.count : pos.count;
    for (let i = 0; i + 2 < count; i += 3) {
      let x = 0;
      let y = 0;
      let z = 0;
      const indices: number[] = [];
      for (let j = 0; j < 3; j++) {
        const n = index ? index.getX(i + j) : i + j;
        indices.push(n);
        point.fromBufferAttribute(pos, n).applyMatrix4(mesh.matrixWorld);
        vertices[j].copy(point);
        x += point.x;
        y += point.y;
        z += point.z;
      }
      let wheel = (x > 0 ? 1 : 0) + (z > 0 ? 2 : 0);
      if (truck) {
        x /= 3;
        y /= 3;
        z /= 3;
        wheel = centers.findIndex(
          (c, n) =>
            Math.sign(x) === Math.sign(c.x) &&
            Math.abs(x) > (id === "semi" ? 0.58 : 0.75) &&
            Math.hypot(y - c.y, z - c.z) < radii[n] * 1.035,
        );
      }
      if (qNpc) {
        const center = centers[wheel];
        if (
          !vertices.every(
            (v) =>
              Math.sign(v.x) === Math.sign(center.x) &&
              Math.abs(v.x) > 0.56 &&
              Math.hypot(v.y - center.y, v.z - center.z) < radii[wheel] * 1.18,
          )
        ) {
          wheel = -1;
        }
      }
      if (mixedAudi) {
        const center = centers[wheel];
        if (
          !vertices.every(
            (v) =>
              Math.sign(v.x) === Math.sign(center.x) &&
              Math.abs(v.x) > 0.65 &&
              Math.hypot(v.y - center.y, v.z - center.z) < 0.32,
          )
        ) {
          wheel = -1;
        }
      }
      (wheel < 0 ? stationary : triangles[wheel]).push(...indices);
    }
    for (let i = 0; i < centers.length; i++) {
      if (!triangles[i].length) continue;
      const partGeometry = new THREE.BufferGeometry();
      for (const name of Object.keys(geometry.attributes)) {
        partGeometry.setAttribute(name, geometry.getAttribute(name));
      }
      partGeometry.setIndex(triangles[i]);
      const part = mesh.clone(false);
      part.name = `${mesh.name}_rotating_${i}`;
      part.geometry = partGeometry;
      mesh.parent!.add(part);
      part.updateWorldMatrix(true, false);
      pivots[i].attach(part);
    }
    const empty = new THREE.BufferGeometry();
    for (const name of Object.keys(geometry.attributes)) {
      empty.setAttribute(name, geometry.getAttribute(name));
    }
    empty.setIndex(stationary);
    mesh.geometry = empty;
  }
}

export function spinWheels(
  car: THREE.Group,
  distance: number,
  steerAngle = 0,
  ackermannSteer?: readonly [number, number],
  wheelSpinDeltas?: readonly [number, number, number, number],
): void {
  const wheels = car.userData.wheels as THREE.Group[] | undefined;
  if (!wheels) return;
  for (const wheel of wheels) {
    const isFront = !!wheel.userData.isFront;
    const isLeft = wheel.position.x < 0;
    const cornerIdx = (isFront ? 0 : 2) + (isLeft ? 0 : 1);

    if (wheelSpinDeltas) {
      const dAngle = wheelSpinDeltas[cornerIdx] ?? 0;
      if (dAngle) {
        // In modelRoot space (rotated PI around Y), +forward spin is negative rotation.x
        wheel.rotation.x = (wheel.rotation.x - dAngle) % (Math.PI * 2);
      }
    } else if (distance) {
      const r = (wheel.userData.wheelRadius as number) || 0.34;
      wheel.rotation.x = (wheel.rotation.x - distance / r) % (Math.PI * 2);
    }

    if (isFront) {
      wheel.rotation.order = "YXZ";
      const s = ackermannSteer ? (isLeft ? ackermannSteer[0] : ackermannSteer[1]) : steerAngle;
      wheel.rotation.y = s;
    }
  }
}

/** Adjusts each wheel pivot vertically in modelRoot space to stay planted during suspension heave/pitch/roll & droop in mid-air. */
export function applyWheelSuspension(
  car: THREE.Group,
  offsets: readonly [number, number, number, number],
): void {
  const wheels = car.userData.wheels as THREE.Group[] | undefined;
  if (!wheels) return;
  for (const wheel of wheels) {
    if (wheel.userData.restY === undefined) {
      wheel.userData.restY = wheel.position.y;
    }
    const isFront = !!wheel.userData.isFront;
    const isLeft = wheel.position.x < 0;
    const cornerIdx = (isFront ? 0 : 2) + (isLeft ? 0 : 1);
    wheel.position.y = (wheel.userData.restY as number) + offsets[cornerIdx];
  }
}
