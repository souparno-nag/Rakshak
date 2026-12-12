import { colour, font, status as statusTok } from "../tokens";
import { clamp, fmtDist } from "../units";

const MAX_M = 4000;
const MARKS = [0, 100, 250, 500, 1000, 2000, 4000];
const frac = (d: number): number => Math.sqrt(clamp(d, 0, MAX_M) / MAX_M);        // square-root scale: the last metres get the room

export interface TargetDistanceProps {
  dist: number | null;      // m to the target (EOA or speed drop), null = no target
  label: string;            // "STOP at S2", "75 km/h", ...
  status: number;
  dim?: boolean;
}

/* Horizontal bar: full at 4 km, shrinks toward the target; the number is the exact distance. */
export function TargetDistance({ dist, label, status, dim }: TargetDistanceProps) {
  const col = statusTok.colours[status] ?? colour.statusNoS;
  const W = 520, H = 64, x0 = 8, w = W - 16;
  const f = dist == null ? 0 : frac(dist);
  return (
    <svg viewBox={`0 0 ${W} ${H + 40}`} role="img" aria-label={`Distance to target ${fmtDist(dist)}`} style={{ width: "100%", opacity: dim ? 0.5 : 1 }}>
      <text x={x0} y={22} fill={colour.textMuted} fontSize={font.small}>TARGET</text>
      <text x={x0 + 64} y={22} fill={colour.text} fontSize={font.base} fontWeight={font.weightBold}>{label}</text>
      <text x={W - 8} y={30} fill={colour.text} fontSize={font.xlarge} fontWeight={font.weightBold} textAnchor="end">{fmtDist(dist)}</text>
      <rect x={x0} y={40} width={w} height={20} rx={4} fill={colour.panelRaised} />
      <rect x={x0} y={40} width={w * f} height={20} rx={4} fill={col} />
      {MARKS.map((m) => (
        <g key={m}>
          <line x1={x0 + w * frac(m)} y1={60} x2={x0 + w * frac(m)} y2={66} stroke={colour.textMuted} />
          <text x={x0 + w * frac(m)} y={80} fill={colour.textMuted} fontSize={font.tiny} textAnchor={m === 0 ? "start" : m === MAX_M ? "end" : "middle"}>{m >= 1000 ? `${m / 1000} km` : m}</text>
        </g>
      ))}
    </svg>
  );
}
