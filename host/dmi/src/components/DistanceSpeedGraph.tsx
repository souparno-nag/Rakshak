import { mrspSteps } from "../derive";
import type { Curve, Hello, Tick } from "../protocol";
import type { Marker, TracePoint } from "../store";
import { colour, font } from "../tokens";
import { kmh } from "../units";

const W = 780, H = 330, L = 52, R = 14, T = 30, B = 34;
const VMAX = 140, SPAN = 4000;
const MARK_COL = { I: colour.statusIndS, W: colour.statusWaS, SB: colour.statusIntS, EB: colour.danger } as const;

export interface DistanceSpeedGraphProps {
  hello: Hello | null;
  tick: Tick | null;
  curve: Curve | null;          // the latest samples (forward from the train)
  curveAll: Curve | null;       // the same target's samples put together, so the curve behind the train stays
  history: TracePoint[];
  markers: Marker[];
}

/* Distance (x) against speed (y): the actual speed trace, the permitted-speed (P) and emergency-brake-intervention (EBI)
 * curves of the active target, the speed limit, and a marker where indication, warning, service brake and emergency brake
 * each fired. The window follows the target when it is within reach, else the train. */
export function DistanceSpeedGraph({ hello, tick, curve, curveAll, history, markers }: DistanceSpeedGraphProps) {
  const pos = tick?.trainA?.front ?? 0;
  const tgt = curve && curve.tgt_kind !== 0 ? curve.tgt_pos : null;
  let hi = pos + SPAN - 500;
  if (tgt != null && tgt >= pos - 100 && tgt <= pos + SPAN - 300) hi = tgt + 300;
  const lo = Math.max(0, hi - SPAN);
  hi = lo + SPAN;
  const x = (m: number): number => L + ((m - lo) / SPAN) * (W - L - R);
  const y = (v: number): number => H - B - (Math.min(kmh(v), VMAX) / VMAX) * (H - T - B);
  const inX = (m: number): boolean => m >= lo - 1 && m <= hi + 1;

  const trace = history.filter((p) => inX(p.pos)).map((p) => `${x(p.pos).toFixed(1)},${y(p.v).toFixed(1)}`).join(" ");
  const line = (vals: number[], xs: number[]): string => {
    let d = "", first = true;
    for (let i = 0; i < xs.length; i++) {
      if (!inX(xs[i]!)) continue;
      d += `${first ? "M" : "L"} ${x(xs[i]!).toFixed(1)} ${y(vals[i]!).toFixed(1)} `;
      first = false;
    }
    return d;
  };
  const steps = mrspSteps(hello, tick, lo, hi);
  const mrspLine = steps.map((s, i) => `${i === 0 ? "M" : "L"} ${x(s.from).toFixed(1)} ${y(s.v).toFixed(1)} L ${x(s.to).toFixed(1)} ${y(s.v).toFixed(1)}`).join(" ");
  const gridX: number[] = [];
  for (let m = Math.ceil(lo / 500) * 500; m <= hi; m += 500) gridX.push(m);
  return (
    <svg viewBox={`0 0 ${W} ${H}`} role="img" aria-label="Distance-speed graph" style={{ width: "100%", maxHeight: "36vh" }}>
      {[0, 20, 40, 60, 80, 100, 120, 140].map((v) => (
        <g key={v}>
          <line x1={L} x2={W - R} y1={y(v / 3.6)} y2={y(v / 3.6)} stroke={colour.grid} />
          <text x={L - 6} y={y(v / 3.6)} fill={colour.textMuted} fontSize={font.tiny} textAnchor="end" dominantBaseline="central">{v}</text>
        </g>
      ))}
      {gridX.map((m) => (
        <g key={m}>
          <line x1={x(m)} x2={x(m)} y1={T} y2={H - B} stroke={colour.grid} />
          <text x={x(m)} y={H - B + 16} fill={colour.textMuted} fontSize={font.tiny} textAnchor="middle">{(m / 1000).toFixed(1)}</text>
        </g>
      ))}
      <text x={L - 6} y={T - 12} fill={colour.textMuted} fontSize={font.tiny} textAnchor="end">km/h</text>
      <text x={W - R} y={H - 4} fill={colour.textMuted} fontSize={font.tiny} textAnchor="end">position, km</text>
      <path d={mrspLine} fill="none" stroke={colour.mrsp} strokeWidth={2} />
      {curveAll?.vebi_ref && <path d={line(curveAll.vebi_ref, curveAll.x)} fill="none" stroke={colour.curveEbi} strokeWidth={1.5} strokeDasharray="2 5" strokeOpacity={0.7} />}
      {curveAll && <path d={line(curveAll.vebi, curveAll.x)} fill="none" stroke={colour.curveEbi} strokeWidth={2} strokeDasharray="7 4" />}
      {curveAll && <path d={line(curveAll.vperm, curveAll.x)} fill="none" stroke={colour.curveP} strokeWidth={2.5} />}
      {tgt != null && inX(tgt) && (
        <g>
          <line x1={x(tgt)} x2={x(tgt)} y1={T} y2={H - B} stroke={colour.target} strokeWidth={2} strokeDasharray="2 4" />
          <text x={x(tgt) + 4} y={T + 12} fill={colour.target} fontSize={font.small} fontWeight={font.weightBold}>{curve!.tgt_kind === 2 ? "SPEED TARGET" : curve!.tgt_kind === 3 ? "EOA (TRAIN AHEAD)" : "EOA"}</text>
        </g>
      )}
      {trace && <polyline points={trace} fill="none" stroke={colour.trace} strokeWidth={2.5} />}
      {tick?.trainA && inX(pos) && <circle cx={x(pos)} cy={y(tick.trainA.v)} r={5} fill={colour.trace} stroke={colour.bg} strokeWidth={2} />}
      {markers.filter((m) => inX(m.pos)).map((m, i) => {
        const cx = x(m.pos), cy = y(m.v);
        const shape = m.kind === "EB" ? <rect x={cx - 7} y={cy - 7} width={14} height={14} fill={MARK_COL[m.kind]} stroke={colour.bg} strokeWidth={1.5} />
          : m.kind === "SB" ? <polygon points={`${cx},${cy - 9} ${cx + 8},${cy + 6} ${cx - 8},${cy + 6}`} fill={MARK_COL[m.kind]} stroke={colour.bg} strokeWidth={1.5} />
          : <circle cx={cx} cy={cy} r={7} fill={MARK_COL[m.kind]} stroke={colour.bg} strokeWidth={1.5} />;
        return (
          <g key={`${m.kind}-${i}`}>
            <line x1={cx} x2={cx} y1={cy} y2={H - B} stroke={MARK_COL[m.kind]} strokeOpacity={0.5} strokeDasharray="3 3" />
            {shape}
            <text x={cx} y={cy - 14 - (m.kind === "W" ? 10 : 0)} fill={MARK_COL[m.kind]} fontSize={font.small} fontWeight={font.weightBold} textAnchor="middle">{m.kind}</text>
          </g>
        );
      })}
      {/* legend: line style and text, not colour alone */}
      <g fontSize={font.tiny} fill={colour.textMuted}>
        <line x1={L + 8} x2={L + 34} y1={14} y2={14} stroke={colour.trace} strokeWidth={2.5} /><text x={L + 40} y={18}>speed</text>
        <line x1={L + 100} x2={L + 126} y1={14} y2={14} stroke={colour.curveP} strokeWidth={2.5} /><text x={L + 132} y={18}>P permitted</text>
        <line x1={L + 230} x2={L + 256} y1={14} y2={14} stroke={colour.curveEbi} strokeWidth={2} strokeDasharray="7 4" /><text x={L + 262} y={18}>EBI{curveAll?.vebi_ref ? ` K ${curveAll.k_safe.toFixed(2)} (dotted: K 0.90)` : ""}</text>
        <line x1={L + 310} x2={L + 336} y1={14} y2={14} stroke={colour.mrsp} strokeWidth={2} /><text x={L + 342} y={18}>speed limit</text>
        <text x={L + 440} y={18}>markers: ● I  ● W  ▲ SB  ■ EB</text>
      </g>
    </svg>
  );
}
