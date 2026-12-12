/* Where to find telemd: TARGET from the environment, else from the repo's .env (the same file the Makefile and the
 * scripts read). No dependency: .env is a plain KEY=value file with # comments. */
import { readFileSync } from "node:fs";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";

export function parseEnvFile(text: string): Record<string, string> {
  const out: Record<string, string> = {};
  for (const raw of text.split(/\r?\n/)) {
    const line = raw.trim();
    if (line === "" || line.startsWith("#")) continue;
    const eq = line.indexOf("=");
    if (eq < 1) continue;
    const key = line.slice(0, eq).trim();
    let val = line.slice(eq + 1).trim();
    if ((val.startsWith('"') && val.endsWith('"')) || (val.startsWith("'") && val.endsWith("'"))) val = val.slice(1, -1);
    out[key] = val;
  }
  return out;
}

export function repoEnvPath(): string {
  return resolve(dirname(fileURLToPath(import.meta.url)), "../../../.env");
}

export function resolveTarget(env: NodeJS.ProcessEnv = process.env, envFile = repoEnvPath()): string | undefined {
  if (env["TARGET"]) return env["TARGET"];
  try {
    return parseEnvFile(readFileSync(envFile, "utf8"))["TARGET"] || undefined;
  } catch {
    return undefined;
  }
}
