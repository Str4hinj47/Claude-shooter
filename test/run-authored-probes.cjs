/**
 * Headless runner for the two authored-building probes.
 *
 *   asset  -> test/authored-building-probe.html : the eight GLBs in isolation (footprint, centre,
 *             base, triangles, PBR maps, texture size)
 *   city   -> test/authored-city-probe.html     : the downtown district built without booting the
 *             game (real road network + chunk dispatcher, stub chunks), per-site integration
 *
 *   npx vite --host 0.0.0.0 --port 5173 &
 *   node test/run-authored-probes.cjs asset
 *   node test/run-authored-probes.cjs city
 *   node test/run-authored-probes.cjs city "night=1"                     # adds the glow checks
 *   node test/run-authored-probes.cjs city "site=city_hall&dist=34&eye=10" city_hall.png
 *
 * Exit code is 0 only when every assertion passes.
 */
const path = require("path");
const Chromium = require("@sparticuz/chromium").default;
const puppeteer = require("puppeteer-core");

const PAGES = { asset: "authored-building-probe.html", city: "authored-city-probe.html" };

const which = process.argv[2] ?? "asset";
const page = PAGES[which];
if (!page) {
  console.error(`unknown probe "${which}" — expected one of: ${Object.keys(PAGES).join(", ")}`);
  process.exit(2);
}
const query = process.argv[3] ?? "";
const shot = process.argv[4] ?? null;
const base = process.env.PROBE_BASE ?? "http://127.0.0.1:5173";

(async () => {
  const browser = await puppeteer.launch({
    executablePath: await Chromium.executablePath(),
    args: [...Chromium.args, "--no-sandbox", "--enable-unsafe-swiftshader", "--disable-dev-shm-usage"],
    defaultViewport: { width: 1100, height: 660 },
    headless: true,
    protocolTimeout: 300000,
  });
  const tab = await browser.newPage();
  const errors = [];
  tab.on("pageerror", (e) => errors.push(e.message.slice(0, 300)));
  tab.on("console", (m) => {
    if (m.type() === "error") errors.push(`console: ${m.text().slice(0, 200)}`);
  });

  await tab.goto(`${base}/test/${page}?${query}&t=${Date.now()}`, { waitUntil: "load", timeout: 240000 });
  try {
    await tab.waitForFunction("window.__ready===true", { timeout: 240000 });
  } catch {
    console.log(`TIMEOUT after 240 s${errors.length ? ` — ${errors[0]}` : ""}`);
    await browser.close();
    process.exit(1);
  }

  const result = await tab.evaluate(() => {
    const p = window.__probe;
    return {
      pass: p.pass,
      fail: p.fail,
      rows: p.rows ?? [],
      extra: { chunks: p.chunkCount, profile: p.profile, houseGlbs: p.maxHouseGlbs },
      fails: p.checks.filter((c) => !c.pass).map((c) => `${c.site}:${c.name}:${c.detail}`),
    };
  });

  const extra = Object.entries(result.extra)
    .filter(([, v]) => v !== undefined)
    .map(([k, v]) => `${k} ${v}`)
    .join(", ");
  console.log(`${which} ${result.pass}/${result.pass + result.fail}${extra ? ` (${extra})` : ""}`);
  if (result.fails.length) console.log(`FAILS\n  ${result.fails.join("\n  ")}`);
  for (const row of result.rows) console.log(`ROW ${JSON.stringify(row)}`);
  if (errors.length) console.log(`page errors: ${errors.slice(0, 3).join(" | ")}`);

  if (shot) {
    await new Promise((r) => setTimeout(r, 500));
    await tab.screenshot({ path: path.resolve(shot) });
  }
  await browser.close();
  process.exit(result.fail === 0 && errors.length === 0 ? 0 : 1);
})().catch((e) => {
  console.error(`FATAL ${e.message}`);
  process.exit(1);
});
