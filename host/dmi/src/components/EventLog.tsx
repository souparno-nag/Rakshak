import type { EventMsg } from "../protocol";
import { colour } from "../tokens";
import { clock } from "../units";

const SRC_COL: Record<string, string> = { braked: colour.warn, "atp.A": colour.channelA, "atp.B": colour.channelB };
const DANGER = new Set(["CHANNEL_LOST", "MISMATCH", "TIMEOUT", "INPUT_LOST", "BAD_VOTE"]);

export function EventLog({ events }: { events: EventMsg[] }) {
  const rows = events.slice(-120).reverse();
  return (
    <div className="event-scroll">
      <table className="log">
        <thead><tr><th>frame k</th><th>time</th><th>source</th><th>event</th></tr></thead>
        <tbody>
          {rows.map((e) => (
            <tr key={e.uid ?? e.id}>
              <td className="mono">{e.k}</td>
              <td className="mono">{clock(e.t)}</td>
              <td style={{ color: SRC_COL[e.src] ?? colour.text }}>{e.src}</td>
              <td style={{ fontWeight: 700, color: DANGER.has(e.code) ? colour.danger : colour.text }}>{e.code}{e.detail ? ` ${e.detail}` : ""}</td>
            </tr>
          ))}
          {rows.length === 0 && <tr><td colSpan={4} className="muted">no events yet</td></tr>}
        </tbody>
      </table>
    </div>
  );
}
