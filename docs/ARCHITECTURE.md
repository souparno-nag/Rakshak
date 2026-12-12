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

`simd` (class simulation) also waits only on its own channel (`MsgReceive`, 10 ms timer pulse) and opens its optional
inputs with a single non-blocking try once a second.

## Shared memory

Created by the single writer (mode 0644, never truncated), read-only for readers, wrapped in a seqlock except the
frames ring (`common/rk_msgs.h`, `common/rk_seqlock.h`). Names are `RK_SHM_*` in `rk_msgs.h`.

## Plant behaviours worth knowing

- With no brake interface (`braked` missing or its heartbeat stale), `simd` commands EB at once; the EB effort builds
  up over T_BE = 3.5 s and traction is cut 0.5 s after the command, so a train that is waiting at a notch creeps
  roughly 0.2 m/s before it is held.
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
5. **Peers and SOS** are stubbed (no PEER targets, no SOS reaction); the reason bits are reserved.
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
