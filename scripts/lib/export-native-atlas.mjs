import fs from "node:fs";
import path from "node:path";
import { Box3, Object3D, Vector3 } from "three";

// Read just the GLB JSON chunk. Model-space bounds, including node transforms,
// let the native atlas apply the same uniform fit as the world renderer.
function houseSpan(file) {
  const b = fs.readFileSync(path.join("public/models", file));
  const g = JSON.parse(b.toString("utf8", 20, 20 + b.readUInt32LE(12)));
  const bounds = new Box3();
  const walk = (index, parent) => {
    const n = g.nodes[index], o = new Object3D();
    if (n.matrix) { o.matrix.fromArray(n.matrix); o.matrixAutoUpdate = false; }
    else {
      if (n.translation) o.position.fromArray(n.translation);
      if (n.rotation) o.quaternion.fromArray(n.rotation);
      if (n.scale) o.scale.fromArray(n.scale);
    }
    parent.add(o); o.updateWorldMatrix(true, false);
    for (const p of g.meshes?.[n.mesh]?.primitives ?? []) {
      const a = g.accessors[p.attributes.POSITION];
      if (a.min && a.max) bounds.union(new Box3(new Vector3(...a.min), new Vector3(...a.max)).applyMatrix4(o.matrixWorld));
    }
    for (const i of n.children ?? []) walk(i, o);
  };
  for (const i of g.scenes[g.scene ?? 0].nodes) walk(i, new Object3D());
  return bounds.getSize(new Vector3()).toArray().map(v => +v.toFixed(5));
}

export function exportAtlasSurvey(outDir, chunks, grammar, placements, roads) {
  const houses = placements.filter(p => p.file.startsWith("houses/") && p.fit);
  const houseSpans = Object.fromEntries([...new Set(houses.map(p => p.file))].sort().map(f => [f, houseSpan(f)]));
  const known = [...grammar, ...houses];
  const landmarks = [];
  for (const c of chunks) for (const m of c.lodGroup.children) {
    if (!m.userData.atlasBuilding) continue;
    const {width:w, height:h, depth:d} = m.geometry.parameters;
    const {x,y,z} = m.position, base = y-h/2;
    if (known.some(p => Math.hypot(x-p.x,z-p.z)<1.5 && Math.abs(p.y-base)<3)) continue;
    landmarks.push([x,base,z,w,h,d,m.rotation.y].map(v => +v.toFixed(4)));
  }
  // The main spline manifest stops at the kerbs. Export the real one-way
  // circulation lanes and their authored entries, not a proximity shortcut.
  const roundabouts = roads.getNodes().filter(n => n.kind === "roundabout").map(n => {
    const lane = roads.getLane(`roundabout:${n.id}`);
    const ends = [];
    for (const {spec} of roads.getSegments()) {
      if (spec.startNodeId === n.id) ends.push([spec.id, false]);
      if (spec.endNodeId === n.id) ends.push([spec.id, true]);
    }
    return {id: n.id, ends, samples: lane.samples.map(p => [p.x,p.y,p.z].map(v => +v.toFixed(3)))};
  });
  fs.writeFileSync(path.join(outDir,"westgate_atlas.json"), JSON.stringify({landmarks, houseSpans, roundabouts})+"\n");
}
