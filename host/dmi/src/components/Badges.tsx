import type { Banner, BrakeShown } from "../derive";
import type { Tick } from "../protocol";
import { colour } from "../tokens";

const MODE_TEXT: Record<string, string> = { STANDBY: "STANDBY", FS: "FULL SUPERVISION", TRIP: "TRIP", POST_TRIP: "POST TRIP", ON_SIGHT: "ON SIGHT" };
const MODE_COL: Record<string, string> = { STANDBY: colour.textMuted, FS: colour.ok, TRIP: colour.danger, POST_TRIP: colour.warn, ON_SIGHT: colour.info };
const MODE_GLYPH: Record<string, string> = { STANDBY: "◌", FS: "●", TRIP: "■", POST_TRIP: "▲", ON_SIGHT: "◆" };

export function ModeBadge({ mode }: { mode: string | null }) {
  const m = mode ?? "STANDBY";
  return <span className="badge" style={{ borderColor: MODE_COL[m] ?? colour.border }} title="Supervision mode"><span aria-hidden>{MODE_GLYPH[m] ?? "?"}</span>{mode ? (MODE_TEXT[m] ?? m) : "NO MODE"}</span>;
}

export function BrakeBadge({ brake }: { brake: BrakeShown }) {
  const c = brake.level === "eb" ? colour.danger : brake.level === "sb" ? colour.warn : colour.border;
  const glyph = brake.level === "eb" ? "■" : brake.level === "sb" ? "▲" : "○";
  return <span className="badge" style={{ borderColor: c, color: brake.level === "none" ? colour.text : c }} title={brake.source || "Brake"}><span aria-hidden>{glyph}</span>{brake.text}</span>;
}

export function RadioBadge({ tick, timeoutS }: { tick: Tick | null; timeoutS: number }) {
  const age = tick?.radio?.age_s;
  const have = age != null && age >= 0;
  const c = !have ? colour.warn : age > timeoutS ? colour.danger : age > timeoutS * 0.5 ? colour.warn : colour.ok;
  return <span className="badge" style={{ borderColor: c }} title="Age of the last radio message from the wayside"><span aria-hidden>{have && age <= timeoutS ? "◉" : "✕"}</span>RADIO <small>{have ? `${age.toFixed(1)} s` : "none"}</small></span>;
}

export function KSafeBadge({ tick }: { tick: Tick | null }) {
  const k = tick?.advisor?.k_safe;
  if (k == null) return null;
  return <span className="badge" title="K_safe from the adhesion advisor (it can only lower it)">ADVISOR <small>K {k.toFixed(2)}</small></span>;
}

const LEVEL_COL = { danger: colour.danger, warn: colour.warn, info: colour.info } as const;
const LEVEL_GLYPH = { danger: "⚠", warn: "△", info: "ⓘ" } as const;

export function FaultBanner({ banners }: { banners: Banner[] }) {
  if (banners.length === 0) return null;
  return (
    <div className="stack" style={{ gap: 4 }} role="alert">
      {banners.slice(0, 3).map((b, i) => (
        <div key={i} className="banner" style={{ borderColor: LEVEL_COL[b.level], background: b.level === "danger" ? colour.dangerSoft : colour.panelRaised }}>
          <span className="glyph" aria-hidden style={{ color: LEVEL_COL[b.level] }}>{LEVEL_GLYPH[b.level]}</span>
          <span>{b.text}</span>
        </div>
      ))}
    </div>
  );
}
