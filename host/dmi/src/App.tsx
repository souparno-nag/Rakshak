import { useState } from "react";
import { banners, brakeShown, nextSignal, primaryChannel } from "./derive";
import { setMuted, muted } from "./chime";
import { getStore, useChime, useHeldStatus, useNow, useTelemetry } from "./hooks";
import type { Command } from "./protocol";
import { BrakeBadge, FaultBanner, KSafeBadge, ModeBadge, RadioBadge } from "./components/Badges";
import { Buttons } from "./components/Buttons";
import { CabSignal } from "./components/CabSignal";
import { ChannelPanel } from "./components/ChannelPanel";
import { DistanceSpeedGraph } from "./components/DistanceSpeedGraph";
import { EventLog } from "./components/EventLog";
import { LineSchematic } from "./components/LineSchematic";
import { LinkStatus, linkInfo } from "./components/LinkStatus";
import { PlanningArea } from "./components/PlanningArea";
import { SpeedDial } from "./components/SpeedDial";
import { TargetDistance } from "./components/TargetDistance";
import { colour, font } from "./tokens";
import { clock, fmt1 } from "./units";

export function App() {
  const snap = useTelemetry();
  const nowMs = useNow(4);
  const [soundOff, setSoundOff] = useState(muted);
  const info = linkInfo(snap, nowMs);
  const { hello, tick, curve } = snap;
  const frozen = info.lost || info.neverConnected;
  const primary = primaryChannel(tick);
  const ch = primary?.ch ?? null;
  const shownStatus = useHeldStatus(ch?.status_i ?? 0, frozen, performance.now());
  useChime(frozen ? 0 : shownStatus);

  const send = (c: Command): boolean => getStore().send(c);
  const pos = ch?.pos_est ?? tick?.trainA?.front ?? 0;
  const vEst = ch?.v_est ?? (tick?.trainA ? (tick.trainA.v_tacho_a + tick.trainA.v_tacho_b) / 2 : 0);
  const next = nextSignal(hello, tick, pos);
  const tgtSig = ch && ch.tgt.kind === "EOA" ? hello?.track.signals.find((s) => s.id === ch.tgt.id) : undefined;
  const tgtLabel = !ch || ch.tgt.kind === "NONE" ? "NONE"
    : ch.tgt.kind === "EOA" ? `STOP at ${tgtSig?.name ?? "signal"}`
    : ch.tgt.kind === "SPEED" ? `${(ch.tgt.v * 3.6).toFixed(0)} km/h`
    : ch.tgt.kind === "END" ? "END OF LINE" : "TRAIN AHEAD";
  const hasTarget = !!ch && ch.tgt.kind !== "NONE";

  return (
    <div className="app">
      <section className="pane" aria-label="Cab display">
        <h2 className="pane-title">
          <span>Cab display (DMI)</span>
          <span style={{ display: "flex", gap: 8, alignItems: "center" }}>
            <button className="btn" style={{ minHeight: 32, padding: "0 8px", fontSize: font.tiny }} onClick={() => { setMuted(!muted); setSoundOff(!soundOff); }} aria-pressed={soundOff}>{soundOff ? "SOUND OFF" : "SOUND ON"}</button>
          </span>
        </h2>
        <div className="stack">
          <div className="row">
            <ModeBadge mode={ch?.mode ?? null} />
            <BrakeBadge brake={brakeShown(tick)} />
            <RadioBadge tick={tick} timeoutS={hello?.params["t_radio_timeout"] ?? 6} />
            <KSafeBadge tick={tick} />
          </div>
          <FaultBanner banners={banners(hello, tick, snap.events)} />
          <div className="cab-main">
            <div className="stack">
              <SpeedDial vEst={vEst} vPerm={ch?.v_perm ?? 0} vTarget={hasTarget ? (ch?.tgt.v ?? 0) : null} status={shownStatus} dim={frozen} />
              <TargetDistance dist={hasTarget ? ch!.d_target : null} label={tgtLabel} status={shownStatus} dim={frozen} />
            </div>
            <div className="stack">
              <CabSignal next={next} dim={frozen} />
              <Buttons tick={tick} notches={hello?.train.notches ?? 8} disabled={frozen} send={send} />
            </div>
          </div>
          <div>
            <div className="muted" style={{ fontSize: font.small, fontWeight: font.weightBold, letterSpacing: "0.08em" }}>PLANNING AREA · NEXT 4 KM</div>
            <PlanningArea hello={hello} tick={tick} curve={curve} pos={pos} dim={frozen} />
          </div>
        </div>
        {info.lost && <LinkOverlay title="LINK LOST" text={`Display frozen. Last data ${((info.dataAgeMs ?? 0) / 1000).toFixed(0)} s ago. Reconnecting every second. The protection does not depend on this screen.`} />}
        {info.neverConnected && <LinkOverlay title="CONNECTING" text="Waiting for the bridge and telemd." neutral />}
      </section>

      <section className="pane obs" aria-label="Observer view">
        <h2 className="pane-title" style={{ gridColumn: "1" }}>
          <span>Observer view · scenario <strong style={{ color: colour.text }}>{hello?.scenario ?? "--"}</strong> · t <strong style={{ color: colour.text }}>{tick ? clock(tick.t) : "--"}</strong> · frame {tick?.k ?? "--"} · front {fmt1(tick?.trainA?.front)} m</span>
          <LinkStatus info={info} />
        </h2>
        <div>
          <LineSchematic hello={hello} tick={tick} />
          <DistanceSpeedGraph hello={hello} tick={tick} curve={curve} history={snap.history} markers={snap.markers} />
        </div>
        <div className="obs-bottom">
          <ChannelPanel hello={hello} tick={tick} />
          <div className="event-pane">
            <div className="muted" style={{ fontSize: font.small, fontWeight: font.weightBold, letterSpacing: "0.08em", marginBottom: 6 }}>EVENT LOG</div>
            <EventLog events={snap.events} />
          </div>
        </div>
        {info.lost && <LinkOverlay title="LINK LOST" text="Observer view frozen." />}
      </section>
    </div>
  );
}

function LinkOverlay({ title, text, neutral }: { title: string; text: string; neutral?: boolean }) {
  return (
    <div className="overlay" role="alert">
      <div className="overlay-card" style={neutral ? { borderColor: colour.border } : undefined}>
        <h2 style={neutral ? { color: colour.text } : undefined}>{title}</h2>
        <div style={{ maxWidth: 340, color: colour.textMuted }}>{text}</div>
      </div>
    </div>
  );
}
