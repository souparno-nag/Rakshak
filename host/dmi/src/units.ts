export const KMH = 3.6;                       // m/s to km/h
export const kmh = (mps: number): number => mps * KMH;
export const fmt0 = (x: number | null | undefined): string => (x == null || !Number.isFinite(x) ? "--" : x.toFixed(0));
export const fmt1 = (x: number | null | undefined): string => (x == null || !Number.isFinite(x) ? "--" : x.toFixed(1));
export const fmtKmh = (mps: number | null | undefined): string => (mps == null || !Number.isFinite(mps) ? "--" : (mps * KMH).toFixed(0));
export const fmtDist = (m: number | null | undefined): string => {
  if (m == null || !Number.isFinite(m)) return "--";
  return m >= 1000 ? `${(m / 1000).toFixed(2)} km` : `${Math.max(0, m).toFixed(0)} m`;
};
export const clamp = (x: number, lo: number, hi: number): number => Math.min(hi, Math.max(lo, x));
/* Last n hex digits of a 16-digit digest. */
export const tail = (hex: string | undefined, n = 8): string => (hex ? hex.slice(-n) : "--------");
export const clock = (t: number): string => {
  const m = Math.floor(t / 60);
  return `${m}:${(t - m * 60).toFixed(1).padStart(4, "0")}`;
};
