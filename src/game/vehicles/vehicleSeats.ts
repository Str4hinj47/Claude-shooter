/* ------------------------------------------------------------------ */
/*  Seat geometry: where a body goes when it gets into a car           */
/*                                                                     */
/*  Vehicle wrapper space: +Z is forward, +Y up. The driver's door     */
/*  sits at negative X (that is how both the Mercedes and the police   */
/*  cruiser GLBs are authored — `door_fl` and the wrapper's           */
/*  `driverDoor` both live at x < 0). Anchors come back in world space */
/*  so any rig can be posed into them regardless of whose car it is.   */
/* ------------------------------------------------------------------ */
import * as THREE from "three";
import type { MountAnchors } from "../../character/VehicleMotion";
import type { DriveableVehicle } from "../city/VehicleSystem";

export interface SeatCar {
  group: THREE.Group;
  modelRoot: THREE.Group | null;
  pos: THREE.Vector3;
  yaw: number;
  width: number;
  length: number;
  height: number;
}

const _p = new THREE.Vector3();
const _box = new THREE.Box3();

/** car-local → world using the wrapper's yaw only (the car body may also pitch; seats follow yaw) */
function toWorld(car: SeatCar, x: number, y: number, z: number, out: THREE.Vector3): THREE.Vector3 {
  const fwdX = Math.sin(car.yaw);
  const fwdZ = Math.cos(car.yaw);
  const leftX = Math.cos(car.yaw);
  const leftZ = -Math.sin(car.yaw);
  return out.set(
    car.pos.x + leftX * x + fwdX * z,
    car.pos.y + y,
    car.pos.z + leftZ * x + fwdZ * z,
  );
}

function worldToLocal(car: SeatCar, p: THREE.Vector3, out: THREE.Vector3): THREE.Vector3 {
  const dx = p.x - car.pos.x;
  const dz = p.z - car.pos.z;
  const fwdX = Math.sin(car.yaw);
  const fwdZ = Math.cos(car.yaw);
  const leftX = Math.cos(car.yaw);
  const leftZ = -Math.sin(car.yaw);
  return out.set(dx * leftX + dz * leftZ, p.y - car.pos.y, dx * fwdX + dz * fwdZ);
}

/** adapt a game vehicle to the geometry this module needs */
export function seatCarOf(v: DriveableVehicle): SeatCar {
  return {
    group: v.group,
    modelRoot: v.modelRoot,
    pos: v.pos,
    yaw: v.yaw,
    width: v.width,
    length: v.length,
    height: v.height,
  };
}

/** door geometry in car-local space, cached so a moving car does not re-measure every frame */
export interface DoorLocal {
  cx: number;
  cz: number;
  minZ: number;
  maxZ: number;
  top: number;
  side: number;
}

/** the driver's door bounding box in car-local space (falls back to a conventional guess) */
export function doorLocalFor(car: SeatCar): DoorLocal | null {
  const door = car.modelRoot?.userData?.driverDoor as THREE.Object3D | undefined;
  if (!door) return null;
  // measure the door shut: an already-open door would drag the seat outward with it
  const doorYaw = door.rotation.y;
  door.rotation.y = 0;
  car.group.updateMatrixWorld(true);
  _box.setFromObject(door);
  door.rotation.y = doorYaw;
  car.group.updateMatrixWorld(true);
  if (_box.isEmpty()) return null;
  const c = new THREE.Vector3();
  _box.getCenter(c);
  worldToLocal(car, c, _p);
  const min = worldToLocal(car, new THREE.Vector3(_box.min.x, _box.max.y, _box.min.z), new THREE.Vector3());
  const max = worldToLocal(car, new THREE.Vector3(_box.max.x, _box.max.y, _box.max.z), new THREE.Vector3());
  return {
    cx: _p.x,
    cz: _p.z,
    minZ: Math.min(min.z, max.z),
    maxZ: Math.max(min.z, max.z),
    top: _box.max.y - car.pos.y,
    side: Math.sign(_p.x) || -1,
  };
}

/**
 * Driver's seat, feet, wheel and door — derived from the model's own door node when the GLB
 * exposes one, otherwise from the bounding dimensions.
 */
export function driverAnchors(car: SeatCar, out?: MountAnchors, cachedDoor?: DoorLocal | null): MountAnchors {
  const a: MountAnchors =
    out ??
    ({
      hip: new THREE.Vector3(),
      footL: new THREE.Vector3(),
      footR: new THREE.Vector3(),
      handL: new THREE.Vector3(),
      handR: new THREE.Vector3(),
      doorOut: new THREE.Vector3(),
      doorIn: new THREE.Vector3(),
      seatRoot: new THREE.Vector3(),
      handle: new THREE.Vector3(),
      yaw: 0,
      roofY: 0,
    } satisfies MountAnchors);

  const door = cachedDoor !== undefined ? cachedDoor : doorLocalFor(car);
  const side = door?.side ?? -1;
  const doorX = door ? door.cx : side * car.width * 0.44;
  const doorZ = door ? door.cz : car.length * 0.09;
  const hingeZ = door ? door.maxZ : doorZ + 0.5;

  // sit one hip-width inboard of the door skin and a hand's width behind the door's middle
  const seatX = doorX - side * 0.47;
  const seatZ = doorZ - 0.2;
  const hipY = THREE.MathUtils.clamp(car.height * 0.365, 0.46, 0.75);
  const floorY = 0.1;

  toWorld(car, seatX, hipY, seatZ, a.hip);
  toWorld(car, seatX + 0.17, floorY, seatZ + 0.56, a.footL);
  toWorld(car, seatX - 0.17, floorY, seatZ + 0.56, a.footR);
  // wheel rim: hands a hand-width apart, level with the wheel's upper quadrant
  toWorld(car, seatX + 0.2, hipY + 0.27, seatZ + 0.55, a.handL);
  toWorld(car, seatX - 0.2, hipY + 0.27, seatZ + 0.55, a.handR);
  toWorld(car, seatX, 0, seatZ, a.seatRoot);
  toWorld(car, doorX + side * 0.62, 0, seatZ + 0.05, a.doorOut);
  toWorld(car, doorX - side * 0.1, hipY + 0.45, doorZ, a.doorIn);
  toWorld(car, doorX - side * 0.05, Math.min(hipY + 0.42, (door?.top ?? 1.0) - 0.3), hingeZ - 0.95, a.handle);
  a.yaw = car.yaw;
  a.roofY = car.pos.y + car.height;
  return a;
}

/** passenger side, used when a second body climbs in beside the driver (police crews) */
export function passengerAnchors(car: SeatCar, out?: MountAnchors, cachedDoor?: DoorLocal | null): MountAnchors {
  const a = driverAnchors(car, out, cachedDoor);
  const leftX = Math.cos(car.yaw);
  const leftZ = -Math.sin(car.yaw);
  const mirror = (v: THREE.Vector3) => {
    const rx = v.x - car.pos.x;
    const rz = v.z - car.pos.z;
    const along = rx * leftX + rz * leftZ;
    v.x -= 2 * along * leftX;
    v.z -= 2 * along * leftZ;
    return v;
  };
  mirror(a.hip);
  mirror(a.footL);
  mirror(a.footR);
  mirror(a.handL);
  mirror(a.handR);
  mirror(a.seatRoot);
  mirror(a.doorOut);
  mirror(a.doorIn);
  mirror(a.handle);
  return a;
}

/**
 * Passenger in a crew car (police cruiser): sits on the near side but still leaves through the
 * driver's door, the way a stopped crew actually spills out.
 */
export function crewPassengerAnchors(car: SeatCar, out?: MountAnchors, cachedDoor?: DoorLocal | null): MountAnchors {
  const a = driverAnchors(car, out, cachedDoor);
  const leftX = Math.cos(car.yaw);
  const leftZ = -Math.sin(car.yaw);
  const mirror = (v: THREE.Vector3) => {
    const rx = v.x - car.pos.x;
    const rz = v.z - car.pos.z;
    const along = rx * leftX + rz * leftZ;
    v.x -= 2 * along * leftX;
    v.z -= 2 * along * leftZ;
    return v;
  };
  mirror(a.hip);
  mirror(a.footL);
  mirror(a.footR);
  mirror(a.handL);
  mirror(a.handR);
  mirror(a.seatRoot);
  // stand a step behind the driver so two officers do not end up in the same spot
  const backX = Math.sin(car.yaw) * 0.62;
  const backZ = Math.cos(car.yaw) * 0.62;
  a.doorOut.x -= backX;
  a.doorOut.z -= backZ;
  a.doorIn.x -= backX * 0.5;
  a.doorIn.z -= backZ * 0.5;
  return a;
}

/** standing point on the pavement where the body ends up after getting out */
export function exitPointFor(car: SeatCar, out: THREE.Vector3, cachedDoor?: DoorLocal | null): THREE.Vector3 {
  const door = cachedDoor !== undefined ? cachedDoor : doorLocalFor(car);
  const side = door?.side ?? -1;
  const x = door ? door.cx + side * 0.95 : side * (car.width * 0.5 + 0.95);
  const z = door ? door.cz - 0.2 : car.length * 0.09;
  return toWorld(car, x, 0, z, out);
}

/** where the door shell should be when fully open (matches ModelLibrary's 62°) */
export const DOOR_MAX_RAD = (62 * Math.PI) / 180;
