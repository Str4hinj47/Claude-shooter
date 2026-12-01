/* Model roster probe: renders a row of vehicle GLBs straight from public/models so
   silhouette/detail can be reviewed without booting the whole city.
   Usage: node test/model-probe.mjs "golf,rangerover,mercedes" out.png   (dev server on :5173) */
import puppeteer from "puppeteer-core";
import chromium from "@sparticuz/chromium";

const models = process.argv[2] || "golf,rangerover,mercedes,challenger,kraz";
const out = process.argv[3] || "test/shots/model-probe.png";
const shadows = process.env.SHADOWS ?? "1";
const dist = process.env.DIST ?? "9";

const browser = await puppeteer.launch({
  executablePath: await chromium.executablePath(),
  args: [
    ...chromium.args,
    "--no-sandbox",
    "--enable-unsafe-swiftshader",
    "--use-gl=angle",
    "--use-angle=swiftshader",
    "--disable-dev-shm-usage",
  ],
  defaultViewport: { width: 1400, height: 720 },
  headless: true,
});
const page = await browser.newPage();
page.on("pageerror", (e) => console.log("[pageerror]", e.message.slice(0, 200)));
const url =
  `http://127.0.0.1:5173/test/model-probe.html?models=${models}` +
  `&shadows=${shadows === "1" ? "1" : "0"}&dist=${dist}`;
await page.goto(url, { waitUntil: "load", timeout: 180000 });
await page.waitForFunction("window.__ready === true", { timeout: 180000 });
await new Promise((r) => setTimeout(r, 2000));
console.log(await page.evaluate(() => document.getElementById("tag").textContent));
await page.screenshot({ path: out });
console.log("wrote", out);
await browser.close();
