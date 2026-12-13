import { mrspSteps } from "../derive";
import type { Curve, Hello, Tick } from "../protocol";
import { colour, font } from "../tokens";
import { fmtKmh, kmh } from "../units";

const W = 360, H = 400;
const AX = 52, GX = 56, SX = 84, PX0 = 130, PX1 = 350;            // distance labels, gradient band, signals, speed plot
const Y0 = H - 30, Y1 = 16;                                       // y of the train (0 m) and of the horizon
const AHEAD = 4000, VMAX = 140;
const ASPECT_LETTER: Record<string, string> = { RED: "R", YELLOW: "Y", DOUBLE_YELLOW: "YY", GREEN: "G", UNKNOWN: "?" };
const ASPECT_COL: Record<string, string> = { RED: colour.aspectRed, YELLOW: colour.aspectYellow, DOUBLE_YELLOW: colour.aspectYellow, GREEN: colour.aspectGreen, UNKNOWN: colour.aspectUnknown };

export interface PlanningAreaProps {
  hello: Hello | null;
  tick: Tick | null;
  curve: Curve | null;
  pos: number;                  // the front, m (the channel's estimate)
  dim?: boolean;
}

/* The next 4 km, distance upward from the train, speed to the right: MRSP steps, the permitted-speed curve, the target,
 * signals with their aspects, gradient, TSR and the level-crossing whistle marker. */
export function PlanningArea({ hello, tick, curve, pos, dim }: PlanningAreaProps) {
  const y = (x: number): number => Y0 - ((x - pos) / AHEAD) * (Y0 - Y1);
  const px = (vKmh: number): number => PX0 + (Math.min(vKmh, VMAX) / VMAX) * (PX1 - PX0);
  const inView = (x: number): boolean => x >= pos && x <= pos + AHEAD;
  const steps = mrspSteps(hello, tick, pos, pos + AHEAD);
  let mrsp = `M ${PX0} ${Y0}`;
  for (const s of steps) {
    const xv = px(kmh(s.v));
    mrsp += ` L ${xv.toFixed(1)} ${y(s.from).toFixed(1)} L ${xv.toFixed(1)} ${y(s.to).toFixed(1)}`;
  }
  mrsp += ` L ${PX0} ${Y1} Z`;
  const mrspLine = steps.map((s, i) => `${i === 0 ? "M" : "L"} ${px(kmh(s.v)).toFixed(1)} ${y(s.from).toFixed(1)} L ${px(kmh(s.v)).toFixed(1)} ${y(s.to).toFixed(1)}`).join(" ");
  let perm = "";
  if (curve) {
    let first = true;
    for (let i = 0; i < curve.x.length; i++) {
      const x = curve.x[i]!;
      if (x < pos - 50 || x > pos + AHEAD) continue;
      perm += `${first ? "M" : "L"} ${px(kmh(curve.vperm[i]!)).toFixed(1)} ${y(Math.max(x, pos)).toFixed(1)} `;
      first = false;
    }
  }
  const tracks = hello?.track;
  const tgt = curve && curve.tgt_kind !== 0 ? curve.tgt_pos : null;
  const gridM = [500, 1000, 2000, 3000, 4000];
  return (
    <svg viewBox={`0 0 ${W} ${H}`} role="img" aria-label="Planning area, next 4 kilometres" style={{ width: "100%", maxHeight: "38vh", opacity: dim ? 0.5 : 1 }}>
      <rect x={PX0} y={Y1} width={PX1 - PX0} height={Y0 - Y1} fill="none" stroke={colour.border} />
      {gridM.map((d) => (
        <g key={d}>
          <line x1={PX0} x2={PX1} y1={y(pos + d)} y2={y(pos + d)} stroke={colour.grid} />
          <text x={AX - 6} y={y(pos + d)} fill={colour.textMuted} fontSize={font.tiny} textAnchor="end" dominantBaseline="central">{d >= 1000 ? `${d / 1000} km` : `${d} m`}</text>
        </g>
      ))}
      <path d={mrsp} fill={colour.mrspFill} stroke="none" />
      <path d={mrspLine} fill="none" stroke={colour.mrsp} strokeWidth={2} />
      {[40, 80, 120].map((v) => <text key={v} x={px(v)} y={Y0 + 14} fill={colour.textDim} fontSize={font.tiny} textAnchor="middle">{v}</text>)}
      <text x={PX1} y={Y0 + 28} fill={colour.textDim} fontSize={font.tiny} textAnchor="end">km/h</text>
      {perm && <path d={perm} fill="none" stroke={colour.curveP} strokeWidth={3} />}
      {/* gradient, with an arrow and the figure as well as the shade */}
      {tracks?.gradient.map((g, i) => {
        const a = Math.max(g.from, pos), b = Math.min(g.to, pos + AHEAD);
        if (b <= a) return null;
        return (
          <g key={i}>
            <rect x={GX} y={y(b)} width={20} height={y(a) - y(b)} fill={colour.gradient} />
            <text x={GX + 10} y={(y(a) + y(b)) / 2} fill={colour.text} fontSize={font.tiny} textAnchor="middle" transform={`rotate(-90 ${GX + 10} ${(y(a) + y(b)) / 2})`}>{g.g < 0 ? "▼" : "▲"} 1 in {Math.round(1 / Math.abs(g.g))}</text>
          </g>
        );
      })}
      {/* temporary speed restrictions */}
      {tick?.radio?.tsr.map((t, i) => {
        const a = Math.max(t.start, pos), b = Math.min(t.end, pos + AHEAD);
        if (b <= a) return null;
        return <g key={i}><rect x={PX0} y={y(b)} width={PX1 - PX0} height={y(a) - y(b)} fill="none" stroke={colour.tsr} strokeDasharray="6 4" strokeWidth={2} /><text x={PX1 - 4} y={y(b) + 14} fill={colour.tsr} fontSize={font.small} textAnchor="end" fontWeight={font.weightBold}>TSR {fmtKmh(t.v)}</text></g>;
      })}
      {/* level crossing: whistle zone then the crossing */}
      {tracks?.features.map((f, i) => {
        if (f.kind !== "level_crossing") return null;
        const wa = Math.max(f.whistle_from, pos);
        return (
          <g key={i}>
            {wa < f.pos && wa <= pos + AHEAD && <line x1={SX + 24} x2={SX + 24} y1={y(Math.min(f.pos, pos + AHEAD))} y2={y(wa)} stroke={colour.info} strokeWidth={3} strokeDasharray="2 3" />}
            {inView(f.pos) && <g><text x={SX + 8} y={y(f.pos)} fill={colour.info} fontSize={font.small} fontWeight={font.weightBold} dominantBaseline="central">✕ LC</text></g>}
            {wa < f.pos && wa <= pos + AHEAD && wa > pos - 1 && <text x={SX + 32} y={y(wa) - 4} fill={colour.info} fontSize={font.tiny}>WHISTLE</text>}
          </g>
        );
      })}
      {/* signals */}
      {tracks?.signals.filter((s) => inView(s.pos)).map((s) => {
        const a = tick?.radio?.sig.find((r) => r.id === s.id)?.aspect ?? "UNKNOWN";
        return (
          <g key={s.id}>
            <line x1={SX + 14} x2={PX1} y1={y(s.pos)} y2={y(s.pos)} stroke={ASPECT_COL[a]} strokeOpacity={0.35} strokeDasharray="3 4" />
            <circle cx={SX + 14} cy={y(s.pos)} r={11} fill={ASPECT_COL[a]} stroke={colour.text} strokeWidth={1.5} />
            <text x={SX + 14} y={y(s.pos)} fill={colour.bg} fontSize={font.tiny} fontWeight={font.weightBold} textAnchor="middle" dominantBaseline="central">{ASPECT_LETTER[a]}</text>
            <text x={SX + 30} y={y(s.pos) - 14} fill={colour.text} fontSize={font.small} fontWeight={font.weightBold}>{s.name}</text>
          </g>
        );
      })}
      {tgt != null && inView(tgt) && (
        <g>
          <line x1={PX0} x2={PX1} y1={y(tgt)} y2={y(tgt)} stroke={colour.target} strokeWidth={3} />
          <text x={PX1 - 4} y={y(tgt) - 6} fill={colour.target} fontSize={font.small} fontWeight={font.weightBold} textAnchor="end">{curve!.tgt_kind === 2 ? `${fmtKmh(curve!.tgt_v)} km/h` : curve!.tgt_kind === 3 ? "STOP: TRAIN" : "STOP"}</text>
        </g>
      )}
      <polygon points={`${PX0 - 12},${Y0 + 6} ${PX0},${Y0 - 8} ${PX0 + 12},${Y0 + 6}`} fill={colour.text} />
    </svg>
  );
}
