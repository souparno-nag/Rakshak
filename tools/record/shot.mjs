// usage: node shot.mjs <out.png> [wait_s]   one full-size screenshot of the DMI (headless Chromium, 1920x1080)
import { chromium } from "playwright";
const [out, waitS = "0"] = process.argv.slice(2);
const b = await chromium.launch();
const ctx = await b.newContext({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 1 });
const p = await ctx.newPage();
const msgs = [];
p.on("console", (m) => msgs.push(`${m.type()}: ${m.text()}`));
p.on("pageerror", (e) => msgs.push(`pageerror: ${e.message}`));
await p.goto("http://localhost:5173/");
await p.waitForTimeout(Number(waitS) * 1000);
await p.screenshot({ path: out });
console.log(JSON.stringify(await p.evaluate(() => ({ w: innerWidth, h: innerHeight, dpr: devicePixelRatio, sw: document.documentElement.scrollWidth, sh: document.documentElement.scrollHeight, zoom: visualViewport?.scale }))));
console.log(msgs.slice(0, 8).join("\n") || "(no console messages)");
await b.close();
