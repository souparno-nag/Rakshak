/* usage: npm run dev   (or: npm run build && npm start)
 * TARGET: telemd's host, from the environment or the repo's .env. Optional: TELEMD_PORT (7400), BRIDGE_PORT (7401), BRIDGE_HOST (0.0.0.0). */
import { startBridge } from "./bridge.js";
import { resolveTarget, repoEnvPath } from "./env.js";

const target = resolveTarget();
if (!target) {
  console.error(`bridge: no TARGET. Set it in ${repoEnvPath()} or in the environment (TARGET=<ip of the QNX VM>).`);
  process.exit(2);
}
const stamp = () => new Date().toISOString().slice(11, 23);
startBridge({
  target,
  tcpPort: Number(process.env["TELEMD_PORT"] ?? 7400),
  wsPort: Number(process.env["BRIDGE_PORT"] ?? 7401),
  wsHost: process.env["BRIDGE_HOST"] ?? "0.0.0.0",
  log: (m) => console.log(`${stamp()} bridge: ${m}`),
}).catch((e: Error) => {
  console.error(`bridge: cannot start: ${e.message}`);
  process.exit(1);
});
