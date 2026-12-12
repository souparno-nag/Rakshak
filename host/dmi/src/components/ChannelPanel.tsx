import type { Channel, Hello, Tick } from "../protocol";
import { colour, font, status as statusTok } from "../tokens";
import { fmt0, fmt1, fmtKmh, tail } from "../units";
import { STALE_S } from "../derive";

function reasonList(ch: Channel, names: string[] | undefined): string {
  if (!names) return String(ch.reasons);
  const out: string[] = [];
  for (let i = 0; i < names.length; i++) if (ch.reasons & (1 << i)) out.push(names[i]!);
  return out.length ? out.join(", ") : "none";
}

function Side({ name, ch, age, col, hello }: { name: string; ch: Channel | null; age: number; col: string; hello: Hello | null }) {
  const stale = !ch || age < 0 || age > STALE_S;
  return (
    <div className="channel" style={{ borderColor: stale ? colour.danger : col }}>
      <h3>
        <span style={{ color: col }}>■ CHANNEL {name}</span>
        <span style={{ color: stale ? colour.danger : colour.ok, fontSize: font.small }}>{!ch ? "NO DATA" : stale ? `SILENT ${age.toFixed(1)} s` : "● LIVE"}</span>
      </h3>
      {ch && (
        <table className="kv">
          <tbody>
            <tr><td>cmd</td><td style={{ color: ch.cmd === "EB" ? colour.danger : ch.cmd === "SB" ? colour.warn : colour.text }}>{ch.cmd}</td></tr>
            <tr><td>status</td><td style={{ color: statusTok.colours[ch.status_i] }}>{ch.status}</td></tr>
            <tr><td>mode</td><td>{ch.mode}</td></tr>
            <tr><td>reasons</td><td style={{ fontSize: font.tiny }}>{reasonList(ch, hello?.enums.reason_bits)}</td></tr>
            <tr><td>v est / perm</td><td>{fmtKmh(ch.v_est)} / {fmtKmh(ch.v_perm)} km/h</td></tr>
            <tr><td>position</td><td>{fmt1(ch.pos_est)} m</td></tr>
            <tr><td>K safe</td><td>{ch.k_safe.toFixed(2)}</td></tr>
            <tr><td>frame k</td><td className="mono">{ch.k}</td></tr>
            <tr><td>digest …</td><td className="mono">{tail(ch.digest, 8)}</td></tr>
          </tbody>
        </table>
      )}
    </div>
  );
}

export function ChannelPanel({ hello, tick }: { hello: Hello | null; tick: Tick | null }) {
  const A = tick?.atp.A ?? null, B = tick?.atp.B ?? null;
  const same = A && B && A.k === B.k;
  const match = same ? A.digest === B.digest && A.cmd_i === B.cmd_i : null;
  const b = tick?.braked ?? null;
  const names = hello?.enums.braked_reason ?? [];
  const latched = b?.state === "EB_LATCHED";
  return (
    <div className="stack">
      <div className="channels">
        <Side name="A" ch={A} age={tick?.age.a ?? -1} col={colour.channelA} hello={hello} />
        <Side name="B" ch={B} age={tick?.age.b ?? -1} col={colour.channelB} hello={hello} />
      </div>
      <div className="row" style={{ justifyContent: "center", fontWeight: font.weightBold, color: match == null ? colour.textMuted : match ? colour.ok : colour.danger }}>
        {match == null ? "◌ votes for different frames (comparing next frame)" : match ? "✓ A and B agree on frame " + A!.k : "✕ A and B DISAGREE on frame " + A!.k}
      </div>
      <div className="channel" style={{ borderColor: !b ? colour.danger : latched ? colour.danger : colour.ok }}>
        <h3>
          <span>BRAKED (2oo2 voter)</span>
          <span style={{ color: !b ? colour.danger : latched ? colour.danger : colour.ok }}>{!b ? "■ NO DATA" : latched ? "■ EB LATCHED" : "● RUN"}</span>
        </h3>
        {b && (
          <table className="kv">
            <tbody>
              <tr><td>applied</td><td style={{ color: b.applied === "EB" ? colour.danger : b.applied === "SB" ? colour.warn : colour.text }}>{b.applied}</td></tr>
              <tr><td>reason of last latch</td><td>{b.reason}</td></tr>
              <tr><td>release agreements</td><td>{b.agree} / 10</td></tr>
              <tr><td>last evaluated frame</td><td className="mono">{b.last_eval_k}</td></tr>
              {names.slice(1).map((n, i) => (n === "INIT" ? null : <tr key={n}><td>latches: {n.toLowerCase().replace(/_/g, " ")}</td><td>{fmt0(b.cnt[i + 1])}</td></tr>))}
            </tbody>
          </table>
        )}
      </div>
    </div>
  );
}
