/* Display-only smoothing (brief: "hold a displayed status for 1 s before showing a lower one").
 * The status the channels report flickers around a limit (tacho noise moves v_est across it from frame to frame); the DMI
 * shows the highest value seen in the last holdMs, so a rise is shown at once and a fall only after holdMs. This never
 * touches what Rakshak commands, only what the screen shows. */
export class HoldDown {
  private samples: { t: number; v: number }[] = [];
  constructor(private readonly holdMs = 1000) {}

  push(value: number, nowMs: number): number {
    this.samples.push({ t: nowMs, v: value });
    while (this.samples.length > 1 && this.samples[0] && nowMs - this.samples[0].t > this.holdMs) this.samples.shift();
    let m = value;
    for (const s of this.samples) if (s.v > m) m = s.v;
    return m;
  }

  reset(): void {
    this.samples = [];
  }
}
