import { useEffect, useRef, useState, useSyncExternalStore } from "react";
import { chime } from "./chime";
import { HoldDown } from "./hold";
import { Store, type Snapshot } from "./store";

const defaultUrl = (): string => import.meta.env["VITE_BRIDGE_URL"] ?? `ws://${window.location.hostname || "localhost"}:7401`;

let store: Store | null = null;
export function getStore(): Store {
  if (!store) {
    store = new Store(defaultUrl());
    store.start();
  }
  return store;
}

export function useTelemetry(): Snapshot {
  const s = getStore();
  return useSyncExternalStore(s.subscribe, s.getSnapshot);
}

/* Wall clock that re-renders its component at `hz`, for things that must change when no data arrives (link lost). */
export function useNow(hz = 4): number {
  const [now, setNow] = useState(() => performance.now());
  useEffect(() => {
    const id = setInterval(() => setNow(performance.now()), 1000 / hz);
    return () => clearInterval(id);
  }, [hz]);
  return now;
}

/* The status the screen shows: a rise at once, a fall after 1 s (display only). While frozen the value does not change. */
export function useHeldStatus(value: number, frozen: boolean, nowMs: number): number {
  const hold = useRef(new HoldDown(1000));
  const shown = useRef(value);
  if (!frozen) shown.current = hold.current.push(value, nowMs);
  return shown.current;
}

/* Chime when the shown status rises to warning or intervention. */
export function useChime(shown: number): void {
  const prev = useRef(shown);
  useEffect(() => {
    if (shown >= 3 && prev.current < 3) chime();
    prev.current = shown;
  }, [shown]);
}
