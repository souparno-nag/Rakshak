# Architecture notes

The full design is in `PROJECT_BRIEF.md` sections 7 to 10. This file records what the code actually does where the
brief asks for it to be written down.

## Blocking calls in vital code (brief section 12 and 14)

Allowed: `MsgReceive` on the process's own channel, and the devctl to `braked` (vital to vital).

| Process | Class | Blocking call in its loop | Elsewhere |
|---|---|---|---|
| `inputd` | vital | `MsgReceive` on its own channel (timer pulse every 50 ms) | Startup only: `rk_shm_open_ro` waits (sleeps 50 ms between tries) for `/rakshak_world`; this happens before the loop and is interruptible by SIGTERM. Optional inputs (radio, advice, brake_out, status) are opened with a single non-blocking try once a second |
| `atp` A and B | vital | `MsgReceive` on its own channel; the `devctl` VOTE to braked (vital to vital, client to a higher-priority server) | Startup: `rk_shm_open_ro` and `brake_connect` retry without blocking (a failed connect is retried every 100 ms from the pulse loop) |
| `braked` | vital | `dispatch_block` (a `MsgReceive` on its own channel) only | Opens the frames object with single non-blocking tries |

`advisord` (N2, non-vital) is not in this table because no vital process ever waits on it. Its own loop blocks only in `MsgReceive` on its
own channel (a 100 ms timer pulse; it publishes once per simulated second); it never sends a message to anyone.

`simd` (class simulation) also waits only on its own channel (`MsgReceive`, 10 ms timer pulse) and opens its optional
inputs with a single non-blocking try once a second.

## Shared memory

Created by the single writer (mode 0644, never truncated), read-only for readers, wrapped in a seqlock except the
frames ring (`common/rk_msgs.h`, `common/rk_seqlock.h`). Names are `RK_SHM_*` in `rk_msgs.h`.

## Plant behaviours worth knowing

- With no brake interface (`braked` missing or its heartbeat stale), `simd` commands EB at once; the EB effort builds
  up over T_BE = 3.5 s and traction is cut 0.5 s after the command, so a train that is waiting at a notch creeps
  roughly 0.2 m/s before it is held.
- Low adhesion (N2). `f_adh` scales the true SB and EB deceleration (brief 11.2). The demand is the stronger of the two brakes before that
  scaling; it is a wheel slide when it is above `RK_ADH_LIMIT_MPS2 * f_adh` (0.95 m/s^2 times f_adh: the dry rail supports the strongest EB band).
  The plant counts one slide event when a slide starts and one more for every second it lasts (wheel-slide protection cycles), and `simd`
  publishes the count in the world's `slide` field. With f_adh 0.75 the SB (0.6) does not slide and the EB does, so slide events appear once
  the EB is used. The slide events change nothing in the physics.
- Pilot models need channel A's status for v_perm. Until `atp` exists, OBEY falls back to the speed limits only and
  cannot stop at signals; INATTENTIVE never uses it.

## libatp (M3a): decisions on ambiguous rules

`libatp/atp.[ch]` implements brief sections 9.5 to 9.9. Where the brief left a rule open, this is what the code does
(each is covered by a test in `host/tests/test_atp.c`):

1. **Trip memory.** "pos_min > EOA of a RED or UNKNOWN signal" cannot be memoryless: after POST_TRIP the passed signal
   would trip again. The state keeps `sig_cleared`, the highest signal index already passed. Each cycle, signals
   beyond it with position < pos_min are "passed"; in FS a RED or UNKNOWN one trips, and either way the watermark
   advances. Signals located before the last tag read are ignored, so a mission that starts mid-line does not trip on
   signals behind it. A resync resets the watermark, so a restarted channel still trips on a red signal the train is
   past (as the brief requires), on the step after the resync.
2. **TAG_MISSED release.** The brief says a fault SB is released by an ACK "once the condition has cleared", but the
   missed-tag condition can only clear by reading a tag, which a stopped train cannot do. The ACK at standstill
   acknowledges the misses (counter reset); the next tag read re-anchors the position.
3. **Resync and the radio.** `rk_atp_state_from_frame` gives FS when a tag has been read and any radio message has been
   received (`radio_seq != 0`), as the brief's "no tag or radio yet" says. A stale radio then produces RADIO_TIMEOUT SB
   on the same step, so the STANDBY to FS rule "radio fresh" is enforced either way.
4. **Resync step.** On the resync step the TRIP check is skipped; it runs on the next step.
5. **Peers (N1) and SOS.** A valid same-direction peer whose front is ahead of `pos_min` is an EOA target at rear - 20 m - 50 m
   (reason TARGET_PEER, SB held to standstill like a signal EOA). Peers come in the radio message, so they are used only while the
   radio is fresh; when it times out they are dropped and RADIO_TIMEOUT (SB) applies. A valid peer with a non-finite number is
   INPUT_INVALID (EB), not a peer to ignore. Opposing peers (N3) are not used yet and there is no SOS reaction (N6); the reason bits
   are reserved. The active target is the one with the lowest permitted speed; when several give the same speed (all far away, at the
   ceiling) it is the nearest, so a train ahead is shown before the end of the line. The new behaviour needed no new state, so the
   digest (which hashes every field of `rk_atp_state_t`, `os_sig` included) already covers it; `test_atp` checks that two channels
   give identical votes and digests with a peer in the frames.
5a. **ON_SIGHT (N1).** OVERRIDE at standstill within 200 m before the first RED or UNKNOWN signal gives ON_SIGHT: that signal is skipped
   for the EOA and for TRIP, the ceiling is 15 km/h (SB above 20.5, released at 15 or less). It ends at 1,000 m after the overridden signal,
   or when `pos_min` passes the next signal (the one after it) if that shows proceed. Peers are not skipped.
5b. **Plant and wayside for N1.** `simd` puts train B in `/rakshak_world` from the scenario (`b_*` fields of `rk_scenario_t`); `trackd`
   copies it into the radio peers (id 2; A is 1) at 1 Hz and uses it for block occupancy. A forced aspect of `RK_FORCE_UNKNOWN` is sent as
   aspect UNKNOWN. The AGGRESSIVE pilot obeys like OBEY until it has pressed OVERRIDE (5 s after stopping at the defective signal), then
   aims for 60 km/h and keeps the throttle open, so after the first SB the traction lockout stays and it does not creep up on B between
   brake releases. `simd` does not count passing a danger signal as a SPAD while channel A reports ON_SIGHT (the OVERRIDE is the authority).
6. **SBI with the odometry margin.** SBI = min(SBI1, SBI2 - (pos_max - pos_est)) for EOA targets, SBI2 - margin for SPEED
   targets, W/P/I derived from that SBI. Implemented in libcurves as `rk_limits_m` and `rk_permitted_speed_m`; the
   original functions are the margin = 0 case, so the golden vectors still apply unchanged.
7. **Which positions are compared.** EBI against pos_max; SBI, W, P, I against pos_est (as in 9.7).
8. **SPEED targets.** Drops are found from the static profile and active TSRs at segment starts and TSR ends; the 5
   nearest within 6 km of pos_max are kept; a drop is relevant only while v_est > V_target and pos_max < position.
   The SPEED SB latch is released when no relevant SPEED target has pos_est >= P at the current speed.
9. **v_perm** is the minimum of MRSP_here and the permitted speed of every relevant target, and 0 in STANDBY, TRIP or
   while an EB latch or a hold-to-standstill SB latch is active. The active target is the one with the lowest permitted
   speed.
10. **Frame checks.** Magic, version, CRC, finite and non-negative speeds. A bad frame votes EB (INPUT_INVALID, latched,
    cleared by an ACK at standstill). A k that is not previous k + 1 sets `gap`, which forces EB until a resync.
11. **Curve cache.** `rk_atp_state_t` owns a cache of curves keyed by (kind, position, v_target, K); it is not hashed
    because it is a pure function of hashed state. The test run wipes it every 7 frames in one channel and the digests
    stay identical.
12. **a_est** uses `v_hist[19]` (20 frames back) against the current v_est over 1.000 s; `v_hist[0]` is the previous frame.

## M3b: running the processes, and where the code departs from the brief

Process wiring (`scripts/start_dev.sh <scenario>`): braked (root, 55f, CPU 1) creates the devices; simd and trackd
(uid 1004); atp A (CPU 2) and B (CPU 3) (uid 1001); inputd (uid 1003). Shared-memory objects are 0644 and owned by their
single writer; start_dev.sh clears old ones first because a different user cannot reopen them.

Departures from the brief, each found by running on the VM (items 1, 2, 3 and 5 are now written into the brief itself, in
sections 8.3, 10.2, 12 and 13.4; the rest are implementation notes):

1. **inputd needs `PROCMGR_AID_CONNECTION`.** Brief 13.4 starts inputd as plain `-u 1003:1003`, but `MsgSendPulse` to a channel
   owned by another user returns EPERM without that ability. `start_dev.sh` adds `-A connection,allow,nonroot`; the SLM
   config in M6 needs the equivalent. (`ConnectAttach` itself succeeds, only the pulse fails.)
2. **braked keeps a short history of votes per channel (8 deep, indexed by k) and looks the vote for K-1 up by k.** Brief 10.2
   keeps one "latest vote" per channel, but a channel votes for frame K within microseconds of its pulse, so by the time
   braked's 10 ms tick sees `latest_k = K` the stored vote is already K and every evaluation of K-1 would be a TIMEOUT. The
   rule is unchanged: when latest_k moves to K, the votes for K-1 are evaluated.
3. **latch() only records and counts the first reason of a latched episode.** While already latched, further failures
   (for example TIMEOUT every frame after a channel died) only reset `agree_count`, so the event ring and counters keep the
   cause rather than a flood of consequences. braked logs a "still latched" line at most once a second.
4. **Automatic pilots close the throttle when standing with braked latched.** Otherwise the EB at mission start (throttle
   open, EB commanded for more than 0.5 s) sets the traction lockout, which then never clears. After a Rakshak intervention
   while moving, the throttle still stays up, as 11.4 says.
5. **Priorities.** A pulse lifts the receiving thread to the pulse's priority while it handles it, so a pulse sent with -1
   made atp run at inputd's 52. inputd now sends frame pulses at an explicit `RK_FRAME_PULSE_PRIO` (50), and `pidin`
   shows atp at 50f. Brief 8.3 says the same now.
6. **slog2 buffer-set names** replace the hyphen with an underscore: `atp-a` is `atp_a` in `slog2info`.
7. **Statuses can flicker around a limit** (IndS/NoS, OvS/WaS) because tacho noise moves v_est across the limit from frame
   to frame. The commands (SB, EB) are latched and do not flicker. There is no hysteresis in 9.7.

## M4: telemd, the bridge and the DMI

`qnx/telemd/main.c` is the only non-vital process so far. It is one thread with one `poll()` loop (class non-vital, 10 RR,
CPU 0, uid 1002), so it has no blocking call that anything vital could ever wait behind:

| Process | Class | Blocking call in its loop | Never does |
|---|---|---|---|
| `telemd` | non-vital | `poll()` on the listen socket and the client sockets, with a timeout to the next 50 ms tick. All sockets are non-blocking (`send`, `recv`, `accept` return EAGAIN) | MsgSend to any process; wait for a client; open a shared-memory object blocking (single non-blocking try once a second) |

What it reads: every shared-memory object read-only through the seqlock (a failed read keeps the previous copy); what it writes:
only `/rakshak_dmi_cmd`. The tick, hello and event lines are SI units (m, m/s, s); the DMI converts to km/h.

Decisions where the brief leaves room:

1. **Slow clients lose ticks, not the process.** Each client has a 96 kB output buffer. At every 50 ms tick, a client that still
   has unsent bytes is skipped (counted); events are queued for every client, and a client whose buffer cannot take an event is
   closed (the bridge reconnects and gets the recent events in the new hello). A client with unsent data for 5 s is closed.
   Up to 4 clients (the bridge, plus spare connections for `nc` and tests).
2. **The curve is not in every tick.** The curve samples are recomputed at 2 Hz and put in the tick that follows (and in a client's
   first tick); the DMI keeps the last one. A tick without `curve` is the normal case. Positions in `curve.x` are absolute
   (multiples of 50 m, from the front's 50 m cell, 81 points), so the train moves along a curve that is at most 0.5 s old.
3. **What the curve is.** `vperm[i]` is `rk_permitted_speed_m` for the active target of the channel status (A, or B when A is
   silent) with the MRSP over the train (rear to front, with the active TSRs of the radio message) at x_i, and the odometry
   margin of that channel; `vebi[i]` is the highest speed at which the target's EBI is not yet passed with the front at x_i
   (`pos_max <= EBI`), capped at the MRSP plus its EBI offset. Both are bisected with the same libcurves calls the channels use,
   with a_est = 0; the vote's own `v_perm` can be lower (it is 0 while an SB latch is held), the curve is the planning picture.
   Checked on the VM against channel A's `v_perm`: equal up to the SB latch.
4. **Events.** braked's ring has no "what" field, so telemd decodes it: (INIT, 2) is START, (NONE, 0|1) is HELLO, (NONE, 2) is
   RELEASED, any other reason is a latch and the reason is the code, the channel the detail. Mode changes, command changes (NONE,
   SB, EB) and upward status changes of each channel are reported as `atp.A` and `atp.B` events; a status that flickers around
   a limit is reported only when it rises above the highest status of the current episode, and an episode ends after 2 s of NoS.
   The hello carries the last 64 events, so a new client sees what it missed; the bridge keeps the same list up to date for
   clients that connect later.
5. **A dead source is visible, not hidden.** Every tick has `age.world|brake|frames|a|b`, the seconds since that source last
   changed (-1: never). The DMI turns it into "channel A not updating", "simulation not updating" and so on. A source whose
   writer has been silent for 3 s is re-opened (a writer that was restarted by `stop.sh` and `start_dev.sh` creates a new object);
   the age keeps growing across the re-open.
6. **Controls.** `pilot` sets `manual`, `notch` (0 to 8, rounded) and `handle` (0 to 1) in `/rakshak_dmi_cmd`; leaving manual
   zeroes both. ACK, SOS and OVERRIDE increment counters (100 ms debounce per button). On a restart telemd keeps the counters
   it finds in the object (simd diffs them) and starts in auto. When the last client disconnects while the DMI is driving,
   telemd closes the throttle; if telemd is killed instead, the last notch stays. Rakshak still brakes either way (P7: the DMI can
   only ask for an ACK, which the channels evaluate). The tick echoes `dmi` (manual, notch, handle, counters), so the buttons show
   what simd will see, not what was clicked.

The bridge (`host/bridge`) forwards ticks untouched and parses only `hello` and `event` lines to keep the cached hello (with its
events) for clients that connect later. It adds `{"type":"link","telemd":bool}` so the DMI can say "link lost" at once; the DMI also
treats 1 s without a tick as a lost link (a bridge that died, a half-open connection). The bridge reconnects to telemd every second
and treats 2 s of silence from telemd as a dead link.

The DMI (`host/dmi`) keeps everything it draws from the last tick: when the link is lost nothing updates, a banner says
"LINK LOST", and the buttons are disabled. The status shown (dial, target bar) is the highest of the last second (`hold.ts`): a
rise shows at once, a fall after 1 s; this is display-only and the commands are untouched. All colours, type sizes and spacing
are in `host/dmi/src/tokens.ts`.

## M5: fault injection, the isolation runs and the OBEY pilot

**faultctl** (root, `qnx/faultctl/main.c`) is the only writer of `/rakshak_fault`; every command is a read-modify-write under the seqlock so
that a `slip` that restores the tacho scale cannot undo a `radio off` made meanwhile. Commands that take a duration (`stall`, `slip`) block
for that long, so scripts run them in the background when they need to. `ack` does not touch `/rakshak_dmi_cmd` (telemd is its only
writer): it increments `ack_cnt` in the fault object, and simd adds the difference to the cab counter exactly as it does for the DMI's
presses (the pilot's cab path, one counter owned by simd). With `-w`, `kill`, `stall` and `corrupt` also watch the reaction and log it:
braked's event ring grows by a latch (reason MISMATCH or later), or the plant's fail-safe flag is set (braked dead). Polling is every
millisecond, and the result is a count: *frames* = the larger of the growth of `latest_k` and of braked's 10 ms tick counter divided by 5
(rounded); the second term is what measures a dead inputd, where `latest_k` stands still. Every injection appends
`mono_s,k,fault,arg,detected,frames,reason,ticks` to `/tmp/rakshak/logs/faults.csv`.

**cpuhog** (root) pins one FIFO thread per CPU in the list with `ThreadCtl(_NTO_TCTL_RUNMASK, mask)` and `pthread_setschedparam`. The isolation
runs use it above and below the channels' priority 50.

**Scripts.** `rk_launch.sh` holds the one launch line per process (used by `start_dev.sh` and `restart.sh`, so a restarted process is started exactly
as the original). `rk_run.sh <run>` does one run on the target (start, inject at a simulated time, wait for simd, collect into
`/tmp/rakshak/logs/<run>/`), `rk_campaign.sh N` the fault campaign. The host scripts `run_scenarios.sh`, `fault_campaign.sh` and `fetch_logs.sh`
call them over ssh, fetch the logs to `build/runs/` (the small evidence files also to `docs/runs/`) and run `tools/summarize_runs.py`.
The expectations live in `summarize_runs.py`; a missing run is NOT RUN, never PASS.

**OBEY pilot (changed in M5).** The brief's OBEY (3 km/h under the limits and under channel A's `v_perm`, comfort braking at 0.4 m/s^2) did not
finish `normal` without SB and EB: the indication curve asks for braking about 900 m before the 75 km/h curve at 4,200 m, a 0.4 m/s^2 plan
starts about 550 m before it, and the pilot's brake control had a dead band. The host closed-loop test (`host/tests/test_scenarios.c`:
plant, pilots, one channel and a mini braked at 50 ms per cycle, with tacho noise) reproduced the VM's numbers (spad: stop 2,909.8 m on the
host, 2,911.5 m on the VM) and was used to tune. OBEY now plans every speed drop and the stop at a red signal as the indication curve does
(`v = -a*T + sqrt((a*T)^2 + vt^2 + 2*a*d)` with a = 0.5 m/s^2 and T = 17.5 s, the lead that T_BS + T_DRIVER + T_INDICATION need), aims 5 km/h
under `v_perm`, stops 25 m short of the red signal, and brakes at once when channel A reports IndS or worse. The other pilot models are unchanged.
On the host `normal` now has one IndS (at 3,289 m) and no OvS, WaS, SB or EB, and stops 24 m before S6; it takes about 10 minutes, not
the brief's 7.

**Scenario `curve_overspeed`** (brief 11.5) is added to `common/rk_scenarios.c`; its run ends at 150 s.

**Throttle while Rakshak brakes (found on the VM).** In `radio_loss` the train stopped on the radio-timeout SB and never moved again: after the ACK,
channel A's new permitted speed reached simd 10 ms before braked dropped the applied SB, the OBEY pilot opened the throttle at once, and the plant's
rule (traction is cut 0.5 s after a Rakshak command and stays cut until the throttle returns to notch 0) locked it out for good, because the SB had
been applied for 25 s by then. The host closed-loop test could not show it (its mini braked has no such delay). OBEY and AGGRESSIVE now keep the
throttle closed while `rak_cmd` is not NONE; INATTENTIVE and OVERSPEED keep it up on purpose (brief 11.4).

**Stall and corrupt: within 2 frames.** Every stall and corrupt injection in the campaign (40 of 40) latched at frame k_inj + 2. By brief 10.2 braked evaluates
frame K when frame K+1 appears, and a fault injected during frame k_inj first affects k_inj + 1, so k_inj + 2 is the earliest possible. The project owner
set the bound to 2 frames (100 ms), counted from the frame current at the injection, and the brief (1, 4.1 M3, 7.5) and `tools/summarize_runs.py` say so.

**Target shell.** The VM's `sh` does not support `|` inside `${var%%pattern}` (it returns an empty string); the scripts use `:` as the field delimiter.

## N2: the adhesion advisor

`qnx/advisord` is the second non-vital process after `telemd` (8 RR, CPU 0, uid 1002). Once per simulated second it reads `/rakshak_world`
(rain flag, train A's position, wheel-slide events, brake efforts), computes three features and publishes `k = 0.9 - 0.2 p` in
`/rakshak_advice` with a sequence number and the model's `p`. `inputd` copies it into the frame; `libatp` takes
`k_used = clamp(advice, 0.5, 0.9)` when the advice is fresh (first seen at most 5 s ago) and positive, and 0.9 otherwise. The advisor can
therefore only make the braking curves more cautious, and a dead advisor means 0.9 after 5 s. `test_atp` group 16 sweeps 22 advice values
(NaN, both infinities, negatives, values above 0.9, single flipped bits) against 10 ages and shows K_safe stays in [0.5, 0.9], stale
or future-dated advice is ignored, and EBI, SBI, W, P, I and the permitted speed are never later than without advice.

- **The model.** A logistic regression on synthetic data (brief 6, rule 10), trained by `tools/train_advisor.py` in pure Python (a seeded
  generator, Newton's method; no numpy or scikit-learn) and written to `qnx/advisord/coeffs.h`, with four reference vectors that
  `host/tests/test_advisor.c` checks the C code against. `make host-test` also runs `train_advisor.py --check`, which fails if the committed
  header is not what the script writes. Only the generator is committed, never a dataset.
- **Features.** Rain (0 or 1); wheel-slide events per km over the last 2 km travelled (at least a 0.5 km denominator, capped at 10); mean brake
  demand over the last 60 s as a fraction of the dry limit. The pure code is `qnx/advisord/advisor.h`, shared by `advisord` and the tests.
- **Weights constrained to be non-negative.** The unconstrained fit gives the demand a negative weight (in the synthetic world a train
  that brakes hard without sliding is probably on dry rail), which would make K rise when a train on wet rail starts braking. The trainer
  therefore drops a feature whose weight would be negative and refits; the shipped model uses rain and slide events only (demand weight 0).
  Both fits and their held-out accuracy are written in the header of `coeffs.h`.
- **The advisor reads the world's truth** (rain flag, position, slide events, brake efforts), as `trackd` does. It stands in for what a
  real unit would get from its own sensors, and it is non-vital, so nothing in the vital path depends on it being right.
- **A restart goes on counting.** `advisord` reads the last `seq` from the shared object, so `inputd` sees every message as new.
- **Display.** `telemd` adds `p` to the advisor object and, while the channel uses a K below 0.9, a second EBI curve at K 0.9
  (`vebi_ref`); the DMI shows the badge and draws the reference as a dotted line, so the EBI is seen moving earlier.

## M6: launching under SLM

`config/rakshak-slm.xml` is checked against the QNX 8.0 `slm` reference (SDP docs, utilities, `slm`), not written from memory. It starts the same seven
processes as `start_dev.sh`; `scripts/rk_launch_compare.sh` starts the system both ways and compares `pidin` (priority and policy, uid, gid, runmask, abilities):
identical for all seven (eight with `advisord` from N2, which comes last and was compared the same way), and under SLM the pids follow the order braked, simd, trackd, atp A, atp B, inputd, telemd, advisord.

| `on` option in `rk_launch.sh` | SLM element |
|---|---|
| `-p 55f` | `<SLM:priority>55f</SLM:priority>` |
| `-C 1` (CPU number) | `<SLM:runmask>0x2</SLM:runmask>` (bit mask: CPU n is `1 << n`, so 0x1, 0x2, 0x4, 0x8) |
| `-u 1004:1004` | `<SLM:user>1004:1004</SLM:user>` |
| `-A connection,allow,nonroot` | `<SLM:ability>connection,allow,nonroot</SLM:ability>` (same syntax as `on -A`), `inputd` only |
| `>>$L/name.out 2>&1` | `<SLM:stdout iomode="a">` and `<SLM:stderr iomode="a">` on the same file |
| `waitfor /dev/rakshak/brake` | `<SLM:waitfor wait="pathname">` on braked; trackd waits for `/dev/shmem/rakshak_world` |
| `restart.sh` | `<SLM:repair>restart</SLM:repair>` |

Decisions:

1. **Stateless dependencies.** The start order is a chain of `<SLM:depend state="stateless">`: simd needs braked, trackd needs simd, atp-a needs trackd, atp-b needs
   atp-a, inputd needs atp-b, telemd needs inputd. `stateless` means that when SLM restarts a component, the components that depend on it keep running. With the
   default (`session`) a killed `braked` would also stop and start the channels, which the design does not want (brief 7.5) and which `restart.sh` never did. Only the
   order of the first start comes from the chain; a restart touches one process.
2. **`simd` has `repair none`.** simd ends by itself when the scenario is over (exit code 0). SLM treats every exit it did not ask for as abnormal, so `restart` would
   start the scenario again.
3. **The scenario is a file.** simd and trackd are started with `-S /data/rakshak/config/scenario`; `start_slm.sh <scenario>` writes the name there, so the XML does not change.
   `start_slm.sh` also substitutes `$RAKSHAK_DIR` for `/data/rakshak` in a copy of the XML (`/tmp/rakshak/slm.xml`), so a target directory other than the default works.
4. **Recovery rate.** SLM stops restarting a component that dies too often (`-R`, default 2 per minute). `start_slm.sh` passes `-R 30/min` (override with `SLM_RATE`) because
   the fault campaign kills one process every few seconds. `slm -p 56` runs SLM's server thread above the vital processes, so a restart is not delayed by them.
5. **`slm` and `slmctl` come from the SDP** (`$QNX_TARGET/x86_64/usr/sbin/slm`, `.../bin/slmctl`) and are copied by `deploy.sh`. Their libraries (`libexpat.so.2`, `libsecpol.so.1`,
   `libqh.so.1`, checked with `ntox86_64-objdump -p`) are already on the VM, so no `LD_LIBRARY_PATH` is needed. `slm` has no `-h`: a wrong option prints its usage.
6. **`stop.sh` stops `slm` first.** While `slm` runs it would start again every process that `stop.sh` kills.
7. **braked's momentary priority.** `pidin` shows braked at 55f or 50f. A server thread runs at its client's priority while it handles a message, and the channels are at 50. The same
   happens under `start_dev.sh`; `rk_launch_compare.sh` samples 40 times and keeps the highest value.

**Campaign under SLM.** `fault_campaign.sh` defaults to `SUPERVISOR=slm`: `rk_campaign.sh` starts the system with `start_slm.sh`, never calls `restart.sh`, and after each kill waits up to
10 s for the pid file to hold a new pid of a live process. `campaign.csv` records `supervisor`, `restarted_by` (`slm`, `script` or `none`) and the new pid. `slmctl "listall -v"` and the
lines of `slog2info` that `slm` wrote about deaths and starts are saved with the logs. The summariser's row "SLM restarts a killed channel" is PASS only if the campaign ran under `slm`, every kill
of atp-a and atp-b came back by itself (new pid, alive) and was released again, and slm's slog2 lines show at least that many deaths. A campaign run with `SUPERVISOR=script` gives NOT DONE.
The single-fault and isolation runs still use `start_dev.sh`.

**Masked kills and `faultctl trace`.** SLM starts a killed `inputd` or `braked` again within about 2 ms (slm's slog2 time stamps), before `braked` can latch INPUT_LOST (150 ms) or the plant
its fail-safe (50 ms). The project owner's rule for these two rows (spec correction) is judged per injection from `trace.csv`, written by `faultctl trace <file> <label>` (started by `rk_campaign.sh` around
each `kill inputd` and `kill braked`): about one line per frame with the frame ring's `latest_k`, the frame's CRC check and pilot ACK counter, and braked's state, applied command, reason, heartbeat,
`last_eval_k` and latch counters. `hb_reset` marks a line where braked's heartbeat went down, i.e. a new braked instance. A new braked's first publish is always EB_LATCHED, EB applied, reason INIT
(`qnx/braked/main.c:main`, P1), so the trace can show it. In RUN, `evaluate()` either applies two agreeing votes or latches (a missing vote is TIMEOUT), so "state RUN, latch counters unchanged,
`last_eval_k` advancing" proves that no frame was evaluated without both votes. The checks are in `tools/summarize_runs.py` (`prove_inputd`, `prove_braked`).


## N5: the security policy (brief 13.6)

**What is enforced.** Every Rakshak process runs with a security type (`on -T <type>` in `scripts/rk_launch.sh`, the `SLM:type` element in
`config/rakshak-slm.xml`): `braked_t`, `atp_t` (both channels), `input_t`, `sim_t` (`simd` and `trackd`), `telem_t`, `advisor_t`. The policy says:
only `braked_t` may attach `/dev/rakshak/brake` and `/dev/rakshak/brake-status` (`allow_attach`); only `atp_t` may connect to
`braked_t`'s channel; only `input_t` may connect to `atp_t`'s channel (frame pulses); each type has the abilities its process needs and no more
(`input_t` has `connection`, which replaces the `-A connection,allow,nonroot` of the dev launcher). The effect is checked by the `secpol` run
(`docs/RESULTS.md`, `docs/runs/secpol/secpol.txt`): the same uid 1001, which owns the device, is refused with EPERM as `sim_t`, `input_t`,
`advisor_t`, untyped, and as root; as `atp_t` it can open the brake, and the two real channels (type `atp_t`) keep voting.

**Files.** `config/secpol/rakshak.pol` has the Rakshak types and rules (written by hand, language checked against the System Security Guide
in the SDP: "Security policy language", `secpol_resmgr_attach`, `on`, `secpolcompile`, `mkqnximage --help`). `config/secpol/system.pol` has the
rules of the rest of the system (slogger2, devb, io-sock, sshd, the operator's login type and so on). `scripts/rk_secpol_build.sh` compiles them
together (system first: the compiler needs a type declared before a rule uses it) and writes `build/secpol/secpol.pol`, the one file that
`mkqnximage --policy` takes.

**How the image is built.** The target is an image built with `--secpol=secure`. With that option mkqnximage starts every system service with a type,
pushes the policy with `secpolpush` first thing in the boot script, and the policy is immutable (`secpol -Q` shows `policy id:e2acf64a (immutable)`).

    source ~/qnx800/qnxsdp-env.sh
    scripts/rk_secpol_build.sh
    mkdir ~/qnxvm-n5 && cp -a ~/qnxvm/local ~/qnxvm-n5/ && cd ~/qnxvm-n5          # keeps the pregenerated sshd host keys
    LC_ALL=C mkqnximage --type=qemu --cpu=4 --ssh-ident=$HOME/.ssh/id_ed25519.pub --sshd-pregen=yes --macaddr=<a new one> \
        --secpol=secure --policy=$PWD/../Hackathons/Rakshak/build/secpol/secpol.pol --clean
    # then the same qemu command line as "mkqnximage --run" (4 vCPUs, bridge br0), and update TARGET in .env

**How the policy was made.** (1) An image with `--secpol=open --policy=<the Rakshak part>`: `secpolgenerate` runs, everything not forbidden is allowed
and is recorded. I ran the normal start-up, `start_dev.sh`, `start_slm.sh`, every `faultctl` injection, `cpuhog` and the restart script. (2) Its
`/dev/secpolgenerate/policy` became `system.pol`, after taking out what only my own test commands had caused (the operator type connecting to
`braked_t`, `sim_t` connecting to `braked_t`). (3) The open image was flipped to `option restricted` in `/data/var/secpol/config`, which enforces the
policy and still logs every denial in `/dev/secpolgenerate/errors`, and the scripts were corrected until a normal start produced no denial. (4) The
secure image was built from the two files and is what the regression ran on.

**What I learned, and the decisions in it.**

1. **The operator may not connect to braked either, and some of my scripts did.** `waitfor /dev/rakshak/brake`, `ls -l /dev/rakshak`, `test -e` and
   `cat /dev/rakshak/brake-status` from a root shell all open or stat the device, which connects to `braked_t`'s channel; the policy refuses them
   (`channel_connect:braked_t` is not an ability of the login type, deliberately). `rk_launch.sh:rk_wait_brake` now reads the directory with a shell
   glob, `slm` waits for braked's shared memory (`/dev/shmem/rakshak_brake_out`, created just before the device is attached; `atp` retries the brake
   connection every 100 ms) and the `perm` run does its file-mode checks as `atp_t` (the one type that may connect). This is the intended result of the policy, not a
   side effect. `scripts/m3b_check.sh` (M3b) still does these operator reads and is meant for a target without a policy.
2. **An open-mode (`secpolgenerate`) image does not enforce anything by default.** On it `sim_t` could open the brake and `secpolgenerate` just recorded
   it. The demonstration is only meaningful on `option restricted` or `--secpol=secure`.
3. **`telem_t` has no connection to `braked_t` (owner decision after the first N5 run).** Both paths are attached on one dispatch handle, so one channel, and
   the policy cannot tell the status path from the brake path: a `telem_t` rule would also have let a `telem_t` process at uid 1001 open the brake (the first
   `secpol` run showed it; the only things in the way were the vote protocol and the device mode). So there is no rule: `telemd` reads braked's state from the
   shared memory `/rakshak_brake_out` (it always did; no code in it opens `/dev/rakshak/*`), and nothing but `atp_t` can read `brake-status` either, the operator
   included. The operator reads the state with `faultctl status` (also shared memory). The owner's wish to read it with `on -T telem_t -u 1002:1002 cat
   /dev/rakshak/brake-status` cannot work with this decision (tested: "Operation not permitted") and is not documented as working. The file modes of the two devices
   are still checked, as `atp_t` (`perm` run, `secpol` run), so the device-mode layer and the policy layer are shown separately.
4. **The login type can start the Rakshak types.** `user_root_t` has `settypeid` for all six (the scripts need it), so a root login can start a process as
   `atp_t` and then connect. The policy stops processes that are not `atp_t`, not the operator. Moving the launch into SLM (`SLM:type`) with a launcher type that has
   `settypeid` and nothing else would narrow it; I did not.
5. **`sshd_t` needed `gain_priv:pathspace` by hand,** because the root login type has `pathspace` (it starts `slm`, which attaches `/dev/slm`). The
   login type can attach `/dev/slm` and no `/dev/rakshak/*` path.
6. **`sim_t`, `atp_t` and the others cannot reach `/data`** (no connection to the file-system type), so they write only under `/tmp`, as they did. The
   binaries are loaded by the process manager and need no connection.
7. **The brief's draft is a start, not a policy.** It compiles (checked), but it has no abilities and no rules for the rest of the system, and the guide says
   that once a policy is pushed anything it does not allow is denied; I did not push the draft on its own. The ability lists of the Rakshak types came from a
   learning run (`channel_connect:slogger_t` for logging, `public_channel` and `prot_exec` for `simd`/`advisord`, `connection` for `inputd`).
8. **mkqnximage 8.0 in a UTF-8 locale builds a policy image that boots in the wrong order.** It names start-up fragments with a `~` (`ifs_start.~30.builtin`) and
   relies on the C locale sorting `~` last; with `en_US.UTF-8` `startup.sh` ran before `secpolpush`, every `on -T` failed and the disk was not mounted.
   Build with `LC_ALL=C`.
9. **Where it runs.** The existing VM (`~/qnxvm`, DHCP now 172.31.1.188) was left running and untouched; a copy of its directory is `~/qnxvm-backup` (copied while the VM
   was running, so its disk file is crash-consistent at best). The secure image is in `~/qnxvm-n5`, started headless with a different MAC (`run_vm.sh` there), and took
   172.31.1.191; `.env` points there. Bringing the policy to `~/qnxvm` itself means rebuilding that directory with the command above.
10. **Not used:** `secpol_resmgr_attach` and `mount_point` rules (braked uses plain `resmgr_attach`, whose paths the policy controls with `allow_attach`), custom
    permission classes, `secpollaunch`, named ranges.

**N5 regression on the secure image (`--secpol=secure`, policy id e846bbf5, 172.31.1.191), results as they came out** (`docs/RESULTS.md`, `docs/runs/`):

- `spad`: PASS (stop 2,916.3 m, margin 83.7 m). `rear_end`: PASS (stop 6,223.0 m, the same as in N1). `secpol` and `perm`: PASS. The DMI check (`scripts/n5_dmi_check.sh`,
  `docs/runs/n5_dmi/dmi_check.txt`): a bridge client connected for the whole `spad` run received 20 ticks/s for 170 s with `braked` taken from the shared memory (EB_LATCHED, then RUN,
  heartbeat advancing), and the train stopped at 2,911.5 m. So telemetry works without `telem_t` being able to connect to `braked_t`.
- `rk_launch_compare.sh`: identical priority, policy, uid, gid, runmask and abilities for all 8 processes under `start_dev.sh` and under SLM, same start order.
- Fault campaign, N=10, under SLM, on this image: all 8 rows PASS. 80 / 80 injections released again; 20 / 20 kills restarted by SLM; stall and corrupt always at 2 frames;
  `kill inputd` and `kill braked` restarted before any latch (masked; the owner's M6 rule).
- **The channel-kill bound is now at most 1 frame** (owner decision; `tools/summarize_runs.py:BOUND`, note in `docs/RESULTS.md`). In this N=10 run `kill atp-a` and `kill atp-b` latched
  in the same frame every time (max 0), so the new allowance was not used. It was needed once before, in the first N=5 run on the previous build of this image (policy id e2acf64a,
  with a `telem_t` rule): 1 of 5 `kill atp-a` latched after 1 frame (`ticks` 1) and was FAIL under the old bound of 0; that run was replaced and is only in the git history.
  **Whether the policy adds latency is not measured**: the pre-policy campaigns (M6, N=10) and these were not measured identically, and a difference of one 10 ms tick is within
  what the frame boundary does. I make no claim either way.
- Two things that went wrong on the way: (1) the first campaign on this image said `SLM restarts a killed channel: 0 / 10` because `rk_campaign.sh` checked liveness with `kill -0`,
  which the policy refuses the operator; SLM had restarted everything (its slog2 shows the new pids), the check now uses `pidin -p`. (2) A rule I wrote down in the first
  version of this section ("the latency looks unchanged") was a guess; it is gone.
- The campaign table in `docs/RESULTS.md` is now the N=10 run on the secure image; the earlier M6 N=10 table on the old image is in the git history.
