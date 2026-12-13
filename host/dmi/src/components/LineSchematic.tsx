import { peerTarget } from "../derive";
import type { Hello, Tick } from "../protocol";
import { colour, font } from "../tokens";
import { fmtKmh } from "../units";

const W = 1200, H = 200, X0 = 30, X1 = W - 30;
const ASPECT_LETTER: Record<string, string> = { RED: "R", YELLOW: "Y", DOUBLE_YELLOW: "YY", GREEN: "G", UNKNOWN: "?" };
const ASPECT_COL: Record<string, string> = { RED: colour.aspectRed, YELLOW: colour.aspectYellow, DOUBLE_YELLOW: colour.aspectYellow, GREEN: colour.aspectGreen, UNKNOWN: colour.aspectUnknown };

/* The whole line, 0-12 km: speed profile, TSRs, gradient, tags, signals with aspects, the level crossing, train A and train B to scale. */
export function LineSchematic({ hello, tick }: { hello: Hello | null; tick: Tick | null }) {
  const len = hello?.track.length ?? 12000;
  const x = (m: number): number => X0 + (m / len) * (X1 - X0);
  const TY = 134;                            // track line
  const a = tick?.trainA, b = tick?.trainB;
  const peer = peerTarget(tick);             // N1: the end of authority behind a train ahead
  return (
    <svg viewBox={`0 0 ${W} ${H}`} role="img" aria-label="Line schematic" style={{ width: "100%", maxHeight: "22vh" }}>
      {/* speed profile band */}
      {hello?.track.segments.map((s, i) => (
        <g key={i}>
          <rect x={x(s.from)} y={24} width={x(s.to) - x(s.from)} height={20} fill={colour.mrspFill} stroke={colour.mrsp} />
          <text x={(x(s.from) + x(s.to)) / 2} y={34} fill={colour.text} fontSize={font.small} textAnchor="middle" dominantBaseline="central">{fmtKmh(s.v)}</text>
        </g>
      ))}
      <text x={X0} y={16} fill={colour.textMuted} fontSize={font.tiny}>SPEED LIMIT km/h</text>
      {tick?.radio?.tsr.map((t, i) => (
        <g key={i}>
          <rect x={x(t.start)} y={24} width={x(t.end) - x(t.start)} height={20} fill="none" stroke={colour.tsr} strokeWidth={3} strokeDasharray="5 3" />
          <text x={(x(t.start) + x(t.end)) / 2} y={58} fill={colour.tsr} fontSize={font.tiny} textAnchor="middle">TSR {fmtKmh(t.v)}</text>
        </g>
      ))}
      {/* track, tags, stations */}
      <line x1={X0} x2={X1} y1={TY} y2={TY} stroke={colour.textMuted} strokeWidth={4} />
      {hello?.track.tags.map((t) => <line key={t.id} x1={x(t.pos)} x2={x(t.pos)} y1={TY + 6} y2={TY + 16} stroke={colour.textDim} strokeWidth={2} />)}
      {hello?.track.gradient.map((g, i) => (
        <g key={i}>
          <rect x={x(g.from)} y={TY + 22} width={x(g.to) - x(g.from)} height={10} fill={colour.gradient} />
          <text x={(x(g.from) + x(g.to)) / 2} y={TY + 42} fill={colour.textMuted} fontSize={font.tiny} textAnchor="middle">{g.g < 0 ? "▼" : "▲"} 1 in {Math.round(1 / Math.abs(g.g))}</text>
        </g>
      ))}
      {hello?.track.features.map((f, i) => {
        if (f.kind === "level_crossing") return <g key={i}><text x={x(f.pos)} y={TY + 22} fill={colour.info} fontSize={font.small} fontWeight={font.weightBold} textAnchor="middle">✕</text><text x={x(f.pos)} y={TY + 36} fill={colour.info} fontSize={font.tiny} textAnchor="middle">LC</text></g>;
        if (f.kind === "station") return <text key={i} x={x(f.pos)} y={H - 6} fill={colour.textMuted} fontSize={font.small} textAnchor="middle">▲ Stn {f.name}</text>;
        return null;
      })}
      {/* signals */}
      {hello?.track.signals.map((s) => {
        const asp = tick?.radio?.sig.find((r) => r.id === s.id)?.aspect ?? "UNKNOWN";
        return (
          <g key={s.id}>
            <line x1={x(s.pos)} x2={x(s.pos)} y1={TY - 38} y2={TY} stroke={colour.textMuted} strokeWidth={2} />
            <circle cx={x(s.pos)} cy={TY - 48} r={11} fill={ASPECT_COL[asp]} stroke={colour.text} strokeWidth={1.5} />
            <text x={x(s.pos)} y={TY - 48} fill={colour.bg} fontSize={font.tiny} fontWeight={font.weightBold} textAnchor="middle" dominantBaseline="central">{ASPECT_LETTER[asp]}</text>
            <text x={x(s.pos)} y={TY - 70} fill={colour.text} fontSize={font.small} fontWeight={font.weightBold} textAnchor="middle">{s.name}</text>
          </g>
        );
      })}
      {/* trains, to scale */}
      {b?.valid && (
        <g>
          <rect x={x(b.rear)} y={TY - 14} width={Math.max(4, x(b.front) - x(b.rear))} height={12} fill={colour.trainB} />
          <text x={x(b.front) + (b.dir >= 0 ? 6 : -6)} y={TY - 8} fill={colour.trainB} fontSize={font.small} fontWeight={font.weightBold} textAnchor={b.dir >= 0 ? "start" : "end"} dominantBaseline="central">B {b.dir >= 0 ? "▶" : "◀"} {fmtKmh(b.v)}</text>
        </g>
      )}
      {peer && (
        <g>
          <line x1={x(peer.eoa)} x2={x(peer.eoa)} y1={TY - 30} y2={TY + 6} stroke={colour.target} strokeWidth={3} />
          <text x={x(peer.eoa)} y={TY - 34} fill={colour.target} fontSize={font.tiny} fontWeight={font.weightBold} textAnchor="middle">EOA (B)</text>
        </g>
      )}
      {a && (
        <g>
          <rect x={x(a.rear)} y={TY - 18} width={Math.max(4, x(a.front) - x(a.rear))} height={16} fill={colour.trainA} stroke={colour.text} strokeWidth={1.5} />
          <polygon points={`${x(a.front)},${TY - 18} ${x(a.front) + 8},${TY - 10} ${x(a.front)},${TY - 2}`} fill={colour.text} />
          <text x={x(a.front) + 12} y={TY + 14} fill={colour.trainA} fontSize={font.small} fontWeight={font.weightBold}>A ▶ {fmtKmh(a.v)} km/h · {a.front.toFixed(0)} m</text>
        </g>
      )}
      {[0, 2000, 4000, 6000, 8000, 10000, 12000].map((m) => <text key={m} x={x(m)} y={H - 22} fill={colour.textDim} fontSize={font.tiny} textAnchor="middle">{m / 1000} km</text>)}
    </svg>
  );
}
