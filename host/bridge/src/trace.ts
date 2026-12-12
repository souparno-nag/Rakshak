/* The speed trace of the current run, kept by the bridge so a browser that opens (or reloads) mid-run can draw the whole
 * distance-speed graph. Same decimation as the DMI: a point when the train moved 3 m, changed speed 0.3 m/s or a second passed. */
export type TracePoint = [t: number, pos: number, v: number];

const TICK_RE = /^\{"type":"tick","t":(-?[\d.]+),.*?"trainA":\{"front":(-?[\d.]+),"rear":-?[\d.]+,"v":(-?[\d.]+)/;

export class Trace {
  private pts: TracePoint[] = [];
  constructor(private readonly max = 20000) {}

  /* Feed a raw tick line. Returns true if it was a tick with a train. */
  push(line: string): boolean {
    const m = TICK_RE.exec(line);
    if (!m) return false;
    const p: TracePoint = [Number(m[1]), Number(m[2]), Number(m[3])];
    const last = this.pts[this.pts.length - 1];
    if (last && p[0] < last[0] - 0.5) this.pts = [];          // simulation time went backwards: a new run
    const h = this.pts[this.pts.length - 1];
    if (!h || Math.abs(p[1] - h[1]) >= 3 || Math.abs(p[2] - h[2]) >= 0.3 || p[0] - h[0] >= 1) {
      this.pts.push(p);
      if (this.pts.length > this.max) this.pts.splice(0, this.pts.length - this.max);
    }
    return true;
  }

  get length(): number { return this.pts.length; }
  message(): string { return JSON.stringify({ type: "history", points: this.pts }); }
}
