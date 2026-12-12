import { useState } from "react";
import type { Command, Tick } from "../protocol";
import { colour, font } from "../tokens";

const BRAKE_STEPS = [0, 0.25, 0.5, 0.75, 1];

export interface ButtonsProps {
  tick: Tick | null;
  notches: number;
  disabled: boolean;                  // link lost
  send: (c: Command) => boolean;
}

/* ACK, SOS and OVERRIDE are always there. Throttle and brake appear in MANUAL; the state shown is what telemd holds (tick.dmi),
 * not what was last clicked. */
export function Buttons({ tick, notches, disabled, send }: ButtonsProps) {
  const d = tick?.dmi;
  const manual = d?.manual ?? false;
  const notch = d?.notch ?? 0;
  const handle = d?.handle ?? 0;
  const [flash, setFlash] = useState<string | null>(null);
  const press = (type: "ack" | "sos" | "override") => {
    send({ type });
    setFlash(type);
    setTimeout(() => setFlash((f) => (f === type ? null : f)), 600);
  };
  const pilot = (m: boolean, n: number, h: number) => send({ type: "pilot", mode: m ? "manual" : "auto", throttle: n, brake: h });
  return (
    <div className="stack">
      <div className="buttons" style={{ gridTemplateColumns: "1fr" }}>
        <button className="btn big" disabled={disabled} onClick={() => press("ack")} style={{ borderColor: colour.ok, background: flash === "ack" ? colour.ok : colour.panelRaised, color: flash === "ack" ? colour.bg : colour.text }}>ACK</button>
        <button className="btn" disabled={disabled} onClick={() => press("sos")} style={{ borderColor: colour.danger, background: flash === "sos" ? colour.danger : colour.panelRaised }}>SOS</button>
        <button className="btn" disabled={disabled} onClick={() => press("override")} style={{ borderColor: colour.warn, background: flash === "override" ? colour.warn : colour.panelRaised, color: flash === "override" ? colour.bg : colour.text }}>OVERRIDE</button>
      </div>
      <div className="stack" style={{ gap: 6 }}>
        <div className="muted" style={{ fontSize: font.tiny }}>DRIVING</div>
        <div className="segment">
          <button className={`btn ${!manual ? "on" : ""}`} disabled={disabled} aria-pressed={!manual} onClick={() => pilot(false, 0, 0)}>AUTO</button>
          <button className={`btn ${manual ? "on" : ""}`} disabled={disabled} aria-pressed={manual} onClick={() => pilot(true, 0, 0)}>MANUAL</button>
        </div>
      </div>
      {manual && (
        <>
          <div className="stack" style={{ gap: 6 }}>
            <div className="muted" style={{ fontSize: font.tiny }}>THROTTLE NOTCH <strong style={{ color: colour.text }}>{notch}</strong></div>
            <div className="segment">
              {Array.from({ length: notches + 1 }, (_, n) => (
                <button key={n} className={`btn ${n === notch ? "on" : ""}`} style={{ minWidth: 44, padding: 0 }} disabled={disabled} aria-pressed={n === notch} onClick={() => pilot(true, n, handle)}>{n}</button>
              ))}
            </div>
          </div>
          <div className="stack" style={{ gap: 6 }}>
            <div className="muted" style={{ fontSize: font.tiny }}>BRAKE HANDLE <strong style={{ color: colour.text }}>{Math.round(handle * 100)}%</strong></div>
            <div className="segment">
              {BRAKE_STEPS.map((h) => (
                <button key={h} className={`btn ${Math.abs(h - handle) < 0.01 ? "on" : ""}`} style={{ minWidth: 44, padding: 0 }} disabled={disabled} aria-pressed={Math.abs(h - handle) < 0.01} onClick={() => pilot(true, notch, h)}>{Math.round(h * 100)}</button>
              ))}
            </div>
          </div>
        </>
      )}
    </div>
  );
}
