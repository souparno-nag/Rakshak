import type { Curve, Hello, Tick } from "../protocol";
import type { Marker, TracePoint } from "../store";
import { DistanceSpeedGraph } from "./DistanceSpeedGraph";
import { LineSchematic } from "./LineSchematic";

export interface ObserverViewProps {
  hello: Hello | null;
  tick: Tick | null;
  curve: Curve | null;
  curveAll: Curve | null;
  history: TracePoint[];
  markers: Marker[];
}

/* The two pictures for judges and the video: the whole line with trains and signal aspects, and the distance-speed graph. */
export function ObserverView({ hello, tick, curve, curveAll, history, markers }: ObserverViewProps) {
  return (
    <div className="stack">
      <LineSchematic hello={hello} tick={tick} />
      <DistanceSpeedGraph hello={hello} tick={tick} curve={curve} curveAll={curveAll} history={history} markers={markers} />
    </div>
  );
}
