# Architecture notes

The full design is in `PROJECT_BRIEF.md` sections 7 to 10. This file records what the code actually does where the
brief asks for it to be written down.

## Blocking calls in vital code (brief section 12 and 14)

Allowed: `MsgReceive` on the process's own channel, and the devctl to `braked` (vital to vital).

| Process | Class | Blocking call in its loop | Elsewhere |
|---|---|---|---|
| `inputd` | vital | `MsgReceive` on its own channel (timer pulse every 50 ms) | Startup only: `rk_shm_open_ro` waits (sleeps 50 ms between tries) for `/rakshak_world`; this happens before the loop and is interruptible by SIGTERM. Optional inputs (radio, advice, brake_out, status) are opened with a single non-blocking try once a second |
| `atp` A and B | vital | not yet written (M3 or later) | |
| `braked` | vital | not yet written | |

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
