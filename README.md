# Rakshak

> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*

Rakshak is a Kavach-style onboard train protection unit on QNX 8.0. It stops a train before a red signal when the loco pilot doesn't, using ETCS-style braking curves. Two supervision channels on separate cores must agree every 50 ms, or a QNX resource manager applies the emergency brake. If Rakshak fails, the train stops too.

All train, track and brake parameters are illustrative.

## Status

Milestones done: M0 (skeleton, build/deploy), M1 (libcurves: braking curves and supervision limits, tested against golden vectors from `tools/curves_ref.py`), M2 (common library, the `simd` plant and `inputd` frame builder; there is no protection yet, so a SPAD is expected), M3a (libatp: one supervision channel's pure state machine, host- and VM-tested), M3b (the vital processes: `braked`, two `atp` channels, `inputd` pulses, `trackd`, `faultctl`; the train now stops before a red signal), M4 (`telemd`, the Node bridge and the browser DMI with the observer view), M5 (fault injection with `faultctl` and `cpuhog`, the scenario and campaign scripts, `docs/RESULTS.md`), M6 (SLM: `config/rakshak-slm.xml`, `scripts/start_slm.sh`, the fault campaign under SLM; the evidence documents), N1 (rear-end protection: OVERRIDE gives ON_SIGHT, a same-direction train ahead is a peer target; scenario `rear_end`), N2 (the adhesion advisor: a small logistic regression on synthetic data in `qnx/advisord`, tighten-only; scenario `adhesion_ai`, run with the advisor stopped and running), N5 (a security policy: a type per process, only `atp_t` may connect to `braked`'s channel; `config/secpol/`, run `secpol`), N7 (`codelab/`: a standalone codelab on a fail-safe 2-out-of-2 voter with QNX pulses and a resource manager, in the format of github.com/qnx/codelabs; to be submitted as a pull request there).

## Requirements, build, demo and tests

**Host** (where Rakshak is built; checked on Ubuntu 22.04):

- Linux x86_64 (QNX SDP 8.0 supports Linux and Windows x86_64 hosts only; not macOS or ARM).
- **QNX Software Development Platform (SDP) 8.0 (8.0.6 update)**, installed here under `~/qnx800`; `source ~/qnx800/qnxsdp-env.sh` puts `qcc` on the path. The cross-compiler is **`qcc -Vgcc_ntox86_64`, gcc 12.2.0**.
- Host `gcc` (11.4.0 here), `make`, `python3` (3.10 or later), `ssh` and `scp`. The host tests and `tools/curves_ref.py` need nothing else.
- Node 20 or later and npm (22.16 here) and a browser, for the bridge and the DMI.

**Target:** the QNX 8.0 x86_64 VM under **QEMU** (KVM), with 4 vCPUs and 1 GB, created with
`mkqnximage --type=qemu --cpu=4 --ssh-ident=<your .pub> --sshd-pregen=yes --run`; `mkqnximage --getip` gives its address. Rakshak logs in over ssh as root.
Only QEMU was used; the brief also allows VMware and VirtualBox. `slm` and `slmctl` are not in the VM image: `make deploy` copies them from the SDP.

**Build and deploy**

```sh
cp .env.example .env              # set TARGET to the VM's IP (and RAKSHAK_DIR if /data/rakshak is not usable)
source ~/qnx800/qnxsdp-env.sh
make qnx                          # qcc -Vgcc_ntox86_64 -> build/qnx-x86_64/
make deploy                       # binaries, scripts, config/rakshak-slm.xml, and slm and slmctl from the SDP, to $RAKSHAK_DIR on the target
```

**Run the demo.** The simulation runs at real time (`normal` is 591 s of simulated time and `spad`, the demo of the red signal, 166 s, in the runs of `docs/RESULTS.md`).

```sh
ssh root@<ip> /data/rakshak/bin/start_slm.sh spad      # Rakshak under SLM (config/rakshak-slm.xml); scenarios: normal spad spad_sbfail curve_overspeed base campaign radio_loss rear_end adhesion_ai adhesion_ai_sbfail
cd host/bridge && npm install && npm run dev           # terminal 2: TCP 7400 (telemd) to WebSocket 7401
cd host/dmi    && npm install && npm run dev           # terminal 3: open http://localhost:5173 (cab display on the left, observer view on the right)
ssh root@<ip> /data/rakshak/bin/stop.sh                # when done (stops slm first)
```

Break something while it runs (as root on the target; `faultctl -h` lists the rest). The latch shows in the DMI; under SLM a killed process is started again by `slm`:

```sh
/data/rakshak/bin/faultctl -w kill atp-b           # EB within a frame (the latch is at most 1 frame after the kill, N5); SLM starts atp-b again; the pilot's ACK at standstill releases the brake
/data/rakshak/bin/faultctl -w corrupt a            # MISMATCH, EB within 2 frames
/data/rakshak/bin/faultctl -w stall atp-a 2        # TIMEOUT, EB within 2 frames
/data/rakshak/bin/slmctl "listall -v"              # what slm manages: state and pid of every component
```

`scripts/start_dev.sh [scenario]` starts the same processes without SLM and `scripts/restart.sh` starts a killed one by hand; it is the fallback launch path.

**Security policy (N5).** On a target built with `--secpol=secure` and the policy in `config/secpol/` both launch paths start every process with its type (`on -T`, or the `SLM:type` element); without a policy on the target the launchers leave the types out, so everything still runs on an image without one. The target is the image in `~/qnxvm-n5`.

```
source ~/qnx800/qnxsdp-env.sh
scripts/rk_secpol_build.sh                     # compiles config/secpol/system.pol + rakshak.pol -> build/secpol/secpol.{bin,pol}
cd ~/qnxvm-n5                                  # a directory with a copy of local/ (keeps the sshd host keys); its MAC differs from other VMs'
LC_ALL=C mkqnximage --type=qemu --cpu=4 --ssh-ident=$HOME/.ssh/id_ed25519.pub --sshd-pregen=yes --macaddr=52:54:00:d8:ae:6a \
    --secpol=secure --policy=$HOME/Hackathons/Rakshak/build/secpol/secpol.pol --clean
./run_vm.sh                                    # headless qemu with the options of "mkqnximage --run"; then mkqnximage --getip, TARGET in .env
```

**Build with `LC_ALL=C`.** mkqnximage orders the pieces of the start-up script by file name with `~` meant to sort last; in a UTF-8 locale (`en_US.UTF-8`) it sorts first, `startup.sh` then runs before the policy is pushed and the image does not come up properly.

`scripts/run_scenarios.sh secpol` runs the demo: the same uid 1001 opens `/dev/rakshak/brake` as `atp_t` and is refused as any other type. Under the policy only `atp_t` can connect to `braked` at all, so a shell, even root, cannot open or `stat` `/dev/rakshak/brake` or `/dev/rakshak/brake-status` (`cat` gives "Operation not permitted"), and `telemd` does not use them: it reads braked's state from the shared memory `/rakshak_brake_out`. To read the state as the operator use `faultctl status` (shared memory). `on -T telem_t -u 1002:1002 cat /dev/rakshak/brake-status` is refused too: `telem_t` has no connection to `braked_t` (N5 decision). `scripts/n5_dmi_check.sh` shows the DMI's data still flowing under the policy.

The adhesion advisor (N2) runs as `advisord` in both launch paths. To see what it changes, run the slippery-rail SPAD without it (`NO_ADVISOR=1 scripts/start_dev.sh adhesion_ai`, K_safe stays 0.9) and with it (`scripts/start_dev.sh adhesion_ai`, or `start_slm.sh`); in the DMI the advisor badge shows K in use, the model's p and the age of its advice, and the observer graph draws the EBI at the lowered K with the EBI at 0.9 dotted. `faultctl kill advisord` shows the fallback: after 5 without advice the channels are back at 0.9.

**Run the tests**

```sh
make host-test                         # libcurves vs the golden vectors, libatp, common library, plant, closed-loop scenarios, on the host
make qnx-test                          # the same tests built with qcc, copied to the VM with the golden files, and run there (needs TARGET)
(cd host/bridge && npm test); (cd host/dmi && npm test)
scripts/run_scenarios.sh               # every scenario, isolation run and single-fault run on the VM, about an hour; writes docs/RESULTS.md
scripts/fault_campaign.sh 10           # 8 fault types x 10, under SLM (SUPERVISOR=script for the old launch path); rewrites docs/RESULTS.md
scripts/rk_launch_compare.sh           # on the target: SLM starts the same processes, users, priorities, CPUs and abilities as start_dev.sh
```

## Limitations

Rakshak is a demonstration, not a safety product. The details, and the one rule of the brief that is not followed to the letter (TAG_MISSED), are in `docs/SAFETY_NOTES.md`.

Simplifications of the system:

1. Static track data (signal and tag positions, speed profile, gradients) is compiled into the onboard database. Real Kavach receives much of this from the Stationary unit. Dynamic data (aspects, temporary speed restrictions, other trains) does come by "radio" from `trackd`.
2. One input snapshotter (`inputd`) feeds both channels. The vote catches faults in the channels, not common-mode input faults. Frames carry a CRC and the channels range-check their inputs.
3. The braking maths is simplified from the ETCS braking-curve model (SUBSET-026 §3.13), as listed next.
4. Train and brake parameters are illustrative.
5. The DMI runs in a browser on the host, not on QNX.
6. Both channels share one VM, so there is no redundant hardware.

Simplifications of the braking maths versus ETCS:

1. No release speed (V_release = 0); SvL = EOA + 50 m.
2. For speed-decrease targets the EBD ends at V_target, with no extra speed margin at the target. This is more restrictive than ETCS.
3. T_traction is the full cut-off time (conservative). A_est is derived from measured speed.
4. The gradient is taken at the front end only. ETCS uses the most restrictive gradient under the train.
5. One set of brake parameters with a single K_safe, instead of ETCS's separate dry and wet rail factors.
6. No guidance curve, no section timers, no level transitions.
7. SB for an EOA target is held to standstill (simpler and conservative).

All results in this repository are about our own software, in frames, counts and metres. They make no claim about QNX performance, and VM timings are not representative.

## What's next

Not built yet (brief §4.2 and §15):

- Recording a live run (`inputd -r`, the channels' votes) and replaying it through libatp on the host (`host/replay`) to check every digest offline. The digest identity between host and VM is checked today on a synthetic closed loop in `test_atp`.
- N3 head-on, N4 degraded odometry as scenarios, N6 SOS.

## Documents

| File | What |
|---|---|
| `docs/PROJECT_BRIEF.md` | the build specification |
| `docs/ARCHITECTURE.md` | what the code does where the brief asks for it to be written down (blocking calls in vital code, decisions, departures) |
| `docs/EVIDENCE.md` | each QNX feature we use and where (file and function) |
| `docs/RESULTS.md` | generated from the run logs: scenarios, fault campaign, MVP rows |
| `docs/SAFETY_NOTES.md` | scope, non-goals, simplifications, the TAG_MISSED limitation |
| `docs/AI_USAGE.md` | which parts were AI-assisted and how they were checked |

## Build and deploy in detail (M0)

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
scripts/fault_campaign.sh [N]          # 8 fault types x N (default 10) on the 'campaign' scenario, under SLM (SUPERVISOR=script: start_dev.sh and the script restarts); rewrites docs/RESULTS.md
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
restart.sh braked|inputd|atp-a|atp-b|telemd|trackd      (starts a killed process as start_dev.sh did; not needed under SLM)
```

`-w` waits for braked (or the plant's fail-safe) to react and logs the frames it took. Every injection appends a line (frame k, monotonic time)
to `/tmp/rakshak/logs/faults.csv`. `make host-test` also runs `host/tests/test_scenarios.c`, a closed-loop run of the scenarios on the host.

#### M5 results (VM, 12 Dec 2026; frames, counts and metres only; full table in `docs/RESULTS.md`)

| Row of brief 4.1 | Result |
|---|---|
| M1 `spad` | PASS: IndS, WaS, SB at 2,026 / 2,236 / 2,278 m, stop 88.5 m before S2, no EB |
| M2 `spad_sbfail` | PASS: EB at 2,414 m, stop 148.4 m before S2 |
| M3 2oo2 fail-safe | Launched with `start_dev.sh` and the script restarting what it kills: PASS. Kill a channel: same frame (0 frames in these runs; since N5 the bound is at most 1 frame, see `docs/RESULTS.md`); stall or corrupt: within 2 frames (100 ms), every one of 40 injections at exactly 2, because `braked` evaluates frame K when K+1 appears (§10.2); kill `inputd`: 3 frames; kill `braked`: 1 frame (the plant's fail-safe EB). All 80 campaign injections were detected and all 80 were released again by the pilot's ACK. Under SLM (M6) the same campaign passes, with two rows judged by the owner's rule for kills that SLM masks, see below |
| M4 isolation | PASS: telemd killed, cpuhog at 49 (no latch), cpuhog at 51 on one channel (TIMEOUT, EB, auto-ACK, stops 24 m before S2) |
| M5 `radio_loss` | PASS (after a simd fix, below) |
| M6 DMI | manual check (by hand in a browser in M4; no script can judge it) |
| M7 evidence | PASS after M6: permission demo PASS, slog2 logs collected, SLM restarts a killed channel (20 of 20 kills in the campaign under SLM) |

Found by running on the VM: (1) the OBEY pilot of the brief ended `normal` in SB and EB, so it now plans on the indication curve (see
`docs/ARCHITECTURE.md`); (2) after a radio-timeout SB the train never moved again: the new permitted speed reached the pilot one tick before `braked`
dropped the SB, the plant locked the traction out and the pilot never closed the throttle. OBEY and AGGRESSIVE now keep the throttle closed while Rakshak's
command is applied; (3) the target's `sh` cannot use `|` in a `${var%%pattern}`, which silently emptied the first campaign.

#### M6 results (VM, 12 Dec 2026; frames, counts and metres only; full tables in `docs/RESULTS.md`)

| What | Result |
|---|---|
| `slm` on the VM | from the SDP, runs unchanged; its libraries are already in the image |
| SLM against `start_dev.sh` (`scripts/rk_launch_compare.sh`) | all 7 processes: identical priority, policy, uid, gid, runmask and abilities (the CONNECTION ability on `inputd` only); started in the order braked, simd, trackd, atp A, atp B, inputd, telemd. With N2 there are 8: `advisord` (uid 1002, 8 RR, CPU 0) is last, and the comparison was repeated and is identical |
| Campaign under SLM, the script restarts nothing | `kill atp-a` and `kill atp-b`: 20 of 20 detected in the same frame (before N5's bound of at most 1 frame), 20 of 20 started again by SLM (new pid, alive), 20 of 20 released again by the pilot's ACK. Stall and corrupt: 40 of 40 within 2 frames, as before |
| Campaign under SLM, `kill inputd` and `kill braked` | **PASS**, "masked by SLM restart (~2 ms) — safety property verified", by the owner's rule (a spec correction of 12 Dec 2026), proved for each of the 20 injections from a trace of `braked`'s output and the frame ring (`faultctl trace`, tables in `docs/RESULTS.md`). `kill inputd`: 0 of 10 latched, in all 10 the frame sequence has no gap in k (every step 1, CRC good) and `braked` stayed in RUN with its latch counters unchanged; the longest interval between two frames was 104 ms (150 ms is the INPUT_LOST threshold). `kill braked`: in all 10 the new `braked` started EB_LATCHED / INIT with EB applied, stayed latched, and went to RUN only after the pilot's ACK counter went up (14 to 16 frames after the restart); none came up in RUN. The script-supervised campaign (all 80 latched within the bounds) is kept as run `campaign_script` |

#### N1 results (VM, 13 Dec 2026; scenario `rear_end`; metres and km/h; the run is in `docs/RESULTS.md` and `docs/runs/rear_end/`)

`scripts/run_scenarios.sh rear_end` (real processes under `start_dev.sh`, simulated time 229 s). Train A starts on the 5,000 m tag, S3 is defective (UNKNOWN), train B stands at 6,300 to 6,700 m, the pilot is AGGRESSIVE.

| What | Result |
|---|---|
| Stops at S3 first | first standstill at 5,975.8 m (S3 at 6,000 m), no SB or EB on the way |
| OVERRIDE | the pilot presses it 5.0 s after the stop (t = 142 s); channel A goes to ON_SIGHT at standstill, 15 km/h ceiling |
| Overspeed SB | first SB at 20.52 km/h (ceiling 15 + 5.5), released at 14.97 km/h; no EB band reached |
| Passing S3 | at 16.7 km/h in ON_SIGHT: no TRIP, not counted as a SPAD |
| Peer target | TARGET_PEER, EOA 6,230 m (B's rear 6,300 - 20 - 50); SB at 6,209 m at 11.3 km/h, held to standstill |
| Stop | **6,223.0 m**: 7.0 m before the EOA, **77.0 m** from B's rear (limit: more than 20 m); SPADs 0, EB 0, latches 0 |

#### N2 results (VM, 13 Dec 2026; scenario `adhesion_ai`; metres; the table is in `docs/RESULTS.md` and the raw logs in `docs/runs/adhesion_ai_*/`)

The `spad` approach to a red S2 (3,000 m) on slippery rail (adhesion factor 0.75 on the true brakes, rain, inattentive pilot), run once with `advisord` stopped and once with it running; then the same with the service brake failed. Stop position is relative to the EOA (negative = short of the signal).

| Run | Advisor | Stop vs EOA | K_safe used | First I / W / SB / EB | Wheel-slide events |
|---|---|---|---|---|---|
| service brake works | stopped | **-22.0 m** | 0.90 | 1,994 / 2,238 / 2,282 / 2,660 | 27 |
| service brake works | running | **-26.0 m** | 0.73 (p 0.84) | 1,927 / 2,150 / 2,183 / no EB | 0 |
| service brake failed | stopped | **-7.5 m** | 0.90 | 1,994 / 2,238 / 2,282 / 2,429 | 37 |
| service brake failed | running | **-122.3 m** | 0.73, 0.70 once slides are seen | 1,927 / 2,150 / 2,183 / 2,334 | 37 |

- **With the advisor, the train stops before S2 in both runs, as required.** With the service brake working it needs no EB at all: the first SB comes 99 m earlier (2,183 m against 2,282 m) and the train stops with the SB alone. With the service brake failed the EB comes 95 m earlier and the stop is 115 m further from the signal.
- **Without the advisor the train did not overrun.** The brief expects the "off" run to stop past S2 (the reference model gives +24 m, and +67 m with the service brake failed). It did not: it stopped 22.0 m and 7.5 m short. The simulated train reaches only about 97 km/h before S2 (the model assumes 110), so it has less to lose; the margin without the advisor is thin (7.5 m with the service brake failed) but it is not an overrun. Nothing was tuned to make it overrun, and the result is recorded as it came out.
- **Tighten-only is proved, not assumed.** `test_atp` group 16 (host and VM): 220 combinations of advice (NaN, both infinities, negative values, values above 0.9, single flipped bits) and age (future, fresh, 5 s, stale): K_safe is always in [0.5, 0.9], advice older than 5 s or from the future is ignored, and EBI, SBI, W, P, I and the permitted speed are never later than without advice. On the VM, `faultctl kill advisord` makes the channels fall back from 0.73 to 0.90 in 5 s (advice age 5.15 s), and SLM starts `advisord` again with the sequence number continuing.
- **The model.** `tools/train_advisor.py`: logistic regression on synthetic data (rain, wheel-slide events per km, recent brake demand), 90.5% accuracy on its training set and 91.4% held out (always guessing the common class: 57.1%); `make host-test` checks that `coeffs.h` is what the script writes. Weights are constrained to be non-negative, which dropped the brake-demand feature (`docs/ARCHITECTURE.md`, N2).

### Target directory

`RAKSHAK_DIR=/data/rakshak`. On the QEMU VM (checked 12 Dec 2026) `/data` is a writable 63 MB disk partition, so files survive reboots. `/tmp/rakshak` would be lost on reboot; set `RAKSHAK_DIR=/tmp/rakshak` in `.env` only if `/data` is unavailable. Logs and pid files go to `/tmp/rakshak/logs` and `/tmp/rakshak/run` regardless (brief §13.3).

### Target tools (checked on the VM)

`on`, `slay`, `waitfor`, `pidin` and `slog2info` are present. **`slm` and `slmctl` are not in the VM image**; they are in the SDP (`$QNX_TARGET/x86_64/usr/sbin/slm`, `$QNX_TARGET/x86_64/bin/slmctl`) and `scripts/deploy.sh` copies them to `$RAKSHAK_DIR/bin`. Their libraries are
`libexpat.so.2` (in `/system/lib`), `libsecpol.so.1` and `libqh.so.1` (in `/proc/boot`), all on the VM's default library path, so nothing else is needed (checked with `ntox86_64-objdump -p $QNX_TARGET/x86_64/usr/sbin/slm | grep NEEDED`
and with `ldd` on the target). `slm` has no `-h`; with a wrong option it prints its usage.

### Launching under SLM (M6)

`scripts/start_slm.sh [scenario]` (as root on the target) starts `slm` with `config/rakshak-slm.xml`; `scripts/stop.sh` stops it, and the processes. The configuration starts the same seven processes as `start_dev.sh`, with the same users, priorities, CPUs, the CONNECTION
ability for `inputd`, and the same order, and `slm` starts any of `braked`, `atp-a`, `atp-b`, `inputd`, `trackd`, `telemd` again when it dies (`simd` is not restarted: it ends with the scenario). The mapping from the `on` options to the SLM elements and the decisions
(stateless dependencies, the recovery rate) are in `docs/ARCHITECTURE.md` (M6). `scripts/start_dev.sh` stays as a working fallback launch path.

```sh
ssh root@<ip> /data/rakshak/bin/start_slm.sh campaign
ssh root@<ip> /data/rakshak/bin/slmctl "listall -v"       # components, state and pid
ssh root@<ip> slog2info | grep ' slm: '                    # what slm saw and did
ssh root@<ip> /data/rakshak/bin/rk_launch_compare.sh       # SLM against start_dev.sh: same priority, policy, uid, gid, runmask and abilities
```

## License

Apache-2.0. See `LICENSE`.
