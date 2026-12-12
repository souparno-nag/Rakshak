import { colour, font, status as statusTok } from "../tokens";
import { clamp, fmtKmh, kmh } from "../units";

const VMAX_KMH = 140;
const CX = 180, CY = 178, R = 128;
const ang = (vKmh: number): number => -135 + (270 * clamp(vKmh, 0, VMAX_KMH)) / VMAX_KMH;          // degrees clockwise from 12 o'clock
const pt = (r: number, a: number): [number, number] => [CX + r * Math.sin((a * Math.PI) / 180), CY - r * Math.cos((a * Math.PI) / 180)];
function arc(r: number, v0: number, v1: number): string {
  const a0 = ang(v0), a1 = ang(v1);
  const [x0, y0] = pt(r, a0), [x1, y1] = pt(r, a1);
  return `M ${x0.toFixed(1)} ${y0.toFixed(1)} A ${r} ${r} 0 ${a1 - a0 > 180 ? 1 : 0} 1 ${x1.toFixed(1)} ${y1.toFixed(1)}`;
}

export interface SpeedDialProps {
  vEst: number;          // m/s
  vPerm: number;         // m/s, the permitted speed (the hook on the rim)
  vTarget: number | null;// m/s, the target speed (marker), null = no target
  status: number;        // RK_ST_* 0..4, already held for display
  dim?: boolean;         // link lost
}

/* Speed dial 0-140 km/h: needle = estimated speed, hook on the rim = permitted speed, diamond = target speed.
 * Status is shown by colour AND by the text under the dial AND by the hook's shape (a filled triangle, plus a bar once intervening). */
export function SpeedDial({ vEst, vPerm, vTarget, status, dim }: SpeedDialProps) {
  const col = statusTok.colours[status] ?? colour.statusNoS;
  const v = kmh(vEst), p = kmh(vPerm);
  const [nx, ny] = pt(R - 24, ang(v));
  const [hx, hy] = pt(R + 2, ang(p)), [hx2, hy2] = pt(R - 20, ang(p));
  const [hax, hay] = pt(R - 10, ang(p) - 4), [hbx, hby] = pt(R - 10, ang(p) + 4);
  const ticks = [];
  for (let s = 0; s <= VMAX_KMH; s += 10) {
    const major = s % 20 === 0;
    const [x0, y0] = pt(R + 8, ang(s)), [x1, y1] = pt(R + (major ? 22 : 16), ang(s));
    ticks.push(<line key={s} x1={x0} y1={y0} x2={x1} y2={y1} stroke={colour.textMuted} strokeWidth={major ? 3 : 1.5} />);
    if (major) {
      const [lx, ly] = pt(R + 36, ang(s));
      ticks.push(<text key={`l${s}`} x={lx} y={ly} fill={colour.textMuted} fontSize={font.small} textAnchor="middle" dominantBaseline="central">{s}</text>);
    }
  }
  const tgt = vTarget == null ? null : pt(R - 40, ang(kmh(vTarget)));
  return (
    <svg viewBox="0 0 360 356" role="img" aria-label={`Speed ${fmtKmh(vEst)} km/h, permitted ${fmtKmh(vPerm)}, status ${statusTok.labels[status]}`} style={{ width: "100%", maxHeight: "36vh", opacity: dim ? 0.5 : 1 }}>
      <path d={arc(R, 0, VMAX_KMH)} fill="none" stroke={colour.panelRaised} strokeWidth={16} strokeLinecap="round" />
      <path d={arc(R, 0, Math.max(0.01, p))} fill="none" stroke={colour.textMuted} strokeWidth={16} />
      <path d={arc(R + 12, 0, VMAX_KMH)} fill="none" stroke={col} strokeWidth={3} />
      {ticks}
      {/* permitted-speed hook */}
      <polygon points={`${hx},${hy} ${hax},${hay} ${hbx},${hby}`} fill={col} stroke={colour.bg} strokeWidth={1.5} />
      <line x1={hx} y1={hy} x2={hx2} y2={hy2} stroke={col} strokeWidth={4} />
      {status >= 4 && <line x1={hax} y1={hay} x2={hbx} y2={hby} stroke={colour.bg} strokeWidth={3} />}
      {/* target speed marker: a diamond inside the dial */}
      {tgt && <polygon points={`${tgt[0]},${tgt[1] - 7} ${tgt[0] + 7},${tgt[1]} ${tgt[0]},${tgt[1] + 7} ${tgt[0] - 7},${tgt[1]}`} fill="none" stroke={colour.target} strokeWidth={2.5} />}
      {/* needle */}
      <line x1={CX} y1={CY} x2={nx} y2={ny} stroke={col} strokeWidth={5} strokeLinecap="round" />
      <circle cx={CX} cy={CY} r={8} fill={col} />
      <text x={CX} y={CY + 70} fill={col} fontSize={font.speed} fontWeight={font.weightBold} textAnchor="middle">{fmtKmh(vEst)}</text>
      <text x={CX} y={CY + 88} fill={colour.textMuted} fontSize={font.small} textAnchor="middle">km/h</text>
      <text x={CX} y={CY + 134} fill={col} fontSize={font.large} fontWeight={font.weightBold} textAnchor="middle">{statusTok.labels[status]}</text>
      <text x={CX - 150} y={CY + 166} fill={colour.textMuted} fontSize={font.small}>PERMITTED <tspan fill={colour.text} fontSize={font.large} fontWeight={font.weightBold}>{fmtKmh(vPerm)}</tspan></text>
      {vTarget != null && <text x={CX + 150} y={CY + 166} fill={colour.textMuted} fontSize={font.small} textAnchor="end">TARGET <tspan fill={colour.text} fontSize={font.large} fontWeight={font.weightBold}>{fmtKmh(vTarget)}</tspan></text>}
    </svg>
  );
}
