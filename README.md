# Rakshak

> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*

Rakshak is a Kavach-style onboard train protection unit on QNX 8.0. It stops a train before a red signal when the loco pilot doesn't, using ETCS-style braking curves. Two supervision channels on separate cores must agree every 50 ms, or a QNX resource manager applies the emergency brake. If Rakshak fails, the train stops too.

All train, track and brake parameters are illustrative.

## Status

Milestones done: M0 (skeleton, build/deploy), M1 (libcurves: braking curves and supervision limits, tested against golden vectors from `tools/curves_ref.py`), M2 (common library, the `simd` plant and `inputd` frame builder; there is no protection yet, so a SPAD is expected), M3a (libatp: one supervision channel's pure state machine, host- and VM-tested; the `atp` and `braked` processes come next).

## Build and run (M0)

The target VM's IP changes when it is rebuilt (`mkqnximage --getip`). It lives in one place, `.env`:

```sh
cp .env.example .env      # then edit TARGET if the VM's IP changed
source ~/qnx800/qnxsdp-env.sh
make qnx                  # builds build/qnx-x86_64/hello
make deploy               # or: scripts/deploy.sh [ip]   (uses TARGET from .env)
scripts/run_remote.sh hello   # or: scripts/run_remote.sh <ip> hello
```

`TARGET=<ip> make deploy` and an explicit IP argument both override `.env`.

### Tests

```sh
make host-test    # libcurves vs golden vectors, host gcc
make qnx-test     # same tests built with qcc, deployed with the golden files, run on the VM (needs TARGET)
make golden       # regenerate host/tests/golden/*.csv from tools/curves_ref.py (never edit them by hand)
```

### Processes (M2)

Runtime files and logs go to `/tmp/rakshak/` on the target (not `/data`, which is small): pid files in `run/`, `<name>.csv` event logs and `summary.csv` in `logs/`. Every process also logs to slog2 under its own name (`slog2info | grep simd`).

```
simd [-s scenario] [-T seconds] [-S seed] [-v] [--no-brake-interface] [-h]
inputd [-T seconds] [-v] [-h]
```

| Flag | Meaning |
|---|---|
| `simd -s name` | scenario: `normal`, `spad`, `spad_sbfail`, `base`, `campaign`, `radio_loss` (default `normal`) |
| `simd -T secs` | end the run after this many simulated seconds (default: the scenario's timeout) |
| `simd -S seed` | tacho noise seed (default: the scenario's), runs repeat exactly for a given seed |
| `simd --no-brake-interface` | **test only**: ignore `/rakshak_brake_out`, so simd runs before `braked` exists. Without it, a missing or stale `braked` applies the emergency brake (fail-safe) |
| `inputd -T secs` | exit after this many seconds (default: until SIGTERM) |
| `-v` | also log to stderr |

`scripts/m2_demo.sh [seconds] [scenario]` runs both on the VM with `on` (inputd on CPU 1 at priority 52 FIFO, simd on CPU 0 at 54 FIFO) and prints the logs. Until the channels exist, `inputd` logs one line per second instead of sending frame pulses.

### Target directory

`RAKSHAK_DIR=/data/rakshak`. On the QEMU VM (checked 12 Dec 2026) `/data` is a writable 63 MB disk partition, so files survive reboots. `/tmp/rakshak` would be lost on reboot; set `RAKSHAK_DIR=/tmp/rakshak` in `.env` only if `/data` is unavailable. Logs and pid files go to `/tmp/rakshak/logs` and `/tmp/rakshak/run` regardless (brief §13.3).

### Target tools (checked on the VM)

`on`, `slay`, `waitfor` and `slog2info` are present. **`slm` is not present** in this VM image, so the dev launch path (`scripts/start_dev.sh`, brief §13.4) is the one to use for now; the SLM config (§13.5) will need an image that includes it.

## License

Apache-2.0. See `LICENSE`.
