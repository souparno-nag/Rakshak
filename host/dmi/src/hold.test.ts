import { expect, test } from "vitest";
import { HoldDown } from "./hold";

test("a rise is shown at once, a fall only after 1 s", () => {
  const h = new HoldDown(1000);
  expect(h.push(0, 0)).toBe(0);
  expect(h.push(2, 100)).toBe(2);       // rise: immediate
  expect(h.push(0, 300)).toBe(2);       // fall: held
  expect(h.push(1, 900)).toBe(2);       // still within 1 s of the 2
  expect(h.push(1, 1200)).toBe(1);      // the 2 is older than 1 s: now the highest of the last second
  expect(h.push(0, 2300)).toBe(0);
});

test("flicker between two statuses shows the higher one steadily", () => {
  const h = new HoldDown(1000);
  const seen: number[] = [];
  for (let t = 0; t < 3000; t += 50) seen.push(h.push(Math.floor(t / 50) % 2 === 0 ? 1 : 0, t));
  expect(seen.slice(1).every((v) => v === 1)).toBe(true);
});
