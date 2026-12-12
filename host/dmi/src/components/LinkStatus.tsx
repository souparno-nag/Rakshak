import type { Snapshot } from "../store";
import { colour } from "../tokens";

export interface LinkInfo { bridge: boolean; telemd: boolean; dataAgeMs: number | null; lost: boolean; neverConnected: boolean }

/* Whether the screen can be trusted: bridge socket open, telemd connected to the bridge, ticks arriving. */
export function linkInfo(s: Snapshot, nowMs: number): LinkInfo {
  const bridge = s.ws === "open";
  const dataAgeMs = s.lastTickWall > 0 ? nowMs - s.lastTickWall : null;
  const stale = dataAgeMs != null && dataAgeMs > 1000;
  const telemd = s.telemdUp && !stale;
  return { bridge, telemd, dataAgeMs, neverConnected: s.lastTickWall === 0, lost: s.lastTickWall > 0 && !(bridge && telemd) };
}

function Pill({ label, ok, text }: { label: string; ok: boolean; text: string }) {
  return <span className="badge" style={{ borderColor: ok ? colour.ok : colour.danger }}><span aria-hidden>{ok ? "●" : "✕"}</span>{label} <small>{text}</small></span>;
}

export function LinkStatus({ info }: { info: LinkInfo }) {
  return (
    <div className="row">
      <Pill label="BRIDGE" ok={info.bridge} text={info.bridge ? "connected" : "lost, retrying"} />
      <Pill label="TELEMD" ok={info.telemd} text={info.telemd ? "streaming" : info.neverConnected ? "waiting" : "lost"} />
    </div>
  );
}
