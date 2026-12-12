/* The only place that sets colours, type sizes and spacing. Restyle here.
 * Components read these values directly (SVG attributes) or through the CSS custom properties that applyTokens() puts on
 * :root (styles.css uses var(--...) and contains no colours or sizes of its own).
 * Rule from the brief: never colour alone; every colour below is paired with a text label or a shape in the components. */

export const colour = {
  // surfaces
  bg: "#0b0e13",
  panel: "#141922",
  panelRaised: "#1b2230",
  border: "#2c3647",
  // text (aim: 7:1 on bg for the numbers)
  text: "#f4f6fa",
  textMuted: "#a7b1c2",
  textDim: "#6f7a8c",
  // supervision status, one colour each (brief 16)
  statusNoS: "#e6eaf0",
  statusIndS: "#ffd23f",
  statusOvS: "#ff9f1c",
  statusWaS: "#ff7a00",
  statusIntS: "#ff3b3b",
  // signal aspects
  aspectRed: "#ff3b3b",
  aspectYellow: "#ffd23f",
  aspectGreen: "#3ddc84",
  aspectOff: "#2a3342",
  aspectUnknown: "#6f7a8c",
  // state colours
  ok: "#3ddc84",
  warn: "#ffb020",
  danger: "#ff3b3b",
  info: "#5aa9ff",
  dangerSoft: "#3a1a1f",       // banner background for an emergency
  scrim: "rgba(11, 14, 19, 0.72)", // dimming over a frozen pane
  // channels
  channelA: "#5aa9ff",
  channelB: "#c792ea",
  // graph series
  trace: "#f4f6fa",
  curveP: "#ffd23f",
  curveEbi: "#ff3b3b",
  mrsp: "#7f8ba0",
  mrspFill: "#1d2635",
  target: "#ff3b3b",
  trainA: "#5aa9ff",
  trainB: "#c792ea",
  gradient: "#3b4a63",
  tsr: "#ff9f1c",
  grid: "#232c3b",
  linkLost: "#ff3b3b",
} as const;

export const font = {
  family: `system-ui, -apple-system, "Segoe UI", Roboto, sans-serif`,
  mono: `ui-monospace, "SF Mono", Menlo, Consolas, monospace`,
  tiny: 12,
  small: 14,
  base: 16,
  large: 22,
  xlarge: 32,
  speed: 72,
  weightNormal: 400,
  weightBold: 700,
} as const;

export const space = {
  xs: 4,
  sm: 8,
  md: 12,
  lg: 16,
  xl: 24,
  touch: 48,        // minimum touch target
  radius: 8,
  cabWidth: 560,    // width of the cab pane
} as const;

export const status = {
  names: ["NoS", "IndS", "OvS", "WaS", "IntS"],
  labels: ["NORMAL", "INDICATION", "OVERSPEED", "WARNING", "INTERVENTION"],
  colours: [colour.statusNoS, colour.statusIndS, colour.statusOvS, colour.statusWaS, colour.statusIntS],
} as const;

/* Puts every token on :root as --colour-*, --font-*, --space-* custom properties. */
export function applyTokens(root: HTMLElement = document.documentElement): void {
  const set = (prefix: string, obj: Record<string, string | number>) => {
    for (const [k, v] of Object.entries(obj)) {
      const name = k.replace(/[A-Z]/g, (c) => "-" + c.toLowerCase());
      root.style.setProperty(`--${prefix}-${name}`, typeof v === "number" ? `${v}px` : v);
    }
  };
  set("colour", colour);
  set("font", { ...font, weightNormal: String(font.weightNormal), weightBold: String(font.weightBold) });
  set("space", space);
}
