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
