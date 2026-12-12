/* The warning chime (brief 16: WaS is orange plus a chime). Browsers only allow audio after a click or key press anywhere
 * on the page, so the first chime before that is silently skipped. */
let ctx: AudioContext | null = null;
let lastMs = 0;
export let muted = false;
export const setMuted = (m: boolean): void => { muted = m; };

export function chime(): void {
  const now = performance.now();
  if (muted || now - lastMs < 1500) return;
  lastMs = now;
  try {
    ctx ??= new AudioContext();
    if (ctx.state === "suspended") void ctx.resume();
    for (const [i, f] of [880, 660, 880].entries()) {
      const o = ctx.createOscillator(), g = ctx.createGain();
      o.frequency.value = f;
      g.gain.value = 0.08;
      o.connect(g).connect(ctx.destination);
      const t0 = ctx.currentTime + i * 0.18;
      o.start(t0);
      o.stop(t0 + 0.12);
    }
  } catch {
    /* no audio available */
  }
}
