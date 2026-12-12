import { defineConfig } from "vite";
import react from "@vitejs/plugin-react";

// `npm run dev` serves on http://localhost:5173. The DMI connects to the bridge's WebSocket (port 7401) on the same host,
// or to VITE_BRIDGE_URL when set.
export default defineConfig({
  plugins: [react()],
  server: { host: true, port: 5173 },
  test: { environment: "node", include: ["src/**/*.test.ts"] },
});
