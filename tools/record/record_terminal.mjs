// Records terminal.mp4: a 25 s clip of a terminal-style page that types real commands and reveals their real output, line by line.
// usage: node record_terminal.mjs        Env: OUT (default ~/Videos/rakshak), TARGET (not used: the VM output was captured earlier into <OUT>/terminal_capture/)
// Every line of output comes from a file: the VM's output of the exact command (captured over ssh into terminal_capture/*.txt, the "[exit N]"
// trailer of the capture is dropped) and, for the last block, the lines 73-82 of docs/RESULTS.md read from the repo now. Nothing is typed in by hand.
import { chromium } from "playwright";
import { spawnSync } from "node:child_process";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";

const HERE = path.dirname(new URL(import.meta.url).pathname);
const OUT = process.env.OUT ?? path.join(os.homedir(), "Videos/rakshak");
const CAP = path.join(OUT, "terminal_capture");
const RESULTS = path.join(HERE, "../../docs/RESULTS.md");
const TOTAL_MS = 25000;        // the clip's length
const CLOSE_LAG_MS = 150;      // Playwright keeps recording about this long while the context closes (measured: video 24.33 s after a 24.2 s script)
const cap = (n) => fs.readFileSync(path.join(CAP, n), "utf8").split("\n").filter((l) => !/^\[exit \d+\]$/.test(l)).join("\n").replace(/\n+$/, "").split("\n");
const results = fs.readFileSync(RESULTS, "utf8").split("\n").slice(72, 82);   // lines 73-82: the SLM campaign table
if (!/^\| Fault \|/.test(results[0]) || !/kill braked/.test(results[9])) throw new Error("docs/RESULTS.md: lines 73-82 are not the campaign table any more");
const BIN = "/data/rakshak/bin";

// the blocks: [prompt, command, output lines, font size px]
const blocks = [
  [["# ", "ls -l /dev/rakshak", cap("1a_ls.txt"), 30], ["# ", "on -T atp_t -u 1002:1002 ls -l /dev/rakshak", cap("1b_ls_atp.txt"), 30]],
  [["# ", "on -T sim_t -u 1001:1001 cat /dev/rakshak/brake", cap("2b_cat.txt"), 30],
   ["# ", `on -T sim_t -u 1001:1001 ${BIN}/probe /dev/rakshak/brake`, cap("2a_sim.txt"), 27],
   ["# ", `on -T atp_t -u 1001:1001 ${BIN}/probe /dev/rakshak/brake`, cap("2c_atp.txt"), 27]],
  [["# ", `${BIN}/faultctl status`, cap("3_status.txt"), 28]],
  [["$ ", "sed -n '73,82p' docs/RESULTS.md", results, 22]],
];
// sanity: the captured commands are the ones displayed (the capture files were written by the commands listed in the brief of this take)
const commandsShown = blocks.flat().map((b) => `${b[0]}${b[1]}`);

// timeline (ms): typing 22 ms/char, 110 ms/line of output (table 160 ms), 450 ms after a command, the rest of the time is split into holds after each block
const TYPE = 22, LINE = 110, TABLE_LINE = 160, AFTER = 450, START = 500;
let used = START;
for (const bl of blocks) for (const [, cmd, lines, fs_] of bl) used += cmd.length * TYPE + 300 + lines.length * (fs_ === 22 ? TABLE_LINE : LINE) + AFTER;
const budget = TOTAL_MS - CLOSE_LAG_MS - used;                      // time left for holds
const holds = [0.22, 0.30, 0.20, 0.28].map((f) => Math.round(budget * f));   // after block 1..4 (the last is the final hold on the table)

const page_html = `<!doctype html><html><head><meta charset="utf-8"><style>
html,body{margin:0;height:100%;background:#0b0f14;color:#d5dde8;font-family:'JetBrains Mono','DejaVu Sans Mono',monospace}
#t{box-sizing:border-box;padding:56px 72px;white-space:pre;overflow:hidden;height:100%;line-height:1.38}
.p{color:#7ee787}.c{color:#ffffff}.o{color:#c9d3df}.cur{display:inline-block;width:.6em;background:#d5dde8;animation:b 1s steps(1) infinite}
@keyframes b{50%{opacity:0}}
</style></head><body><div id="t"></div><script>
const el=document.getElementById('t');
const esc=s=>s.replace(/&/g,'&amp;').replace(/</g,'&lt;');
const sleep=ms=>new Promise(r=>setTimeout(r,ms));
window.play=async(blocks,holds,T)=>{
  await sleep(T.start);
  for(let b=0;b<blocks.length;b++){
    el.innerHTML='';
    for(const [prompt,cmd,lines,size] of blocks[b]){
      el.style.fontSize=size+'px';
      const line=document.createElement('div'); line.innerHTML='<span class="p">'+esc(prompt)+'</span><span class="c"></span><span class="cur">&nbsp;</span>'; el.appendChild(line);
      const c=line.querySelector('.c');
      for(const ch of cmd){c.textContent+=ch;await sleep(T.type);}
      await sleep(300); line.querySelector('.cur').remove();
      for(const l of lines){const d=document.createElement('div');d.className='o';d.innerHTML=esc(l)||'&nbsp;';el.appendChild(d);await sleep(size===22?T.tableLine:T.line);}
      await sleep(T.after);
      const last=blocks[b][blocks[b].length-1]; if(!(lines===last[2])){}
    }
    await sleep(holds[b]);
  }
};
</script></body></html>`;

fs.mkdirSync(OUT, { recursive: true });
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "rkterm-"));
const browser = await chromium.launch();
const ctx = await browser.newContext({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 1, recordVideo: { dir: tmp, size: { width: 1920, height: 1080 } } });
const t0 = Date.now();
const page = await ctx.newPage();
await page.setContent(page_html);
await page.evaluate(([b, h, T]) => window.play(b, h, T), [blocks, holds, { start: START, type: TYPE, line: LINE, tableLine: TABLE_LINE, after: AFTER }]);
const playedMs = Date.now() - t0;
const wait = TOTAL_MS - CLOSE_LAG_MS - (Date.now() - t0);
if (wait > 0) await new Promise((r) => setTimeout(r, wait));
await ctx.close();
const vpath = await page.video().path();
await browser.close();
const webm = path.join(OUT, "terminal.webm");
fs.renameSync(vpath, webm);
const mp4 = path.join(OUT, "terminal.mp4");
const r = spawnSync("ffmpeg", ["-v", "error", "-y", "-i", webm, "-vf", "fps=30", "-c:v", "libx264", "-crf", "18", "-preset", "medium", "-pix_fmt", "yuv420p", "-r", "30", "-an", mp4]);
if (r.status !== 0) throw new Error(r.stderr.toString());
const dur = Number(spawnSync("ffprobe", ["-v", "error", "-show_entries", "format=duration", "-of", "default=nw=1:nk=1", mp4]).stdout.toString());
fs.writeFileSync(path.join(OUT, "terminal_sources.json"), JSON.stringify({
  note: "Every output line shown in terminal.mp4 is real: VM output captured over ssh into terminal_capture/<file> by running the command shown, and lines 73-82 of docs/RESULTS.md from the repo. The prompts '# ' (root on the target) and '$ ' (the repo on the host) are decoration.",
  target: "172.31.1.190 (QNX 8.0, secure image, policy id e846bbf5), system running spad under SLM at the time of capture",
  duration_s: dur, play_ms: playedMs,
  blocks: [["ls -l /dev/rakshak", "terminal_capture/1a_ls.txt"], ["on -T atp_t -u 1002:1002 ls -l /dev/rakshak", "terminal_capture/1b_ls_atp.txt"],
    ["on -T sim_t -u 1001:1001 cat /dev/rakshak/brake", "terminal_capture/2b_cat.txt"], [`on -T sim_t -u 1001:1001 ${BIN}/probe /dev/rakshak/brake`, "terminal_capture/2a_sim.txt"],
    [`on -T atp_t -u 1001:1001 ${BIN}/probe /dev/rakshak/brake`, "terminal_capture/2c_atp.txt"], [`${BIN}/faultctl status`, "terminal_capture/3_status.txt"],
    ["sed -n '73,82p' docs/RESULTS.md", "docs/RESULTS.md lines 73-82 (campaign under SLM, N=10, secure image)"]],
}, null, 2));
console.log(`terminal.mp4 ${dur.toFixed(2)} s (the page script took ${(playedMs / 1000).toFixed(1)} s); commands shown:\n  ${commandsShown.join("\n  ")}`);
