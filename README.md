# Rakshak

> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*

Rakshak is a Kavach-style onboard train protection unit on QNX 8.0. It stops a train before a red signal when the loco pilot doesn't, using ETCS-style braking curves. Two supervision channels on separate cores must agree every 50 ms, or a QNX resource manager applies the emergency brake. If Rakshak fails, the train stops too.

All train, track and brake parameters are illustrative.

## Status

Milestones done: M0 (skeleton, build/deploy), M1 (libcurves: braking curves and supervision limits, tested against golden vectors from `tools/curves_ref.py`), M2 (common library, the `simd` plant and `inputd` frame builder; there is no protection yet, so a SPAD is expected), M3a (libatp: one supervision channel's pure state machine, host- and VM-tested), M3b (the vital processes: `braked`, two `atp` channels, `inputd` pulses, `trackd`, `faultctl`; the train now stops before a red signal), M4 (`telemd`, the Node bridge and the browser DMI with the observer view), M5 (fault injection with `faultctl` and `cpuhog`, the scenario and campaign scripts, `docs/RESULTS.md`).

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
simd [-s scenario | -S file] [-T seconds] [--seed n] [-v] [--no-brake-interface] [-h]
inputd [-T seconds] [-v] [-h]
```

| Flag | Meaning |
|---|---|
| `simd -s name` | scenario: `normal`, `spad`, `spad_sbfail`, `base`, `campaign`, `radio_loss` (default `normal`) |
| `simd -T secs` | end the run after this many simulated seconds (default: the scenario's timeout) |
| `simd --seed n` | tacho noise seed (default: the scenario's), runs repeat exactly for a given seed |
| `simd -S file` | read the scenario name from the first line of a file (for the SLM config) |
| `simd --no-brake-interface` | **test only**: ignore `/rakshak_brake_out`, so simd runs before `braked` exists. Without it, a missing or stale `braked` applies the emergency brake (fail-safe) |
| `inputd -T secs` | exit after this many seconds (default: until SIGTERM) |
| `-v` | also log to stderr |

`scripts/m2_demo.sh [seconds] [scenario]` runs both on the VM with `on` (inputd on CPU 1 at priority 52 FIFO, simd on CPU 0 at 54 FIFO) and prints the logs. 

### Running Rakshak (M3b)

```sh
make qnx && make deploy                    # builds everything, copies binaries and scripts to $RAKSHAK_DIR/bin
ssh root@<ip> /data/rakshak/bin/start_dev.sh spad     # as root on the target; scenario: normal spad spad_sbfail base campaign radio_loss
ssh root@<ip> /data/rakshak/bin/stop.sh
scripts/m3b_check.sh run spad              # start, wait for the run to end, print summary, channel A transitions and braked events
scripts/m3b_check.sh kill-b                # base scenario: kill atp-b mid-run, restart by hand, auto-ACK resync
scripts/m3b_check.sh perm                  # device permissions as uid 1002
```

| Process | User | Priority, CPU | Flags |
|---|---|---|---|
| `braked` | root, device owned by 1001 | 55f, CPU 1 | `-u uid -g gid -v -h` |
| `atp -c A` / `-c B` | 1001 | 50f, CPU 2 / 3 | `-c A\|B -v -h` |
| `inputd` | 1003 (with the CONNECTION ability) | 52f, CPU 1 | `-T secs -v -h` |
| `simd` | 1004 | 54f, CPU 0 | `-s name \| -S file`, `-T secs`, `--seed n`, `--no-brake-interface`, `-v`, `-h` |
| `trackd` | 1004 | 30f, CPU 0 | `-s name \| -S file`, `-v`, `-h` |
| `faultctl` | root | n/a | `init`, `kill <name>`, `status` |

`faultctl kill <name>` reads `/tmp/rakshak/run/<name>.pid` (`braked`, `inputd`, `atp-a`, `atp-b`, `simd`, `trackd`).
Check the device permissions: `on -u 1002:1002 cat /dev/rakshak/brake` fails with "Permission denied" (EACCES) and
`cat /dev/rakshak/brake-status` works. See `docs/ARCHITECTURE.md` for where the code departs from the brief.

### The DMI and the observer view (M4)

Three pieces, none of them vital: `telemd` on the target (TCP 7400), the bridge on the host (TCP 7400 to WebSocket 7401) and the
browser page. `start_dev.sh` already starts `telemd`. On the host (Node 20 or later; `TARGET` comes from `.env`):

```sh
ssh root@<ip> /data/rakshak/bin/start_dev.sh spad     # scenario runs on the target
cd host/bridge && npm install && npm run dev          # WebSocket on :7401, reconnects to telemd every second
cd host/dmi    && npm install && npm run dev          # http://localhost:5173 (set VITE_BRIDGE_URL to use another bridge)
```

The left pane is the cab display (speed dial, permitted-speed hook, target distance, planning area for the next 4 km, cab signal,
mode, brake and radio badges, fault banner, ACK, SOS, OVERRIDE, and throttle and brake in MANUAL); the right pane is the
observer view (line schematic 0 to 12 km, distance-speed graph with the P and EBI curves and the I/W/SB/EB markers, both
channels side by side with the last 8 hex digits of the digest, the `braked` state and counters, the event log).
If the link to `telemd` or the bridge goes away the DMI freezes and says LINK LOST; it reconnects by itself. Killing `telemd`
does not change what Rakshak does (`scripts/m4_check.sh isolate`).

```
telemd [-p port] [-v] [-h]          bridge: npm run dev | npm run build && npm start | npm test | npm run watch
```

| Where | Command | What it checks |
|---|---|---|
| `host/bridge` | `npm test` | forwarding, reconnect, link messages, cached hello and events, command filter (fake telemd) |
| `host/bridge` | `npm run watch` | a browserless client: link changes, events and the tick rate |
| `host/dmi` | `npm test` | status hold (1 s), event and marker bookkeeping, banners, next signal, MRSP steps |
| `host/dmi` | `npm run build` | type check and production build |
| repo | `scripts/m4_check.sh isolate` | `spad` with `telemd` killed at t = 25 s and started again 12 s later; the bridge's view and simd's summary |

Colours, type sizes and spacing for the DMI are all in `host/dmi/src/tokens.ts`. The wire protocol is in the brief (8.4) with the
departures in `docs/ARCHITECTURE.md` (M4).

#### M4 results (VM, 12 Dec 2026; our software only, VM timings are not representative)

| Run | What happened | Result |
|---|---|---|
| `scripts/m4_check.sh isolate 25 12` | `spad`; `telemd` killed at sim t = 45 s, started again 12 s later | The train stopped at 2,911.5 m, 88.5 m before S2, no EB, no SPAD (simd summary). The bridge reported `telemd` lost at once and connected again by itself with a new hello; ticks resumed at 20 per second. The browser showed LINK LOST with the data frozen, then recovered |
| same, with a client that never reads connected during the run | telemd dropped 101 ticks for it, closed it after 5 s of unsent data; the other client kept 20.0 ticks per second | stop at 2,916.3 m, margin 83.7 m, no EB |
| DMI buttons in MANUAL (`ws` script against the bridge) | notch 6, brake 50 %, ACK (the second press within 100 ms is ignored), SOS, OVERRIDE | the plant followed notch and handle; the cab counters in the world object moved by one per press |

### Fault injection and results (M5)

```sh
scripts/run_scenarios.sh [run ...]     # all runs (about an hour: the simulation runs at real time), logs to build/runs/, then docs/RESULTS.md
scripts/fault_campaign.sh [N]          # 8 fault types x N (default 10) on the 'campaign' scenario; rewrites docs/RESULTS.md
scripts/fetch_logs.sh [run ...]        # copy /tmp/rakshak/logs/<run>/ from the target
python3 tools/summarize_runs.py build/runs -o docs/RESULTS.md
```

Runs: `normal spad spad_sbfail curve_overspeed radio_loss`, the isolation runs `iso_telemd_kill iso_hog49 iso_hog51`, the single-fault
runs `fault_kill_atp_a fault_kill_atp_b fault_stall_atp_a fault_corrupt_a fault_kill_inputd fault_kill_braked` and `perm`.
`docs/RESULTS.md` has one row per run (expected, observed, PASS or FAIL, stop position against the EOA, first I/W/SB/EB positions, latch
reasons) and the campaign table; results are in frames, counts and metres only. By hand, as root on the target:

```
faultctl [-w] init | kill <name> | stall <name> <s> | corrupt <a|b> | radio on|off | sbfail on|off |
         slip a <pct> <s> | tagskip <first_id> <count> | ack | status [-b]
cpuhog -p prio -C cpu-list -t seconds
restart.sh braked|inputd|atp-a|atp-b|telemd|trackd      (starts a killed process as start_dev.sh did)
```

`-w` waits for braked (or the plant's fail-safe) to react and logs the frames it took. Every injection appends a line (frame k, monotonic time)
to `/tmp/rakshak/logs/faults.csv`. `make host-test` also runs `host/tests/test_scenarios.c`, a closed-loop run of the scenarios on the host.

#### M5 results (VM, 12 Dec 2026; frames, counts and metres only; full table in `docs/RESULTS.md`)

| Row of brief 4.1 | Result |
|---|---|
| M1 `spad` | PASS: IndS, WaS, SB at 2,026 / 2,236 / 2,278 m, stop 88.5 m before S2, no EB |
| M2 `spad_sbfail` | PASS: EB at 2,414 m, stop 148.4 m before S2 |
| M3 2oo2 fail-safe | **FAIL on two bounds, as measured.** Kill a channel 0 frames, kill inputd 3, kill braked (plant EB) 1: PASS. Stall and corrupt: every one of 40 injections latched at 2 frames after the frame counter's value at the injection, the brief's bound is 1 (see the note in `docs/RESULTS.md`; the bound has not been changed). All 80 campaign injections were detected and all 80 were released again by the pilot's ACK |
| M4 isolation | PASS: telemd killed, cpuhog at 49 (no latch), cpuhog at 51 on one channel (TIMEOUT, EB, auto-ACK, stops 24 m before S2) |
| M5 `radio_loss` | PASS (after a simd fix, below) |
| M6 DMI | not automated (checked by hand in M4) |
| M7 evidence | partial: permission demo PASS, slog2 logs collected, SLM restart not done (no `slm` in this image) |

Found by running on the VM: (1) the OBEY pilot of the brief ended `normal` in SB and EB, so it now plans on the indication curve (see
`docs/ARCHITECTURE.md`); (2) after a radio-timeout SB the train never moved again: the new permitted speed reached the pilot one tick before `braked`
dropped the SB, the plant locked the traction out and the pilot never closed the throttle. OBEY and AGGRESSIVE now keep the throttle closed while Rakshak's
command is applied; (3) the target's `sh` cannot use `|` in a `${var%%pattern}`, which silently emptied the first campaign.

### Target directory

`RAKSHAK_DIR=/data/rakshak`. On the QEMU VM (checked 12 Dec 2026) `/data` is a writable 63 MB disk partition, so files survive reboots. `/tmp/rakshak` would be lost on reboot; set `RAKSHAK_DIR=/tmp/rakshak` in `.env` only if `/data` is unavailable. Logs and pid files go to `/tmp/rakshak/logs` and `/tmp/rakshak/run` regardless (brief §13.3).

### Target tools (checked on the VM)

`on`, `slay`, `waitfor` and `slog2info` are present. **`slm` is not present** in this VM image, so the dev launch path (`scripts/start_dev.sh`, brief §13.4) is the one to use for now; the SLM config (§13.5) will need an image that includes it.

## License

Apache-2.0. See `LICENSE`.
