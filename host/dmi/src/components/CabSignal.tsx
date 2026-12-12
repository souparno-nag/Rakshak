import type { NextSignal } from "../derive";
import { colour, font } from "../tokens";
import { fmtDist } from "../units";

/* Four lamps, the lit ones follow the aspect. Each lamp carries a letter so colour is never the only cue. */
const LAMPS = [
  { key: "RED", letter: "R", on: colour.aspectRed },
  { key: "YELLOW", letter: "Y", on: colour.aspectYellow },
  { key: "DOUBLE_YELLOW", letter: "YY", on: colour.aspectYellow },
  { key: "GREEN", letter: "G", on: colour.aspectGreen },
] as const;
const TEXT: Record<string, string> = { RED: "RED: STOP", YELLOW: "YELLOW: PREPARE TO STOP", DOUBLE_YELLOW: "DOUBLE YELLOW: CAUTION", GREEN: "GREEN: CLEAR", UNKNOWN: "NO ASPECT RECEIVED" };

export function CabSignal({ next, dim }: { next: NextSignal | null; dim?: boolean }) {
  if (!next) return <div className="muted" style={{ opacity: dim ? 0.5 : 1 }}>No signal ahead</div>;
  return (
    <div style={{ opacity: dim ? 0.5 : 1 }} aria-label={`Next signal ${next.name}, ${TEXT[next.aspect] ?? next.aspect}, ${fmtDist(next.dist)}`}>
      <div className="row" style={{ justifyContent: "space-between" }}>
        <span className="muted" style={{ fontSize: font.small }}>NEXT SIGNAL</span>
        <strong style={{ fontSize: font.large }}>{next.name}</strong>
      </div>
      <svg viewBox="0 0 150 46" style={{ width: "100%" }}>
        {LAMPS.map((l, i) => {
          const lit = l.key === next.aspect || (next.aspect === "DOUBLE_YELLOW" && l.key === "YELLOW");
          return (
            <g key={l.key} transform={`translate(${6 + i * 36}, 4)`}>
              <circle cx={17} cy={19} r={16} fill={lit ? l.on : colour.aspectOff} stroke={lit ? colour.text : colour.border} strokeWidth={lit ? 2.5 : 1.5} />
              <text x={17} y={19} textAnchor="middle" dominantBaseline="central" fontSize={font.small} fontWeight={font.weightBold} fill={lit ? colour.bg : colour.textDim}>{l.letter}</text>
            </g>
          );
        })}
      </svg>
      <div style={{ fontWeight: font.weightBold, fontSize: font.small }}>{TEXT[next.aspect] ?? next.aspect}</div>
      <div style={{ fontSize: font.large, fontWeight: font.weightBold }}>{fmtDist(next.dist)}</div>
    </div>
  );
}
