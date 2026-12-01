import { useMemo } from "react";

/**
 * Blood on the player's own view.
 *
 * Drawn once into a canvas (spatter concentrated at the edges, a few runs crawling down from the
 * top, and a smear wherever a round caught him close) and referenced as a data URL, so there is no
 * asset to ship and the pattern is generated at the same resolution the screen needs.
 */
function paintBlood(seed: number, density: number): string {
  const W = 1280;
  const H = 720;
  const c = document.createElement("canvas");
  c.width = W;
  c.height = H;
  const g = c.getContext("2d");
  if (!g) return "";
  let s = seed;
  const rnd = () => {
    s = (s * 1664525 + 1013904223) % 4294967296;
    return s / 4294967296;
  };

  const blob = (x: number, y: number, r: number, alpha: number) => {
    const grd = g.createRadialGradient(x, y, r * 0.1, x, y, r);
    grd.addColorStop(0, `rgba(122,8,12,${alpha})`);
    grd.addColorStop(0.55, `rgba(92,6,10,${alpha * 0.7})`);
    grd.addColorStop(1, "rgba(60,4,7,0)");
    g.fillStyle = grd;
    g.beginPath();
    g.ellipse(x, y, r, r * (0.7 + rnd() * 0.6), rnd() * Math.PI, 0, Math.PI * 2);
    g.fill();
  };

  // edge spatter: heavy at the corners and along the sides
  const n = Math.round(26 * density);
  for (let i = 0; i < n; i++) {
    const edge = rnd();
    let x: number;
    let y: number;
    if (edge < 0.45) {
      // left or right band
      x = rnd() < 0.5 ? rnd() * W * 0.22 : W - rnd() * W * 0.22;
      y = rnd() * H;
    } else if (edge < 0.75) {
      x = rnd() * W;
      y = rnd() < 0.5 ? rnd() * H * 0.2 : H - rnd() * H * 0.22;
    } else {
      // corner clusters
      x = rnd() < 0.5 ? rnd() * W * 0.3 : W - rnd() * W * 0.3;
      y = rnd() < 0.5 ? rnd() * H * 0.3 : H - rnd() * H * 0.3;
    }
    blob(x, y, 26 + rnd() * 78, 0.35 + rnd() * 0.45);
    // droplets thrown inward
    for (let d = 0; d < 7; d++) {
      const ang = rnd() * Math.PI * 2;
      const dist = 30 + rnd() * 150;
      blob(x + Math.cos(ang) * dist, y + Math.sin(ang) * dist * 0.8, 3 + rnd() * 12, 0.2 + rnd() * 0.4);
    }
  }

  // runs crawling down from the top of the frame
  for (let i = 0; i < Math.round(7 * density); i++) {
    const x = W * (0.06 + rnd() * 0.88);
    const len = H * (0.15 + rnd() * 0.45);
    const w = 3 + rnd() * 9;
    const grd = g.createLinearGradient(x, 0, x, len);
    grd.addColorStop(0, "rgba(96,6,10,0.85)");
    grd.addColorStop(0.6, "rgba(80,5,9,0.55)");
    grd.addColorStop(1, "rgba(60,4,7,0)");
    g.fillStyle = grd;
    g.beginPath();
    g.moveTo(x, 0);
    g.bezierCurveTo(x - w, len * 0.35, x + w, len * 0.7, x, len);
    g.lineTo(x + w * 0.7, len);
    g.bezierCurveTo(x + w * 1.4, len * 0.7, x + w * 0.4, len * 0.35, x + w * 0.7, 0);
    g.closePath();
    g.fill();
    blob(x + w * 0.3, len, w * 1.6, 0.5);
  }
  return c.toDataURL();
}

export function BloodOverlay({ blood, hitFlash }: { blood: number; hitFlash: number }) {
  const base = useMemo(() => paintBlood(1337, 1), []);
  const extra = useMemo(() => paintBlood(90210, 0.55), []);
  if (blood <= 0.02 && hitFlash <= 0.02) return null;
  const level = Math.min(1, blood);
  return (
    <div className="pointer-events-none fixed inset-0 z-[9] overflow-hidden">
      <img
        src={base}
        alt=""
        className="absolute inset-0 h-full w-full select-none object-cover"
        style={{ opacity: Math.min(0.92, level * 0.9), mixBlendMode: "multiply" }}
        draggable={false}
      />
      <img
        src={extra}
        alt=""
        className="absolute inset-0 h-full w-full select-none object-cover"
        style={{
          opacity: Math.min(0.6, level * 0.55 + hitFlash * 0.35),
          transform: "scaleX(-1) translateY(-2%)",
          mixBlendMode: "multiply",
        }}
        draggable={false}
      />
    </div>
  );
}
