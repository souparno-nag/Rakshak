# Rakshak: project brief

**Kavach-style onboard train protection on QNX 8.0.** QNX Global Hackathon 2026, category Automotive & Mobility.

| | |
|---|---|
| Status | Build spec v1, written Thu 10 Dec 2026, 11:40 IST |
| Deadline | **Wed 16 Dec 2026, 00:30 IST** (Devpost: Tue 15 Dec, 2:00 pm ET). Internal deadline: submit by **Tue 15 Dec, 18:00 IST** |
| Files | This file goes in the repo as `docs/PROJECT_BRIEF.md`. The reference model goes in as `tools/curves_ref.py` (project copy: `claude/rakshak-curves-ref.py`) |
| Rule | If code and brief disagree on a number, run `python3 tools/curves_ref.py`. The model wins and the brief gets fixed |

## 0. How to use this brief

- **You:** §1–4 (what and why), §16 (the DMI, which is your part), §17 (schedule), §18 (video and Devpost), §21 (open questions).
- **Coding agent:** before writing any code, read §6 (honesty), §7 (architecture), §8 (interfaces), §12 (QNX rules) and §14 (conventions). Then work one milestone at a time using the prompts in §19. §9–11 are the specs it implements.
- Sections are numbered so prompts can say "implement §10.2".

## 1. Summary

Rakshak (Hindi for "protector") is an onboard automatic train protection (ATP) unit in the style of India's Kavach, running on QNX 8.0 in a VM. It rests on three ideas:

1. **It brakes when the loco pilot doesn't.** It supervises speed against ETCS-style braking curves (simplified from SUBSET-026 §3.13) and brakes before a red signal, a speed restriction or (stretch goal) another train.
2. **If it fails, the train stops.** Supervision runs twice, in two identical channels on separate CPU cores. Every 50 ms both send their decision to `braked`, a QNX resource manager that owns the brake. Unless both votes arrive on time and agree bit for bit, `braked` applies the emergency brake. Kill a channel and the brakes go on in the same frame; stall or corrupt one and they go on within 2 frames (100 ms).
3. **Non-vital code stays out of the safety path.** The cab display, telemetry and an AI adhesion advisor run as separate low-priority processes. They can crash without affecting protection, and the advisor can only make braking more cautious, never less.

Pitch line: *"If the loco pilot misses a red signal, Rakshak stops the train. If Rakshak itself fails, the train stops too."*

## 2. Hackathon context

### 2.1 Facts

- Submissions close Tue 15 Dec 2026, 2:00 pm ET, which is **Wed 16 Dec, 00:30 IST**. Judging and Community Choice voting run 15–29 Jan 2027; winners are expected around 4 Feb 2027. No team-size cap.
- **Our category: Automotive & Mobility** (rail counts as mobility). Prizes: Grand $10k; best per category $4k; runner-up $2k; three honourable mentions $1k.
- **Bonus prizes, $3.5k each:**
  - *Best use of QNX-specific Technologies* (message passing, resource managers, microkernel, boot customisation, real-time services, security policies). Our core is built from these.
  - *Best Codelab/Tutorial*: a PR to github.com/qnx/codelabs on any QNX 8.0 topic.
  - A project can win at most one overall/category prize, one bonus and Community Choice.
- **Stage 1** is pass/fail: it fits the theme and really uses QNX 8.0. **Stage 2** scores four equally weighted criteria:
  - *Technological Implementation*;
  - *Design*: a complete product, not a proof of concept;
  - *Potential Impact*: a specific real problem in a QNX market, and why it needs a real-time foundation;
  - *Innovation & AI Creativity*: creative, non-obvious use of QNX, and real understanding of the problem space.
- Judges may decide from the text, images and video alone, and may use AI tools to analyse submissions. So the README, the Devpost text and the video must each stand on their own, and every claim should point to a file, a function or a timestamp.

### 2.2 Submission checklist

- [ ] New public GitHub repo with our own code and the **Apache-2.0** licence visible in the repo's About panel.
- [ ] README with build and run instructions naming **QNX SDP 8.0**, the target (**x86_64 VM** under QEMU, VMware or VirtualBox), the toolchain (**qcc from SDP 8.0**), host requirements, and how to run the demo and the tests.
- [ ] Devpost description with an **Evidence of QNX use** section (§18.3) pointing to files, functions and video timestamps.
- [ ] Public YouTube video **under 3:00** showing it running on QNX. No third-party music, and no third-party logos or trademarks without permission (no Indian Railways, RDSO or supplier logos).
- [ ] Category: Automotive & Mobility. Optional: link to the codelab PR.
- [ ] The disclaimer from §6 in the README, on Devpost and on the video's end card.
- [ ] Keep the repo public and the video up, free and testable, until judging ends on 29 Jan 2027.

### 2.3 Rules we design around

- **QNX licence clause 4.6(i):** no publishing performance or functional evaluations or benchmarks of QNX software, including comparisons with other operating systems. We publish results about **our own software only**: scenario pass/fail, faults injected versus detected, cycles to detection, simulated stopping positions. No OS latency or jitter figures, nothing "versus Linux", no timing claims from a VM.
- **Naming:** always "Kavach-style"; never imply affiliation (§6).

### 2.4 Competition (checked 10 Dec)

Of 40+ public entries, none is onboard train protection on QNX. The nearest are LintasGuard (a level-crossing controller on QNX) and two projects not on QNX: SignalSafe (a browser test bench for Kavach) and RailKavach Edge AI. Crowded areas to keep away from in our messaging: developer tooling, live update, medical monitors, cockpits.

What sets us apart: real braking-curve maths, a fail-safe 2-out-of-2 architecture built from QNX primitives, and a measured fault-injection campaign.

## 3. Problem and users

### 3.1 Why this matters

- **The accident pattern.** On 17 June 2024 a goods train ran into the rear of the stationary Kanchanjunga Express near Rangapani in Darjeeling district, West Bengal. Around ten people were killed (reports give 10 or 11) and dozens were injured. The automatic signals on that section had been failing since early morning and trains were running on written authority. Neither train had Kavach, and the Commissioner of Railway Safety's inquiry called for Kavach as a top priority.
- **What Kavach does.** Kavach is India's indigenous ATP. Its onboard unit:
  - reads RFID tags on the track to know where the train is;
  - talks to a Stationary Kavach unit over UHF radio to learn signal aspects;
  - shows the loco pilot a display with SOS and ACK buttons;
  - brakes through a brake interface when needed.

  Its functions include SPAD prevention, overspeed protection, collision prevention, trip and post-trip modes, SOS and auto-whistle at level crossings. It is SIL-4 certified.
- **Coverage is still small.** As of March 2026 Kavach was installed on 3,103 route km, with work under way on 24,427 route km (Ministry of Railways). The network is about 70,000 route km. As of 31 July 2026, Kavach 4.0 was commissioned on 2,633 route km of the Delhi–Mumbai and Delhi–Howrah routes, and 6,290 locomotives had been fitted. Re-check these figures before submitting.
- **Why QNX.** QNX markets its OS for rail ATP, ETCS and PTC, and QNX OS for Safety is pre-certified to EN 50128 SIL 4. Rakshak shows how QNX primitives map onto a classic ATP architecture:
  - message passing for the votes;
  - a resource manager as the brake interface;
  - process isolation for fault containment;
  - priorities and CPU affinity for timing;
  - SLM for supervised restart.

### 3.2 Users

- **Loco pilot:** uses the cab display (DMI). Needs the permitted speed, the next target, and why the brake came on.
- **Signalling or safety engineer:** wants to see the curves, the fault behaviour and the evidence.
- **Judges:** need the story in 3 minutes and the evidence in 3 clicks.

## 4. Goals

### 4.1 MVP (must ship)

| ID | What | Acceptance |
|---|---|---|
| M1 | SPAD prevention | Scenario `spad`: an inattentive pilot accelerates toward red signal S2. Rakshak gives an indication, then a warning, then applies the service brake; the train stops before S2 (3,000 m) without EB |
| M2 | Backup EB | `spad_sbfail`: with the service brake failed, Rakshak applies EB at the EBI and the train stops before S2 |
| M3 | 2oo2 fail-safe | Kill a channel: EB on connection loss (same frame). Stall a channel: EB within 2 frames (100 ms). Corrupt one channel: EB on the mismatch within 2 frames (100 ms). Kill `inputd`: EB within 3 frames. Kill `braked`: the plant applies EB within 1 frame (50 ms, fail-safe valve model). Frames are counted from the frame current at the injection: `braked` evaluates frame K when K+1 appears (§10.2), so a fault that first affects the next frame cannot be latched earlier than 2 frames after the injection |
| M4 | Non-vital isolation | Kill `telemd` (the DMI dies) during `spad`: the train still stops before S2. CPU hog at priority 49 on the channels' cores: 0 missed votes. Hog at priority 51 on one channel's core: TIMEOUT, then EB (fails safe) |
| M5 | Radio timeout | `radio_loss`: no radio for 6 s gives SB to standstill; ACK after the radio returns lets the train continue |
| M6 | DMI and observer view | The browser shows the live DMI and an observer view: curves, statuses, both channels, `braked` state, events |
| M7 | Evidence | `run_scenarios.sh` and `fault_campaign.sh` produce `docs/RESULTS.md`. Permission demo: the wrong user can't open the brake device. SLM restarts a killed channel. slog2 logs |

### 4.2 Next (do these in order, if time allows)

| ID | What |
|---|---|
| N1 | **Rear-end protection with failed signals** (`rear_end`). A defective automatic signal is treated as danger. The pilot stops and presses OVERRIDE (authority to pass), which gives On-Sight mode capped at 15 km/h. When the pilot tries to go faster, Rakshak applies an overspeed SB, then stops the train behind a stationary, equipped train ahead (peer target) |
| N2 | **AI adhesion advisor** (`adhesion_ai`). A small learned model flags low adhesion and lowers K_safe from 0.9 to 0.7; the ATP clamp lets it only tighten. A/B demo on slippery rail (§9.11): without the advisor the model train stops 24 m past the signal; with it, 46 m short |
| N3 | Head-on (`head_on`): an opposing train on the single line; both stop with a gap |
| N4 | Degraded odometry: `tacho_slip` (TACHO_FAULT) and `tag_skip` (TAG_MISSED) |
| N5 | secpol: a type per process, and only the ATP channels may connect to `braked` |
| N6 | SOS (`sos`) |
| N7 | Codelab PR |

## 5. Scope, non-goals and simplifications

**In scope:** onboard supervision, fail-safe voting, simulation of the plant, track and wayside, the DMI, fault injection, evidence.

**Not in scope:**
- real Kavach messages, radio protocols or data formats (RDSO specifications);
- real RFID, radio or brake hardware;
- interlocking logic;
- certification;
- redundant hardware (both channels share one VM);
- real Indian Railways data;
- supervising train B: it is scripted, not run by Rakshak.

**Simplifications we state openly** (README "Limitations" section):

1. Static track data (signal and tag positions, speed profile, gradients) is compiled into the onboard database. Real Kavach receives much of this from the Stationary unit. Dynamic data (aspects, temporary speed restrictions, other trains) does come by "radio" from `trackd`.
2. One input snapshotter (`inputd`) feeds both channels. The vote catches faults in the channels, not common-mode input faults. Frames carry a CRC and the channels range-check their inputs.
3. The braking maths is simplified from ETCS (§9.10).
4. Train and brake parameters are illustrative.
5. The DMI runs in a browser on the host, not on QNX.

## 6. Honesty rules

1. Say "Kavach-style" or "inspired by Kavach". Never call it Kavach, Kavach-compatible or certified.
2. Disclaimer for the top of the README, Devpost and the video's end card: *"Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains."*
3. All train, track and brake parameters are illustrative. Say so wherever numbers appear.
4. Describe the braking maths as "simplified from the ETCS braking-curve model (SUBSET-026 §3.13)" and list the simplifications.
5. Never claim Rakshak would have prevented a specific accident. This is fine: "This is the kind of accident onboard train protection exists to prevent."
6. No performance claims about QNX. Report only our software's results, and say that VM timings are not representative.
7. No news photos or footage of accidents. Use text cards that name the sources.
8. The DMI is an original design. It follows publicly documented ETCS DMI conventions for *meaning* (a colour per supervision status, a speed dial with the permitted speed marked), not for appearance.
9. `docs/AI_USAGE.md` says which parts were AI-assisted and how they were checked.
10. "AI advisor" means a small learned model trained on synthetic data. Say exactly that.

## 7. Architecture

### 7.1 Overview

```mermaid
flowchart LR
  subgraph HOST["Host PC"]
    DMI["Browser: DMI + observer view"] <-->|WebSocket :7401| BR["bridge (Node)"]
  end
  subgraph QNX["QNX 8.0 VM, 4 vCPU"]
    subgraph NV["non-vital"]
      TEL["telemd :7400<br/>10r, CPU0"]
      ADV["advisord (N2)<br/>8r, CPU0"]
    end
    subgraph SIM["plant + wayside simulation"]
      SIMD["simd: physics, tachos, RFID,<br/>brakes, cab<br/>54f, CPU0"]
      TRK["trackd: signals, TSRs,<br/>radio at 1 Hz<br/>30f, CPU0"]
    end
    subgraph V["vital"]
      IN["inputd: frame k every 50 ms<br/>52f, CPU1"]
      A["atp -c A<br/>50f, CPU2"]
      B["atp -c B<br/>50f, CPU3"]
      BRK["braked: resource manager<br/>/dev/rakshak/brake, 2oo2 voter<br/>55f, CPU1"]
    end
  end
  BR <-->|TCP, NDJSON| TEL
  SIMD -->|world shm| IN
  TRK -->|radio shm| IN
  ADV -->|advice shm| IN
  IN -->|frames shm + pulse k| A
  IN -->|frames shm + pulse k| B
  A -->|devctl VOTE k| BRK
  B -->|devctl VOTE k| BRK
  BRK -->|brake_out shm + heartbeat| SIMD
  TEL -->|dmi_cmd shm| SIMD
```

### 7.2 Processes

| Process | Role | Class | Priority, policy | CPU | User | If it dies |
|---|---|---|---|---|---|---|
| `braked` | 2oo2 voter and brake interface (resource manager) | vital | 55 FIFO | 1 | root (needs pathspace) | Plant applies EB; SLM restarts it; comes up latched |
| `inputd` | Snapshots inputs into frame k every 50 ms; pulses both channels | vital | 52 FIFO | 1 | 1003 | `braked` latches EB; SLM restarts it; k continues |
| `atp -c A` | Supervision channel A | vital | 50 FIFO | 2 | 1001 | `braked` latches EB; SLM restarts it |
| `atp -c B` | Supervision channel B | vital | 50 FIFO | 3 | 1001 | same |
| `simd` | The plant: train physics, tachos, RFID, brakes, cab controls and pilot model | simulation | 54 FIFO (it stands in for physics, so nothing may starve it) | 0 | 1004 | The run is over |
| `trackd` | Signals and interlocking, Stationary-unit radio | simulation | 30 FIFO | 0 | 1004 | Radio times out, giving SB; SLM restarts it |
| `telemd` | TCP telemetry and commands for the DMI | non-vital | 10 RR | 0 | 1002 | Nothing vital; SLM restarts it |
| `advisord` (N2) | Adhesion advisor | non-vital | 8 RR | 0 | 1002 | Falls back to K_safe 0.9 |
| `faultctl`, `cpuhog` | Test tools | test | n/a | any | root | n/a |

With only 2 vCPUs: CPU0 takes `simd`, `trackd`, `telemd` and `advisord`; CPU1 takes `braked`, `inputd` and both channels. Say so in the README if you have to do this.

### 7.3 Principles

- **P1 Fail-safe default.** The absence of a valid, agreed "no brake" vote means emergency brake. `braked` starts with EB applied. `simd` applies EB if `braked`'s heartbeat stops.
- **P2 Vital never waits on non-vital.** Vital processes never MsgSend to, or block on, `telemd`, `advisord`, `trackd` or `simd`. They only read shared memory (seqlock, non-blocking) and send pulses. Apart from waiting on its own channel, the only blocking call in a vital loop is the channel's devctl to `braked`: vital to vital, client to a higher-priority server.
- **P3 Deterministic channels.** `rk_atp_step(state, frame)` is a pure function. All time comes from `frame.t_ns`. No clock reads, randomness or uninitialised memory in the channel logic. Both channels therefore produce bit-identical outputs, so comparing digests is exact.
- **P4 One writer per shared-memory object.**
- **P5 The most restrictive value wins** when consolidating inputs (speed, position, EOA candidates, MRSP).
- **P6 Latch and acknowledge.** EB and faults stay latched until standstill plus a pilot ACK.
- **P7 Non-vital inputs can only tighten.** Advisor values are clamped so they can only lower K_safe. The DMI cannot release a brake: it can only send ACK, which the channels evaluate.

### 7.4 One cycle (k to k+1, 50 ms)

1. **t = 0:** `inputd`'s timer pulse fires. It reads the world, radio and advice shared memory plus `braked`'s output (seqlock), builds frame k with a CRC, writes `ring[k % 64]`, publishes `latest_k = k` (release store) and sends pulse(k) to channels A and B.
2. **t ≈ 0:** A and B wake. Each copies frame k, checks magic, k and CRC, runs `rk_atp_step`, sends devctl VOTE(k) to `braked`, and writes its status shared memory.
3. **Every 10 ms:** `braked` ticks. When it sees `latest_k` move to k+1 it evaluates the votes for k: both present, same k, same cmd and same digest means it applies the cmd; anything else latches EB. It writes `brake_out` (applied cmd, state, heartbeat).
4. **Every 10 ms:** `simd` ticks. It reads `brake_out` (and the heartbeat's age) and the DMI commands, applies brake = max(pilot, Rakshak), integrates the physics, and writes the world (tachos, odometers, tag events, cab buttons).

### 7.5 Fault containment

| Fails | Detected by | Result |
|---|---|---|
| Channel A or B dies | `braked` `io_close_ocb` | EB latched in the same frame; SLM restarts the channel; ACK at standstill resyncs |
| Channel stalls or misses a deadline | `braked`: vote for k missing when frame k+1 appears | EB latched (within 2 frames, 100 ms) |
| Channel computes the wrong answer | `braked`: digest mismatch | EB latched (within 2 frames, 100 ms) |
| `inputd` dies | `braked`: `latest_k` stuck for 150 ms | EB latched; SLM restarts `inputd`; k continues |
| `braked` dies | `simd`: heartbeat stale for 50 ms | Plant applies EB (fail-safe valve model); SLM restarts `braked`, latched |
| `trackd` dies or radio lost | Channel: radio age > 6 s | SB to standstill; ACK once the radio is back |
| `telemd`, bridge or DMI die | Nobody depends on them | Protection unaffected; SLM restarts `telemd` |
| `advisord` dies | Channel: advice age > 5 s | Default K_safe 0.9 (the advisor could only ever have tightened it) |
| CPU hog below priority 50 on the channels' cores | n/a | Vital processes unaffected (0 missed votes) |
| CPU hog above one channel | `braked` deadline check | EB (fails safe) |

## 8. Interfaces

All C structs use SI units: m, m/s, s, ns. km/h appears only in the UI, logs and CSV files.

### 8.1 Shared memory

Each object is created by its single writer with mode 0644 and appears under `/dev/shmem`. Readers open it read-only and retry until it exists. Every object except the frames ring is wrapped in a seqlock (`rk_seqlock.h`):

- **Writer:** increment `seq` (it becomes odd, release), copy the data, increment `seq` again (even, release).
- **Reader:** read `seq` (acquire), skip if odd, copy, re-read `seq`; retry up to 3 times if it changed, then treat the data as stale.

| Name | Writer | Readers | Rate | Content |
|---|---|---|---|---|
| `/rakshak_world` | simd | inputd, trackd, telemd, advisord | 100 Hz | sim time; truth for trains A and B (for display); train A's tachos and odometers; last tag event; cab buttons; rain and slide events |
| `/rakshak_radio` | trackd | inputd, telemd | 1 Hz | radio message: seq, signal aspects, TSRs, peers, SOS |
| `/rakshak_frames` | inputd | atp A and B, braked, telemd | 20 Hz | `latest_k` plus a ring of 64 `rk_frame_t` |
| `/rakshak_status_a`, `/rakshak_status_b` | atp A, atp B | inputd (pid/chid), telemd, simd (pilot model) | 20 Hz | `rk_status_t` |
| `/rakshak_brake_out` | braked | simd, inputd, telemd | 100 Hz | applied cmd, state, reason, heartbeat, counters, event ring |
| `/rakshak_dmi_cmd` | telemd | simd | on change | DMI commands: mode, throttle, brake, button counters |
| `/rakshak_fault` | faultctl | simd, trackd, atp (hooks) | on demand | fault flags |
| `/rakshak_advice` | advisord | inputd | 1 Hz | K_safe advice |

Frames ring protocol: frames start at k = 1 (`latest_k = 0` means none yet). The writer fills `slot[k % 64]` including its CRC, then does `atomic_store_explicit(&latest_k, k, memory_order_release)`. A reader loads `latest_k` (acquire), copies the slot, and checks `slot.k == k` and the CRC. A restarted `inputd` reopens the object without truncating it and continues from `latest_k + 1`.

### 8.2 `common/rk_msgs.h`

Rules: `memset` every struct to 0 before filling it, add `_Static_assert` on each struct's size, and never hash padding.

```c
#pragma once
#include <stdint.h>
#include <stdatomic.h>

#define RK_MAGIC_FRAME 0x524B4652u   /* "RKFR" */
#define RK_MAGIC_VOTE  0x524B564Fu   /* "RKVO" */
#define RK_VERSION     1u
#define RK_RING        64
#define RK_MAX_SIG     8
#define RK_MAX_TSR     4
#define RK_MAX_PEER    2

enum { RK_ASPECT_UNKNOWN = 0, RK_ASPECT_RED, RK_ASPECT_YELLOW, RK_ASPECT_DYELLOW, RK_ASPECT_GREEN };
enum { RK_CMD_NONE = 0, RK_CMD_SB = 1, RK_CMD_EB = 2 };
enum { RK_ST_NOS = 0, RK_ST_INDS, RK_ST_OVS, RK_ST_WAS, RK_ST_INTS };
enum { RK_MODE_STANDBY = 0, RK_MODE_FS, RK_MODE_TRIP, RK_MODE_POST_TRIP, RK_MODE_ON_SIGHT };
enum { RK_BRK_EB_LATCHED = 0, RK_BRK_RUN = 1 };
enum { RK_BR_NONE = 0, RK_BR_INIT, RK_BR_MISMATCH, RK_BR_TIMEOUT, RK_BR_CHANNEL_LOST,
       RK_BR_INPUT_LOST, RK_BR_BAD_VOTE };

/* reason bits in rk_vote_t.reasons */
#define RK_R_STANDBY       (1u << 0)
#define RK_R_OVERSPEED     (1u << 1)
#define RK_R_TARGET_EOA    (1u << 2)
#define RK_R_TARGET_SPEED  (1u << 3)
#define RK_R_TARGET_PEER   (1u << 4)
#define RK_R_TRIP          (1u << 5)
#define RK_R_RADIO_TIMEOUT (1u << 6)
#define RK_R_TAG_MISSED    (1u << 7)
#define RK_R_TACHO_FAULT   (1u << 8)
#define RK_R_INPUT_INVALID (1u << 9)
#define RK_R_SOS           (1u << 10)

typedef struct { int32_t id; int32_t aspect; } rk_sig_t;   /* position comes from the onboard DB */
typedef struct { int32_t active; int32_t _pad; double start_m, end_m, v_mps; } rk_tsr_t;
typedef struct { int32_t id, valid, dir, sos; double front_m, rear_m, v_mps; } rk_peer_t; /* dir +1 = A->B */

typedef struct {
    uint32_t magic, version;
    uint64_t k;                         /* frame index, starts at 1 */
    int64_t  t_ns;                      /* logic time = k * 50 ms: the ONLY clock the ATP may use */
    int64_t  mono_ns;                   /* CLOCK_MONOTONIC at snapshot: logs only, ATP must not read it */
    double   v_a_mps, v_b_mps;          /* tacho speeds */
    double   odo_a_m, odo_b_m;          /* tacho odometers */
    uint32_t tag_seq;                   /* +1 per tag read, 0 = none yet */
    int32_t  tag_id;
    double   tag_odo_a_m, tag_odo_b_m;  /* odometer values at that tag read */
    uint32_t radio_seq;                 /* 0 = never received */
    int32_t  n_sig;
    int64_t  radio_rx_t_ns;             /* logic time when this radio_seq was first seen */
    rk_sig_t  sig[RK_MAX_SIG];
    rk_tsr_t  tsr[RK_MAX_TSR];
    rk_peer_t peer[RK_MAX_PEER];
    uint32_t ack_seq, sos_seq, override_seq;   /* cab button counters */
    uint32_t brake_state, brake_reason;        /* braked's state, for the resync rule (§9.8) */
    uint32_t _pad0;
    double   k_safe_advice;             /* 0 = no advice */
    int64_t  advice_t_ns;               /* logic time when this advice was first seen */
    uint32_t crc32;                     /* CRC-32/IEEE over all bytes before this field */
    uint32_t _pad1;
} rk_frame_t;                           /* 424 bytes */

typedef struct {
    uint32_t magic, version;
    uint64_t k;
    uint32_t channel;                   /* 0 = A, 1 = B; NOT part of the digest */
    uint32_t cmd;                       /* RK_CMD_* */
    uint32_t status;                    /* RK_ST_* */
    uint32_t mode;                      /* RK_MODE_* */
    uint32_t reasons;                   /* RK_R_* bits */
    uint32_t release_req;               /* §9.8 */
    double   v_est_mps, pos_est_m, pos_max_m, pos_min_m;
    double   v_perm_mps, v_target_mps, d_target_m, k_safe_used;
    uint64_t digest;                    /* FNV-1a 64, §9.9 */
    uint32_t crc32;                     /* over all bytes before this field */
    uint32_t _pad;
} rk_vote_t;                            /* 120 bytes */

typedef struct {                        /* /rakshak_status_a|b (inside a seqlock) */
    int32_t   pid, chid;                /* inputd ConnectAttach()es here for frame pulses */
    rk_vote_t vote;                     /* last vote sent */
    double    mrsp_here_mps;
    int32_t   tgt_kind, tgt_id;         /* 0 none, 1 EOA (signal), 2 SPEED, 3 PEER, 4 END */
    double    tgt_pos_m, tgt_svl_m, tgt_v_mps;
    double    lim_i_m, lim_p_m, lim_w_m, lim_sbi_m, lim_ebi_m;  /* for the current speed */
    uint32_t  frames_done, votes_failed;
} rk_status_t;

typedef struct {                        /* /rakshak_frames (no seqlock, see §8.1) */
    _Atomic uint64_t latest_k;
    uint64_t _pad;
    rk_frame_t slot[RK_RING];
} rk_frames_shm_t;
```

The other objects (`rk_world_t`, `rk_radio_t`, `rk_brake_out_t`, `rk_dmi_cmd_t`, `rk_fault_t`, `rk_advice_t`) are internal. Define them in `rk_msgs.h` with the fields listed in §8.1, §10 and §11.4. `rk_brake_out_t` must contain: `heartbeat` (uint64), `state`, `reason`, `applied`, `agree_count`, `last_eval_k`, `cnt[8]` (latches by reason), and an event ring of 16 entries `{k, mono_ns, reason, channel}` with a head index.

### 8.3 Channels to `braked`, and pulses

```c
#include <devctl.h>
#define RK_DCMD_HELLO  __DIOT(_DCMD_MISC, 0x51, uint32_t)    /* channel id: 0 = A, 1 = B */
#define RK_DCMD_VOTE   __DIOT(_DCMD_MISC, 0x52, rk_vote_t)
#define RK_PULSE_FRAME (_PULSE_CODE_MINAVAIL + 1)            /* value = (int)k (low 32 bits) */
#define RK_PULSE_TICK  (_PULSE_CODE_MINAVAIL + 2)            /* periodic timers */
```

- Each channel creates its own channel with `ChannelCreate`, publishes `pid` and `chid` in its status object, opens `/dev/rakshak/brake`, and sends HELLO. Then every frame: `devctl(fd, RK_DCMD_VOTE, &vote, sizeof vote, NULL)`.
- `inputd` does `ConnectAttach(0, pid, chid, _NTO_SIDE_CHANNEL, 0)` for each channel and re-attaches when a channel's pid changes (after a restart). It sends frame pulses with `MsgSendPulse(coid, 50, RK_PULSE_FRAME, (int)k)`. A pulse lifts the receiving thread to the pulse's priority while it handles it, so the explicit 50 keeps the channels at their 50 FIFO (with -1 they would run at `inputd`'s 52). `MsgSendPulse` never blocks.
- Don't use `name_attach` in non-root processes; it needs the pathspace ability.

### 8.4 Telemetry protocol (`telemd` to bridge to DMI)

The protocol is NDJSON over TCP port 7400; the bridge re-exposes it on WebSocket port 7401.

- `{"type":"hello","version":1,"track":{...},"train":{...},"params":{...},"scenario":"spad"}` is sent on connect, built from `rk_track_line1` and `rk_params.h`.
- `{"type":"tick", ...}` is sent at 20 Hz and contains:
  - `t`, `k`;
  - `trainA` and `trainB`: front, rear, v, a, dir, brake efforts, traction, lockout;
  - `atp.A` and `atp.B`: the vote fields plus target and limits;
  - `braked`: state, reason, applied, agree, counters;
  - `radio`: age, aspects, TSRs, peers;
  - `curve`: x[], vperm[] and vebi[] for the next 4 km at 50 m spacing, recomputed at 2 Hz by `telemd` with libcurves (display only);
  - `advisor`: k, p, age.
- `{"type":"event","k":...,"t":...,"src":"braked","code":"CHANNEL_LOST","detail":"B"}` is sent for each new event.

DMI to `telemd`:
- `{"type":"pilot","mode":"auto|manual","throttle":0..8,"brake":0..1}`
- `{"type":"ack"}`, `{"type":"sos"}`, `{"type":"override"}`

`telemd` turns the buttons into counter increments in `/rakshak_dmi_cmd`.

## 9. Supervision maths

### 9.1 Conventions

- Positions are metres along the line, increasing from Station A (0) to Station B (12,000). Train A runs from A to B.
- "Front" means train A's front end. Three front-end positions are used:
  - `pos_est`: estimated;
  - `pos_max`: maximum safe front end (furthest it could be);
  - `pos_min`: minimum safe front end.
- Gradient is rise over run: + rising, − falling.

### 9.2 Parameters (`common/rk_params.h`)

| Name | Value | Note |
|---|---|---|
| A_EB(v) | 0.95 m/s² below 60 km/h, 0.85 from 60, 0.75 from 100 | illustrative |
| A_SB | 0.60 m/s² | expected full service brake |
| K_SAFE / K_SAFE_FLOOR | 0.90 / 0.50 | the advisor may lower K, never raise it |
| T_BE | 3.5 s | EB equivalent build-up time |
| T_BS | 4.0 s | SB equivalent build-up time (used for both T_bs1 and T_bs2) |
| T_TRACTION_CUT | 2.0 s | the model uses the full value (conservative) |
| T_WARNING, T_DRIVER, T_INDICATION | 2 s, 4 s, 9 s | ETCS fixed values; T_INDICATION = max(0.8·T_BS, 5) + T_DRIVER |
| dV_warning, dV_sbi, dV_ebi | 4, 5.5, 7.5 km/h up to 110; rising linearly above (§9.4) | ETCS fixed values |
| V_ura(v) | 2 km/h up to 30 km/h, rising linearly to 12 km/h at 500 | SUBSET-041 §5.3.1.2 |
| L_doubt(d) | 5 m + 5% of d, where d = distance since the last tag | SUBSET-041 §5.3.1.1 bound |
| SvL offset | 50 m | SvL = EOA + 50 |
| STEP, SPAN | 0.5 m, 6,000 m | curve integration; must match the reference |
| T_CYCLE | 50 ms | ATP cycle |
| T_RADIO_TIMEOUT | 6 s | then SB to standstill |
| T_ADVICE_MAX_AGE | 5 s | older advice is ignored |
| Standstill | both tachos < 0.1 km/h for ≥ 20 frames (1 s) | |
| Tacho plausibility | \|v_a − v_b\| > max(2 km/h, 5% of the larger) for ≥ 20 frames | then TACHO_FAULT |
| Tag window | an expected tag is missed when `pos_min` passes tag + 20 m without reading it | 2 in a row gives TAG_MISSED |
| V_ONSIGHT, V_POSTTRIP | 15 km/h | configurable |
| POST_TRIP distance | 200 m | then FS |
| Peer margin | SvL 20 m behind a same-direction peer's rear | §9.6 |
| a_est | clamp((v_k − v_{k−20}) / 1 s, 0, 0.6) m/s² | from the channel's own 20-frame history |
| Release window | 2 s after an ACK at standstill | §9.8 |

### 9.3 Implementation order (the "which maths first" answer)

1. dV thresholds and V_ura; test against `curves_golden_dv.csv`.
2. A_EB bands, the gradient term, `rk_curve_build` (backward integration) and `rk_pos_for_speed` (binary search).
3. EOA limits: EBD to the SvL, SBD to the EOA, V_bec, D_bec, EBI, SBI1, SBI2, SBI, W, P, I. Test against the golden EOA rows.
4. Speed-decrease targets (SPEED). Golden SPEED rows.
5. Permitted speed by bisection. Golden v_perm rows.
6. Odometry: position from the tag and odometers, L_doubt, `pos_est`/`pos_max`/`pos_min`, `v_est`, `a_est`, standstill.
7. MRSP (static profile, TSRs, train maximum, mode ceilings, the rear-clearing rule) and the target list.
8. Supervision: statuses, commands, latching and release.
9. Modes and degraded rules: radio timeout, tachos, tags, trip and post-trip.
10. Digest and vote.

Steps 1–5 are **libcurves** (pure maths); steps 6–10 are **libatp** (the state machine). Both are portable C11 with host tests and no OS calls.

### 9.4 Curves and limits (exactly as in `tools/curves_ref.py`)

```
dV(V_MRSP; dmin, dmax, vmin, vmax) = dmin                                  if V_MRSP <= vmin
                                   = min(dmin + (dmax-dmin)/(vmax-vmin) * (V_MRSP-vmin), dmax)  otherwise
dV_ebi = dV(.; 7.5, 15, 110, 210)   dV_sbi = dV(.; 5.5, 10, 110, 210)   dV_warning = dV(.; 4, 5, 110, 140)   [km/h]

build_curve(target_pos, v_target, decel(v), grad(x)):         # backward integration, STEP = 0.5 m
    x = target_pos; v = v_target; points = [(x, v)]
    while x > target_pos - SPAN:
        a = max(decel(v) + min(0, G * grad(x)), 0.05)          # G = 9.81; a falling grade reduces a; never credit a rise
        v = sqrt(v*v + 2*a*STEP); x = x - STEP; append (x, v)  # C: x = target_pos - i*STEP exactly
    return points in ascending x                               # 12,001 points

pos_for_speed(curve, v): if curve[0].v < v return curve[0].x
                         else return x of the LAST index i (closest to the target) with curve[i].v >= v

C storage (equivalent): v[0] = v_target at the target; for i = 1..12000:
    x_prev = target - (i-1)*STEP
    a = max(decel(v[i-1]) + min(0, G*grad(x_prev)), 0.05);  v[i] = sqrt(v[i-1]^2 + 2*a*STEP)
    i.e. v[i] sits at x = target - i*STEP and grows with i.
    pos_for_speed: if v[12000] < v return target - 12000*STEP;
                   else return target - i*STEP for the SMALLEST i with v[i] >= v

EOA target:   EBD = build_curve(EOA + 50, 0, K*A_EB(v), grad)     SBD = build_curve(EOA, 0, A_SB, grad)
SPEED target: EBD = build_curve(target, V_target, K*A_EB(v), grad)  (no SBD)
A SPEED target is relevant only while v_est > V_target and pos_max < target.

Vd0 = V_ura(v_est);  T_tr = T_TRACTION_CUT;  T_berem = max(T_BE - T_tr, 0)
Vd1 = a_est*T_tr;    Vd2 = a_est*T_berem;    Vt = V_target (0 for EOA)
V_bec = max(v + Vd0 + Vd1, Vt) + Vd2
D_bec = max(v + Vd0 + Vd1/2, Vt)*T_tr + (max(v + Vd0 + Vd1, Vt) + Vd2/2)*T_berem

EBI  = pos_for_speed(EBD, V_bec) - D_bec          -> compare with pos_max
SBI2 = EBI - v*T_BS                               -> compare with pos_max
SBI1 = pos_for_speed(SBD, v) - v*T_BS             -> compare with pos_est   (EOA and peer targets only)
SBI  = min(SBI1, SBI2 - (pos_max - pos_est))      # both referred to pos_est; SPEED targets: SBI2 term only
W = SBI - v*T_WARNING;   P = SBI - v*T_DRIVER;   I = P - v*T_INDICATION      -> compare with pos_est

permitted_speed(target, pos_est): highest v in [V_target, V_MRSP] with pos_est <= P(v);
                                  30 bisection steps; build the curves once per target, not per step
```

In the golden vectors `pos_max = pos_est`, so SBI = min(SBI1, SBI2).

### 9.5 Position, speed, standstill

- On a tag read (`frame.tag_seq` changes), look up the tag's position in the onboard database by `tag_id`. An unknown id is ignored and counts as a missed tag.
- Δa = `odo_a − tag_odo_a`; Δb = `odo_b − tag_odo_b`; d = max(Δa, Δb); L = 5 + 0.05·d.
- `pos_est = tag_pos + (Δa + Δb)/2`; `pos_max = tag_pos + max(Δa, Δb) + L`; `pos_min = tag_pos + min(Δa, Δb) − L`. The RFID antenna is at the front.
- `v_est = max(v_a, v_b)`. Plausibility is checked as in §9.2.
- `a_est` comes from the 20-frame history (§9.2).
- Standstill is defined in §9.2.

### 9.6 MRSP and targets

- **MRSP(x)** = min(static profile, active TSRs, train maximum 130 km/h, mode ceiling: 15 km/h in ON_SIGHT and POST_TRIP).
- **MRSP_here** = min of MRSP over [`pos_min − L_train`, `pos_max`]. A speed limit applies while any part of the train could be inside it, so increases take effect only when the rear has cleared.
- **SPEED targets:** every MRSP drop ahead within 6 km (at position b, where MRSP falls) is a target at b with V_target = the lower value.
- **Signal EOA:** the first signal with position > `pos_min` whose aspect is RED or UNKNOWN (a defective signal counts as danger). S6, the end of the line, is always RED. In ON_SIGHT the overridden signal is skipped.
- **Peers (N1, N3):**
  - Same-direction peer ahead: SvL = rear − 20 m, EOA = SvL − 50 m.
  - Opposing peer ahead: SvL = front − D_guar(v_peer) − 50 m, EOA = SvL − 50 m, where D_guar is the guaranteed EB distance of our model at the peer's speed.
  - Peer reports arrive in the radio message, so they go stale with it: when the radio times out, RADIO_TIMEOUT applies.
- Supervise every relevant target each cycle. For display, the "active target" is the one giving the lowest permitted speed.

### 9.7 Supervision, commands and release

For each cycle:

1. **Ceiling supervision** at MRSP_here:
   - v > MRSP_here + dV_ebi: EB (OVERSPEED);
   - v > MRSP_here + dV_sbi: SB (OVERSPEED);
   - v > MRSP_here + dV_warning: WaS;
   - v > MRSP_here: OvS.
2. **Target supervision** for each target:
   - `pos_max ≥ EBI`: EB;
   - `pos_est ≥ SBI`: SB;
   - `pos_est ≥ W`: WaS;
   - `pos_est ≥ P`: OvS;
   - `pos_est ≥ I`: IndS.

   The reason is TARGET_EOA, TARGET_SPEED or TARGET_PEER.
3. **cmd** is the maximum over everything; **status** is IntS if SB or EB is commanded, otherwise the maximum status.
4. **Latching and release:**
   - **EB, any reason:** latched until standstill and an ACK.
   - **SB for TARGET_EOA or TARGET_PEER:** held until standstill, then released automatically.
   - **SB for RADIO_TIMEOUT, TAG_MISSED or TACHO_FAULT:** held until standstill, then released by an ACK once the condition has cleared.
   - **SB for OVERSPEED:** released when v ≤ MRSP_here.
   - **SB for TARGET_SPEED:** released when `pos_est < P` for the current speed (the train is back under the permitted curve) or the target is no longer relevant.
   - **INPUT_INVALID** (bad magic, k or CRC, or a ring gap): EB latched.
5. **TRIP:** in FS, `pos_min > EOA` of a RED or UNKNOWN signal means mode TRIP and EB.

### 9.8 Modes and acknowledgement

| From | Event | To |
|---|---|---|
| (process start) | n/a | STANDBY: cmd EB, reason STANDBY |
| STANDBY | ACK at standstill, a tag has been read, radio fresh | FS (via resync, below) |
| FS | `pos_min > EOA` of a RED or UNKNOWN signal | TRIP (EB latched) |
| TRIP | ACK at standstill | POST_TRIP (15 km/h ceiling) |
| POST_TRIP | 200 m travelled | FS |
| FS | OVERRIDE at standstill within 200 m before a RED or UNKNOWN signal (N1) | ON_SIGHT: skip that signal, 15 km/h ceiling |
| ON_SIGHT | `pos_min` passes the next signal showing proceed, or the overridden signal + 1,000 m | FS |

An **ACK edge** is `frame.ack_seq != state.last_ack_seq`. Always update `last_ack_seq`, and ignore the ACK unless the train is at standstill. At standstill:

1. **Resync:** if `frame.brake_state == EB_LATCHED` with reason INIT, MISMATCH, TIMEOUT, CHANNEL_LOST, INPUT_LOST or BAD_VOTE, set state = `rk_atp_state_from_frame(frame)`. That is mode FS (STANDBY if there is no tag or radio yet), all latches and counters cleared, the history filled with the current v, and the tag bookkeeping taken from the frame. This is how a restarted channel re-converges: both channels rebuild identical state from the same frame. If the train is then past a red signal, the next step trips it in both channels identically.
2. **Otherwise:** if TRIP, go to POST_TRIP. In all cases clear the EB latch, and clear any fault SB latches whose condition has cleared.
3. Set `release_until = t + 2 s`. Then `release_req = (t < release_until) && cmd == NONE && standstill`.

Catch-up rule: process frame pulses strictly in order. If frame k is no longer in the ring (`slot.k != k`), jump to `latest_k` and set a `gap` flag that forces EB (INPUT_INVALID) until the next resync.

### 9.9 Determinism and digest

- Compile with `-std=c11 -O2 -ffp-contract=off`, no `-ffast-math`. Both channels run the same binary.
- Digest: FNV-1a 64 (offset basis `0xcbf29ce484222325`, prime `0x100000001b3`) over a field-by-field serialisation in fixed order:
  - the vote fields `k, cmd, status, mode, reasons, release_req, v_est, pos_est, pos_max, pos_min, v_perm, v_target, d_target, k_safe_used`, with doubles taken as their IEEE-754 bits;
  - then every field of `rk_atp_state_t`.
  - Exclude `channel`, `digest` and `crc32`. Never hash raw structs, because padding is not deterministic.
- Corrupt hook (built with `-DRAKSHAK_FAULT_HOOKS`, on for the demo build): when `/rakshak_fault.corrupt_seq` changes and this channel's bit is set, flip the least significant bit of `state.v_hist[0]` before computing the digest. This models a single-event upset in channel RAM.

### 9.10 Simplifications versus ETCS (copy into the README)

1. No release speed (V_release = 0); SvL = EOA + 50 m.
2. For speed-decrease targets the EBD ends at V_target, with no extra speed margin at the target. This is more restrictive than ETCS.
3. T_traction is the full cut-off time (conservative). A_est is derived from measured speed.
4. The gradient is taken at the front end only. ETCS uses the most restrictive gradient under the train.
5. One set of brake parameters with a single K_safe, instead of ETCS's separate dry and wet rail factors.
6. No guidance curve, no section timers, no level transitions.
7. SB for an EOA target is held to standstill (simpler and conservative).

### 9.11 Reference numbers (from `tools/curves_ref.py`; the C must match within 0.5 m)

Supervision limits on flat track, EOA at 10,000 m, SvL at 10,050 m, in metres before the EOA:

| v_est | I | P | W | SBI1 | SBI2 | EBI | V_bec | D_bec |
|---|---|---|---|---|---|---|---|---|
| 110 km/h | 1,298 | 1,023 | 962 | 901 | 836 | 714 | 113.7 km/h | 110.5 m |
| 80 km/h | 790 | 590 | 545 | 501 | 449 | 360 | 83.1 km/h | 80.8 m |
| 40 km/h | 292 | 192 | 170 | 147 | 116 | 72 | 42.2 km/h | 41.0 m |
| 110, falling 1 in 150 | 1,393 | 1,118 | 1,057 | 996 | 897 | 775 | | |
| 110, K_safe 0.7 | 1,419 | 1,144 | 1,083 | 901 | 1,022 | 900 | | |

75 km/h speed target at 4,200 m, in metres before it: at 110 km/h, I 1,018, P 743, W 682, SBI2 621, EBI 499; at 90 km/h, 671, 446, 396, 346, 246.

Permitted speed approaching a red signal at 3,000 m (MRSP 110): 110 at 1,500 m; 108.6 at 2,000; 95.6 at 2,200; 72.6 at 2,500; 41.1 at 2,800; 15.5 at 2,950; 0 at 3,000.

Other values:
- dV_warning, dV_sbi, dV_ebi: 4.00, 5.50, 7.50 km/h at 75 and 110; 4.67, 6.40, 9.00 at 130.
- V_ura: 2.0, 2.64, 3.70, 4.13 km/h at 30, 60, 110, 130 km/h.
- T_INDICATION = 9 s.
- Guaranteed EB distance on the flat: 605.5 m from 110 km/h; 304.0 m from 80; 72.5 m from 40.
- True stopping distances in the simulation model: SB from 110, 839 m; EB from 110, 598 m; SB from 80, 456 m; EB from 80, 312 m.

Closed loop: an inattentive pilot holds 110 km/h toward a red signal; positions are relative to the EOA, and the SvL is at +50 m:

| Case | SB at | EB at | Stops at |
|---|---|---|---|
| Flat, dry, SB works | −899 m | none | −61 m |
| Flat, dry, SB failed | −899 m (no effect) | −713 m | −115 m |
| Falling 1 in 150, SB works | −996 m | none | −54 m |
| Falling 1 in 150, SB failed | −996 m | −797 m | −129 m |
| Slippery (actual brakes ×0.75), K 0.9, SB works | −899 m | −383 m | **+24 m (past the signal)** |
| Slippery, K 0.9, SB failed | −899 m | −713 m | **+67 m (past the SvL)** |
| Slippery, K 0.7 (advisor), SB works | −1,022 m | −317 m | −46 m |
| Slippery, K 0.7 (advisor), SB failed | −1,022 m | −899 m | −120 m |

These are model results. The QNX runs will differ by a few metres (odometry uncertainty, running resistance, cycle timing, and the train still accelerating in `spad`). Acceptance criteria are therefore qualitative: stop before the EOA in dry cases, and stop before the SvL whenever K_safe is correct.

### 9.12 Golden tests

`make golden` runs `python3 tools/curves_ref.py --golden host/tests/golden/curves_golden.csv`, which writes three files:
- `curves_golden.csv`: 124 limit vectors (5 targets × K 0.9 and 0.7 × a_est 0 and 0.4 × 7 speeds, minus irrelevant SPEED cases);
- `curves_golden_vperm.csv`: 16 permitted-speed vectors;
- `curves_golden_dv.csv`: 7 dV and V_ura rows.

`host/tests/test_curves.c` checks positions within 0.5 m, v_perm within 0.2 km/h, and dV and V_ura within 0.001 km/h. Golden gradient profiles: `flat`, and `line1` (falling 1 in 150 from 8,000 to 10,000 m).

## 10. `braked`: the 2oo2 voter

### 10.1 Devices and permissions

- `/dev/rakshak/brake`: `S_IFCHR | 0600`, owned by uid and gid 1001 (the ATP user). It accepts only the HELLO and VOTE devctls; read and write return ENOSYS.
- `/dev/rakshak/brake-status`: `S_IFCHR | 0444`. `read()` returns one line, for example `state=RUN applied=NONE reason=- k=1234 mismatch=0 timeout=0 chan_lost=0 input_lost=0`.
- Demo: as uid 1002, opening `/dev/rakshak/brake` fails with EACCES, while `cat /dev/rakshak/brake-status` works.

### 10.2 State machine (exact)

- **States:** `EB_LATCHED` (the initial state, reason INIT) and `RUN`. In `EB_LATCHED` the applied command is always EB.
- **open():** allocate an OCB. Its channel is unknown until HELLO.
- **HELLO(c):** if another live OCB already owns channel c, return EBUSY. Otherwise bind the OCB to c.
- **VOTE(v):** check magic, version, CRC and that `v.channel` equals the OCB's channel. If any check fails, latch BAD_VOTE. Otherwise store the vote in a short per-channel history indexed by its k (`votes[c][v.k % 8] = v`; 8 entries is plenty). A single "latest vote" slot does not work: a channel votes for frame K within microseconds of its pulse, long before the 10 ms tick notices `latest_k = K`, so the vote for K − 1 would already have been overwritten and every evaluation would look like a TIMEOUT.
- **io_close_ocb** on a bound OCB: latch CHANNEL_LOST (log which channel), then call the default close.
- **Tick every 10 ms:**
  1. Read `latest_k`. If it has not changed for more than 150 ms, latch INPUT_LOST.
  2. If it has advanced to K, evaluate `ke = K − 1`:
     - look up the votes for `ke` by k. If channel A's or channel B's vote for `ke` is missing, latch TIMEOUT;
     - else if the cmd or the digest differs, latch MISMATCH;
     - else let `agreed` = the (identical) cmd of the two votes:
       - in RUN, apply `agreed`;
       - in EB_LATCHED, if `agreed == NONE` and both votes have `release_req`, increment `agree_count`, otherwise reset it to 0. When `agree_count ≥ 10`, go to RUN, apply NONE and log RELEASED.
  3. Write `brake_out`: applied, state, reason, heartbeat + 1, counters, event ring.
- **latch(r):** state = EB_LATCHED, applied = EB, reason = r, `agree_count = 0`, `cnt[r]++`, log to slog2 and the event ring. This happens only when the state was RUN: while already latched, a further failure (for example TIMEOUT on every frame after a channel died) just sets `agree_count = 0`, so the recorded reason and the counters keep the first cause, not its consequences.

### 10.3 Fail-safe chain

`simd` treats a `brake_out.heartbeat` that has not changed for 5 of its ticks (50 ms) as "brake interface dead" and applies EB. This models a fail-safe brake valve that vents when the release signal disappears.

### 10.4 Restart behaviour

- `braked` always restarts in EB_LATCHED (INIT).
- A channel whose devctl fails closes its fd and reopens every 100 ms until it succeeds, then sends HELLO again.
- Release always needs an ACK at standstill (§9.8).

## 11. Demo line, train, pilot and scenarios

### 11.1 Line 1: a fictional single line from Station A to Station B (12 km)

| Item | Position | Notes |
|---|---|---|
| Train A start (front), Station A | 650 m | standstill, over tag T0 |
| S1 starter | 700 m | |
| S2 automatic | 3,000 m | |
| Curve, 75 km/h | 4,200–4,800 m | speed-board tag at 4,150 |
| Level crossing (whistle indication from 4,900) | 5,500 m | |
| S3 automatic | 6,000 m | |
| TSR 30 km/h (by radio, per scenario) | 7,400–7,800 m | board tag at 7,350 |
| Falling gradient 1 in 150 | 8,000–10,000 m | |
| S4 automatic | 9,000 m | |
| S5 home signal, Station B | 11,500 m | |
| S6 starter, end of the demo line (always RED) | 11,900 m | |

**Static speed profile:** 60 km/h for 0–1,000 m; 110 for 1,000–4,200; 75 for 4,200–4,800; 110 for 4,800–11,000; 60 for 11,000–12,000.

**Tags** (id = index): 650, 1,000, 2,000, 2,950, 4,000, 4,150, 5,000, 5,950, 7,000, 7,350, 8,000, 8,950, 10,000, 11,000, 11,450, 11,850 m.

**Automatic aspects (`trackd`):**
- Aspects are evaluated from S6 back to S1. A forced aspect (from the scenario or its timeline) wins.
- Otherwise a signal shows RED if the block ahead of it, up to the next signal, is occupied by train B.
- Otherwise it follows the next signal: next RED or UNKNOWN gives YELLOW; next YELLOW gives DOUBLE YELLOW; anything else gives GREEN.

### 11.2 Train A (illustrative passenger trainset)

- Length 400 m, mass 1,000 t, maximum speed 130 km/h.
- Traction: F = notch/8 × min(450 kN, 7.5 MW / max(v, 1 m/s)); notches 0–8.
- Running resistance per unit mass: r(v) = 0.006 + 0.0002·v + 0.000045·v² m/s², with v in m/s.
- Brakes:
  - True SB decel = A_SB × handle (pilot) or full A_SB (Rakshak SB).
  - True EB decel = A_EB(v) bands (§9.2).
  - Efforts ramp linearly to their target over T_BS (SB) or T_BE (EB), and release over 2 s.
  - Actual decel = max(SB effort, EB effort) × f_adh.
  - With `sb_fail`, SB effort is 0.
- Traction is cut 0.5 s after Rakshak commands SB or EB. **Traction lockout** then stays on until the throttle returns to notch 0.
- Gravity: dv/dt includes −9.81 × gradient at the front.

### 11.3 Sensors (`simd`)

- Tacho A reads +0.5% high and tacho B −0.5% low, each with multiplicative noise σ = 0.2% from a seeded xorshift PRNG. Both read exactly 0 at standstill.
- Odometers integrate the measured speeds.
- An RFID read happens when the front passes a tag within a 10 ms step. It records `tag_seq++`, the id, and both odometer values.

### 11.4 Pilot models (`simd`) and cab buttons

| Model | Behaviour |
|---|---|
| OBEY | Drives to min(MRSP_here − 3 km/h, v_perm from channel A's status − 5 km/h). Plans every speed drop and the stop at a red signal as the indication curve does (braking 0.5 m/s² and a lead of 17.5 s, which T_BS + T_DRIVER + T_INDICATION need), stops 25 m short, and brakes at once when channel A reports IndS or worse (found by running `normal`: a 0.4 m/s² comfort plan starts after the indication and ended in SB and EB before the 75 km/h curve) |
| INATTENTIVE | Obeys speed limits, ignores signals, never brakes. After an intervention the throttle stays up, so traction lockout persists |
| OVERSPEED | Holds 110 km/h and ignores speed limits |
| AGGRESSIVE (N1) | Drives like OBEY up to a defective signal and stops there; after 5 s presses OVERRIDE; then aims for 60 km/h whatever the ceiling |
| HOLD | Stays at standstill with the brake handle applied (used by `campaign`) |
| MANUAL | Throttle and brake from the DMI |

- In the automatic models (all except MANUAL) the pilot also presses **ACK** 2 s after reaching standstill if any of these holds: `braked` is latched; the mode is STANDBY or TRIP; channel A still commands SB or EB. It presses again every 3 s while the condition lasts. This covers mission start and recovery (including the radio, tag and tacho faults, whose SB needs an ACK), so campaign runs need no human.
- In MANUAL only the DMI's buttons count.
- `simd` owns the cab button counters (`ack_seq`, `sos_seq`, `override_seq`) in the world object. It increments them for autopilot presses and for new presses from `/rakshak_dmi_cmd`.

### 11.5 Scenarios (`common/rk_scenarios.c`, selected with `-s name` in `simd` and `trackd`)

| Name | Setup | Injected | Expected |
|---|---|---|---|
| `normal` | T0 start, all automatic, OBEY | n/a | No SB or EB; stops before S6 (about 10 min) |
| `spad` | T0 start, S2 forced RED, INATTENTIVE | n/a | IndS, OvS, WaS, then SB; stops before 3,000 m; no EB |
| `spad_sbfail` | as `spad` | `sb_fail` from t = 0 | EB at EBI; stops before 3,000 m |
| `curve_overspeed` | Start at the 2,000 m tag, OVERSPEED | n/a | SB before 4,200; released below permitted speed; ≤ 80 km/h at 4,200. The run ends at 150 s (it would otherwise go on to S6) |
| `radio_loss` | T0, S3 forced RED, OBEY | radio off from t = 60 to 80 s | SB from about t = 66 s to standstill; ACK; continues; stops at S3 |
| `base` | T0, S2 forced RED, OBEY | faults from the scripts | Used by the M3 and M4 fault runs |
| `campaign` | T0, S1 forced RED, HOLD (train stays still) | `fault_campaign.sh` | Every injected fault latches EB; auto-ACK releases it |
| `tacho_slip` (N4) | T0, S3 forced RED, OBEY | tacho A +15% for 3 s at t = 40 s | TACHO_FAULT, then SB to standstill |
| `tag_skip` (N4) | as above | tags at 4,000 and 4,150 not read | TAG_MISSED, then SB |
| `rear_end` (N1) | Start at the 5,000 m tag; S3 forced UNKNOWN; train B standing at 6,300–6,700 (same direction, equipped); AGGRESSIVE | n/a | Stops at S3; OVERRIDE gives ON_SIGHT; overspeed SB above 20.5 km/h; stops before 6,230 m |
| `adhesion_ai` (N2) | `spad` with `f_adh` 0.75 and rain = 1; service brake works | advisor off, then on | Off: expected to stop past S2, as in the model (record it). On: K_safe 0.7 and stops before S2. Optional harder variant with `sb_fail` |
| `head_on` (N3) | A starts at the 5,000 m tag; B with its front at 9,000 m moving toward A at 60 km/h | n/a | Both stop with a gap > 100 m (B's braking is scripted, as if its own unit reacted) |
| `sos` (N6) | T0, OBEY | B broadcasts SOS at t = 40 s | EB (SOS) |

A run ends when train A has been at standstill for more than 10 s after its final target, or when it times out. `simd` then appends one line to `/tmp/rakshak/logs/summary.csv` with: scenario, stop position, EOA at stop, margin to the EOA, maximum speed, first I/W/SB/EB positions, and latch counts.

## 12. QNX rules and gotchas (for the agent)

- **Host:** QNX SDP 8.0 runs on Windows or Linux x86_64 hosts only; macOS and ARM hosts are not supported. Source `qnxsdp-env.sh` (Linux) or `qnxsdp-env.bat` (Windows).
- **Compiling:** `qcc -Vgcc_ntox86_64` for the VM; `-Vgcc_ntoaarch64le` if you later move to a Raspberry Pi 4 or 5.
- **Target VM:**
  - Create it with `mkqnximage` (`--type=qemu` on Linux; `vbox` or `vmware` on Windows) or with the QNX Toolkit for VS Code.
  - Give it at least 4 vCPUs. Check `mkqnximage --help` for the option, and check the result on the target with `pidin info`.
  - Find the IP with `mkqnximage --getip`, then use ssh and scp.
- **Libraries:** `-lsocket` for `telemd`, `-lslog2` everywhere, `-lm`.
- **Logging:** `slog2_register` a buffer set named after the process, write with `slog2f`, view with `slog2info`. Also write CSV event logs to `/tmp/rakshak/logs/`.
- **Timers:** `timer_create(CLOCK_MONOTONIC, &ev, &id)` with `SIGEV_PULSE_INIT(&ev, coid, prio, RK_PULSE_TICK, 0)`, then a periodic `timer_settime`.
- **Resource manager (`braked`):**
  - `dispatch_create`, one `resmgr_attach` per path, `iofunc_func_init`.
  - Override `io_devctl` (call `iofunc_devctl_default` first), `io_close_ocb` (record channel loss, then call `iofunc_close_ocb_default`) and `io_read` (status).
  - `iofunc_attr_init(&attr, S_IFCHR | 0600, NULL, NULL)`, then set `attr.uid = attr.gid = 1001`.
  - Use `pulse_attach` for the tick. A single-threaded dispatch loop is fine.
- **`devctl()` returns EOK or an errno value directly**; it does not return −1 and set errno. Check `if ((rc = devctl(...)) != EOK)`.
- **Priorities:** unprivileged processes may use 1–63; 64 and above need `PROCMGR_AID_PRIORITY`. We stay at or below 55. `on -p 50f` means FIFO, `on -p 10r` means round-robin.
- **Pulses between different users:** `MsgSendPulse()` to a channel owned by a process with a different user ID fails with EPERM unless the sender has `PROCMGR_AID_CONNECTION` (`ConnectAttach()` itself succeeds, so the failure shows up late). `inputd` (1003) pulses the channels (1001), so launch it with `on -A connection,allow,nonroot -u 1003:1003`. Use the same ability in the SLM configuration. Nothing else in Rakshak needs it: devctl to `braked` is a message, not a pulse, and the timers send pulses to their own process.
- **CPU and user:** `on -C 2` pins to CPU 2; `on -u 1001:1001` runs with numeric ids, no passwd entry needed. In SLM these are the runmask and user tags.
- **Not in QNX 8.0:** APS (adaptive partitioning), Qnet, PPS. Don't use them.
- **Process control:** each process writes `/tmp/rakshak/run/<name>.pid` at start. Use `slay -s STOP atp` or `kill -STOP <pid>`, `pidin -p <name>`, and `waitfor <path> <seconds>` in scripts.
- **Floating point:** `-ffp-contract=off`, no `-ffast-math`, the same binary for both channels.
- **Blocking calls:** list every blocking call made in vital code in `docs/ARCHITECTURE.md`. Allowed: `MsgReceive` on the process's own channel, and the devctl to `braked`.

## 13. Repo, build, deploy, launch

### 13.1 Layout

```
rakshak/
├─ LICENSE                 Apache-2.0
├─ README.md               pitch, demo GIF, disclaimer, build/run, evidence table, results, limitations
├─ Makefile                make qnx | make host-test | make qnx-test | make golden | make deploy TARGET=<ip>
├─ docs/                   PROJECT_BRIEF.md ARCHITECTURE.md EVIDENCE.md RESULTS.md SAFETY_NOTES.md AI_USAGE.md
├─ common/                 rk_msgs.h rk_params.h rk_track_line1.[ch] rk_scenarios.[ch] rk_shm.[ch]
│                          rk_seqlock.h rk_crc32.[ch] rk_fnv.h rk_log.h
├─ libcurves/              curves.[ch]        portable C11, no OS calls
├─ libatp/                 atp.[ch]           portable C11, pure step function
├─ qnx/                    braked/ inputd/ atp/ simd/ trackd/ telemd/ faultctl/ cpuhog/ advisord/  (main.c each)
├─ host/
│  ├─ tests/               test_curves.c test_atp.c golden/*.csv
│  ├─ replay/              replay.c (runs libatp over recorded frames, compares with recorded votes)
│  ├─ bridge/              Node + TypeScript: TCP <-> WebSocket
│  └─ dmi/                 Vite + React + TypeScript
├─ tools/                  curves_ref.py summarize_runs.py train_advisor.py (N2)
├─ config/                 rakshak-slm.xml  secpol/rakshak.pol (N5)
└─ scripts/                deploy.sh run_remote.sh start_dev.sh stop.sh run_scenarios.sh fault_campaign.sh fetch_logs.sh
```

### 13.2 Build

- `make qnx` cross-compiles everything with qcc into `build/qnx-x86_64/`.
- `make host-test` builds and runs the libcurves and libatp tests with the host's gcc or clang.
- With no host C compiler (plain Windows), use `make qnx-test`: it builds the tests with qcc, and `scripts/deploy.sh` copies them and the golden files to the VM to run there.

### 13.3 Target layout and deploy

- Pick a writable directory on the target (check with `df`). Default `RAKSHAK_DIR=/data/rakshak`; fall back to `/tmp/rakshak`, which is lost on reboot.
- Subdirectories: `bin/`, `config/`, `tests/`. Runtime files go in `/tmp/rakshak/logs/` and `/tmp/rakshak/run/`.
- `scripts/deploy.sh <ip>` copies them with scp.

### 13.4 `scripts/start_dev.sh` (launch without SLM; run as root on the target)

This is the script as it runs (the process lines are the brief's; the rest was added by running it on the VM).

```sh
#!/bin/sh
R=${RAKSHAK_DIR:-/data/rakshak}; S=${1:-spad}
"$(dirname "$0")/stop.sh" >/dev/null 2>&1 || true            # a clean slate: old shared memory is owned by other users
mkdir -p /tmp/rakshak/run /tmp/rakshak/logs
chmod 1777 /tmp/rakshak/run /tmp/rakshak/logs              # processes run as different users
rm -f /tmp/rakshak/run/* /tmp/rakshak/logs/*.csv /tmp/rakshak/logs/*.out      # summary.csv is kept (it is appended to)
L=/tmp/rakshak/logs
$R/bin/faultctl init                                   # creates /rakshak_fault (all clear)
on -p 55f -C 1                $R/bin/braked -u 1001 -g 1001 >$L/braked.out 2>&1 &
waitfor /dev/rakshak/brake 5
on -p 54f -C 0 -u 1004:1004   $R/bin/simd   -s $S >$L/simd.out 2>&1 &
on -p 30f -C 0 -u 1004:1004   $R/bin/trackd -s $S >$L/trackd.out 2>&1 &
waitfor /dev/shmem/rakshak_world 5
on -p 50f -C 2 -u 1001:1001   $R/bin/atp -c A >$L/atp-a.out 2>&1 &
on -p 50f -C 3 -u 1001:1001   $R/bin/atp -c B >$L/atp-b.out 2>&1 &
on -p 52f -C 1 -A connection,allow,nonroot -u 1003:1003 $R/bin/inputd >$L/inputd.out 2>&1 &   # CONNECTION: pulses to another user's channels (section 12)
on -p 10r -C 0 -u 1002:1002   $R/bin/telemd -p 7400 >$L/telemd.out 2>&1 &
```

### 13.5 `config/rakshak-slm.xml` (draft)

Check every tag against the QNX 8.0 SLM configuration reference before relying on it. Keep `start_dev.sh` working in any case. If `slm` is not in the image, copy it from the SDP's target directory. Have `simd` and `trackd` read the scenario name from `$R/config/scenario` when `-S <file>` is given, so the SLM config stays fixed.

```xml
<SLM:system>
  <SLM:component name="braked">
    <SLM:command>/data/rakshak/bin/braked</SLM:command>
    <SLM:args>-u 1001 -g 1001</SLM:args>
    <SLM:priority>55f</SLM:priority>
    <SLM:runmask>0x2</SLM:runmask>
    <SLM:waitfor wait="pathname">/dev/rakshak/brake</SLM:waitfor>
    <SLM:repair>restart</SLM:repair>
  </SLM:component>
  <SLM:component name="simd">
    <SLM:command>/data/rakshak/bin/simd</SLM:command>
    <SLM:args>-S /data/rakshak/config/scenario</SLM:args>
    <SLM:user>1004:1004</SLM:user>
    <SLM:priority>54f</SLM:priority>
    <SLM:runmask>0x1</SLM:runmask>
    <SLM:depend>braked</SLM:depend>
    <SLM:waitfor wait="pathname">/dev/shmem/rakshak_world</SLM:waitfor>
  </SLM:component>
  <SLM:component name="atp-a">
    <SLM:command>/data/rakshak/bin/atp</SLM:command>
    <SLM:args>-c A</SLM:args>
    <SLM:user>1001:1001</SLM:user>
    <SLM:priority>50f</SLM:priority>
    <SLM:runmask>0x4</SLM:runmask>
    <SLM:depend>braked</SLM:depend>
    <SLM:depend>simd</SLM:depend>
    <SLM:repair>restart</SLM:repair>
  </SLM:component>
  <!-- atp-b: same with "-c B" and runmask 0x8; trackd 30f/0x1/user 1004; inputd 52f/0x2/user 1003 and the CONNECTION ability (section 12; check how the
       SLM configuration grants abilities) (depend atp-a, atp-b); telemd 10r/0x1/user 1002 -->
</SLM:system>
```

### 13.6 secpol (N5, draft)

Check the syntax against the QNX 8.0 security policy documentation. Compile on the host with `secpolcompile -o secpol.bin rakshak.pol`, build it into the image, and launch each process with its type (`on -T atp_t` or the SLM type tag).

```
type braked_t; type atp_t; type input_t; type sim_t; type telem_t;
allow_attach braked_t /dev/rakshak/brake;
allow_attach braked_t /dev/rakshak/brake-status;
allow atp_t   braked_t:channel connect;    # only ATP channels may talk to the brake interface
allow telem_t braked_t:channel connect;    # status reads; open() is still limited by file mode
allow input_t atp_t:channel connect;       # frame pulses
```

## 14. Conventions for the coding agent

Put the following in `CLAUDE.md` (Claude Code) and `.kiro/steering/rakshak.md` (Kiro).

**Code rules:**
- C11, compiled with `-Wall -Wextra -Werror -O2 -ffp-contract=off`. No VLAs and no recursion.
- No malloc after initialisation in `braked`, `inputd` or `atp`; use fixed-size arrays.
- libcurves and libatp: no OS headers, no I/O, no mutable globals. They are pure and unit-tested on the host.
- Check every return value. In vital code a failure must fail safe: vote EB, latch EB, or exit so SLM restarts the process.
- `rk_` prefix; snake_case file names; every binary prints usage with `-h`; document every flag in the README.

**Process rules:**
- Never edit `tools/curves_ref.py` or the golden files to make a test pass. If you think the reference is wrong, stop and explain.
- No APS, Qnet or PPS.
- Update `docs/EVIDENCE.md` (feature, file:function) whenever you use a QNX feature.
- Work one milestone at a time. Before coding, list the files you will touch and the tests that will prove the milestone. Commit at the end with the milestone ID in the message.

**Hooks:**
- On saving `libcurves/` or `libatp/`, run `make host-test` (or `make qnx-test`).
- Before each commit, run `make host-test && make qnx`.

## 15. Testing and evidence

- **Unit tests:**
  - `test_curves`: golden CSVs.
  - `test_atp`: synthetic frame sequences covering approach to red, ceiling overspeed, radio timeout, tacho fault, missed tags, ACK and release, trip and post-trip, and resync after a channel restart.
- **Determinism test:** two state copies stepped on the same frames give identical digests; after flipping one bit, the digests differ on the next step.
- **Replay:** `inputd -r` records frames, and the channels record their votes, under `/tmp/rakshak/logs/`. `host/replay` runs libatp over the recording and must reproduce every digest. This proves host and target compute identically.
- **Scenario runs:** `scripts/run_scenarios.sh` runs each scenario in §11.5 and collects logs. `tools/summarize_runs.py` writes `docs/RESULTS.md`, one row per scenario: expected, observed, PASS/FAIL, stop position relative to the EOA, interventions.
- **Fault campaign:** `scripts/fault_campaign.sh N` (default N = 10; use 20 if time allows) runs the `campaign` scenario under SLM. If SLM isn't ready yet, the script restarts killed processes itself. It injects each of 8 fault types N times: kill A, kill B, stall A, stall B, corrupt A, corrupt B, kill `inputd`, kill `braked`. For each type it records injected, detected, and the maximum number of cycles from injection to latch. Expected: all detected.
- **Optional ERA cross-check:** if you can run ERA's braking-curves tool (a spreadsheet), compare a few EOA cases. Expect differences of a few per cent, because of the simplifications in §9.10. The Python model stays the golden reference.
- **Isolation runs:**
  - `spad` with `telemd` killed at t = 20 s;
  - `spad` with `cpuhog -p 49 -C 2,3` for 20 s (expect 0 TIMEOUT);
  - `cpuhog -p 51 -C 2` (expect TIMEOUT, then EB).

## 16. DMI and observer view (your part: it carries most of the "complete product, not a proof of concept" impression that Design is scored on)

One page with two panes. Dark theme, large tabular figures, and never colour alone: always text and shape too. Touch targets at least 48 px; aim for 7:1 contrast on the numbers.

**Left: cab DMI** (what the loco pilot sees). Original design; ETCS conventions for meaning only:

- **Speed dial** 0–140 km/h:
  - needle = `v_est`;
  - permitted-speed hook on the rim (`v_perm`) and a target-speed marker;
  - colour by status: NoS white or grey, IndS yellow, OvS orange, WaS orange plus a chime, IntS red.
- **Target distance bar** with the number.
- **Planning area** for the next 4 km:
  - MRSP steps and the permitted-speed curve (`curve.vperm`);
  - signals with aspects, a gradient band, the TSR, and the level-crossing whistle marker.
- **Cab signal repeater:** the next signal's aspect (4-aspect) and distance.
- **Badges:**
  - mode (STANDBY, FS, TRIP, POST TRIP, ON SIGHT);
  - brake (SB or EB, labelled "Rakshak");
  - radio age;
  - advisor K_safe (N2);
  - a fault banner, for example "CHANNEL B LOST: EMERGENCY BRAKE. Stop, then ACK".
- **Buttons:** ACK (big), SOS, OVERRIDE (N1). In MANUAL, also a throttle (notch 0–8) and a brake handle (0–100%).

**Right: observer view** (for judges and the video, not part of the cab):
- Line schematic 0–12 km: signals and aspects, trains A and B to scale, tags, TSR, curve, gradient.
- Distance–speed graph: the actual speed trace, the EBI and P curves for the active target, and markers where I, W, SB and EB triggered.
- Channel panel: A and B side by side (cmd, status, mode, last 8 hex digits of the digest); `braked` state (RUN, or EB LATCHED with the reason); fault counters; event log (k, time, event).
- Link status for `telemd` and the bridge.

**Tech:** React + TypeScript + Vite, SVG for the dial and graphs (no chart library needed), state from 20 Hz ticks. The bridge reconnects every 1 s and the DMI shows "link lost" without breaking.

## 17. Schedule and cut lines

Assumptions: Relate by Neo4j takes most of Thu 10 and Fri 11, so those are evenings only; Sat 12 and Sun 13 are full days; Mon 14 is an evening; Tue 15 is for the video and submission. Adjust if that's wrong.

| When (IST) | Milestone | Done when |
|---|---|---|
| **Thu 10 Dec, evening, 2–3 h** | **M0 setup gate** | SDP 8.0 installed with the free licence; a VM with ≥ 4 vCPUs boots; `hello.c` built with qcc runs on the VM over ssh. Repo created (Apache-2.0); brief and `curves_ref.py` committed; `python3 tools/curves_ref.py` prints the numbers in §9.11 |
| Fri 11 Dec, evening, 3 h | M1 libcurves + golden tests; M2 skeletons | `test_curves` passes every golden vector. `common/` compiles for QNX. On the VM, `simd -s spad --no-brake-interface` prints the train state at 10 Hz and `inputd` publishes frames |
| Sat 12 Dec | M3 atp + braked + trackd | `spad` works end to end on QNX in the logs: SB at the SBI, stop before S2. `kill -9` on a channel gives EB. **Cut line, 22:00:** if 2oo2 isn't stable, ship one channel plus the `braked` deadline watchdog and present 2oo2 as the next step |
| Sun 13 Dec | M4 telemd + bridge + DMI; M5 faults | The DMI shows a live run. Every MVP fault is reproducible with `faultctl`. Record a rough first demo |
| Mon 14 Dec, evening | M6 SLM, users and permissions, evidence; then N1, N2 | SLM runs the system; `RESULTS.md` is generated; README evidence table done. N1 and N2 if everything is green |
| Tue 15 Dec | M7 video + Devpost | Video under 3:00 on YouTube; Devpost complete; **submit by 18:00 IST** (hard deadline 00:30 IST Wed 16 Dec) |

**If setup isn't working by Fri 11, 23:00:** post in the QNX Discord (the main help channel) right away and tell me; we decide that night whether to continue.

**Cut order when behind** (first to cut first): SOS (N6) → secpol (N5) → head-on (N3) → tacho/tag scenarios (N4) → codelab (N7) → AI advisor (N2) → rear-end (N1). Never cut: SPAD, the 2oo2 faults, the DMI, the evidence and the video.

## 18. Video, Devpost, evidence, codelab

### 18.1 Video script (target 2:55; 1080p; label any sped-up footage "2×")

| Time | Picture | Words / on-screen text |
|---|---|---|
| 0:00–0:12 | Observer view: a train approaching a red signal | "A loco pilot misses a red signal." |
| 0:12–0:27 | Text card | June 2024, Rangapani: a goods train ran into a stationary passenger train; around ten people died; neither had Kavach. Kavach coverage: a few thousand of about 70,000 route km (sources named on the card) |
| 0:27–0:47 | Architecture animation | Rakshak: Kavach-style onboard protection on QNX. Two channels, one vote, brakes by default |
| 0:47–1:25 | DMI + observer, `spad`, 2× | Indication, warning, service brake, stop short of the signal. Planning-area curve close-up |
| 1:25–2:10 | Terminal + DMI | Kill channel B: EB instantly; SLM restarts it; ACK. Corrupt A: mismatch, EB. Stall: timeout, EB. Kill `telemd`: DMI frozen, train still stops. CPU hog: 0 missed votes |
| 2:10–2:30 | Terminal | `ls -l /dev/rakshak` (0600, ATP user); EACCES as another user; `cat /dev/rakshak/brake-status`; `slog2info`; `RESULTS.md` (for example "80/80 injected faults → EB") |
| 2:30–2:47 | (N2) A/B | Slippery rail: without the advisor the train stops past the signal; with it, short. "AI can tighten, never loosen." |
| 2:47–2:55 | End card | Name, repo URL, disclaimer |

### 18.2 Devpost outline

- **Inspiration** (§3.1).
- **Why a real-time foundation** (Potential Impact asks for this explicitly): an ATP must decide within a fixed cycle every time; a late answer is treated as a fault and brakes the train. Fault containment (a crashed display or a runaway task can't touch the vital channels) and supervised restart are exactly what a microkernel with message passing provides.
- **What it does:** three bullets from §1.
- **How we built it:** the architecture picture and the evidence table.
- **Challenges:** determinism across channels, resync after a restart, the braking maths.
- **Accomplishments:** `RESULTS.md` numbers.
- **What we learned.**
- **What's next:** real hardware (Raspberry Pi 4/5 on QNX 8.0, for example with an RFID reader and a toy train), diverse channels, secpol, hardware-in-the-loop with a real tacho.
- **Built with:** QNX SDP 8.0, C11, QEMU/VMware, Python, Node, TypeScript, React.
- Also include test instructions and the disclaimer.
- **AI Creativity angle:**
  1. The advisor's tighten-only envelope is a pattern for using any AI model near a safety function.
  2. AI-written C is checked against an independent reference model (N-version style) and replay tests, as recorded in `AI_USAGE.md`.
- Keep the Devpost page unpublished until Tue 15 Dec: competitors can read public pages.

### 18.3 Evidence of QNX use (fill in function names and timestamps as you build)

| QNX feature | Where | Video |
|---|---|---|
| Resource manager, custom devctl, close detection | `qnx/braked/main.c`: `rk_io_devctl()`, `rk_io_close_ocb()`, `rk_io_read_status()` | 1:25, 2:10 |
| Message passing (synchronous devctl per frame) | `qnx/atp/main.c`: `send_vote()` | 1:25 |
| Pulses and timers | `qnx/inputd/main.c`: `publish_frame()` (`MsgSendPulse`); `timer_create(SIGEV_PULSE)` in `inputd`, `simd`, `braked` | 0:27 |
| Real-time priorities and CPU affinity | `config/rakshak-slm.xml`, `scripts/start_dev.sh` | 1:25 |
| Supervised restart (SLM) | `config/rakshak-slm.xml` | 1:30 |
| Process isolation and permissions | `braked` attr uid 1001, mode 0600; separate uids per process | 2:10 |
| Shared memory, slog2 | `common/rk_shm.c`, `common/rk_log.h` | 2:20 |
| Security policy (N5) | `config/secpol/rakshak.pol` | n/a |

### 18.4 Codelab (N7)

**"Build a fail-safe 2-out-of-2 voter with QNX message passing, pulses and a resource manager."** Six steps:

1. A periodic pulse timer.
2. A resource manager with a custom devctl.
3. Two voting clients.
4. Detecting client death in `io_close_ocb`.
5. Deadline checking.
6. Fault injection.

Read the qnx/codelabs README or CONTRIBUTING file first and copy an existing codelab's structure. Link the PR from Devpost.

Others are aiming for this bonus too (a beginner message-passing codelab; QNXForge Studio and VssWarden), so ours should be the advanced, fail-safe-patterns one.

## 19. Prompts for the coding agent

**Session start (every session):**
> Read docs/PROJECT_BRIEF.md §6, §7, §8, §12 and §14. Work only on the milestone I name. Before writing code, list the files you will create or change and the tests that will prove the milestone. Never weaken a test, and never edit tools/curves_ref.py or the golden files. Update docs/EVIDENCE.md whenever you use a QNX feature. Stop and ask if the brief is ambiguous.

**M0:**
> Create the repo skeleton from §13.1 (empty dirs with .gitkeep), an Apache-2.0 LICENSE, a README stub with the §6 disclaimer, the Makefile targets from §13.2 (qnx builds a hello.c for now), and scripts/deploy.sh plus scripts/run_remote.sh (scp and ssh, taking the target IP and RAKSHAK_DIR). Don't write any Rakshak logic yet.

**M1:**
> Implement libcurves (§9.3 steps 1–5, §9.4) in portable C11 with exactly the algorithm of tools/curves_ref.py: STEP 0.5 m, SPAN 6,000 m, the 0.05 floor, the same pos_for_speed, curves stored as a fixed array of 12,001 speeds with x = target − i·STEP. Add `make golden` and host/tests/test_curves.c reading the three golden CSVs with the tolerances in §9.12. Add `make host-test` and `make qnx-test`. Done when every vector passes.

**M2:**
> Implement common/ exactly as §8 (rk_msgs.h with static size asserts, rk_params.h from §9.2, rk_track_line1 and rk_scenarios from §11, rk_shm, rk_seqlock, CRC-32/IEEE, FNV-1a), then qnx/simd (§11.2–11.4, with a test-only --no-brake-interface flag) and qnx/inputd (§7.4, §8.1 ring and §8.3 pulses; until channels exist, log frames). Done when, on the VM, simd and inputd run the spad scenario and inputd logs frames with sane tacho, tag and radio values.

**M3:**
> Implement libatp (§9.5–9.9) with host/tests/test_atp.c and the determinism test (§15), then qnx/atp (§8.3, the catch-up rule in §9.8, fault hooks), qnx/braked (§10 exactly) and qnx/trackd (§11.1 aspects, radio at 1 Hz, scenario timeline, radio_off fault). Write scripts/start_dev.sh (§13.4) and stop.sh. Done when start_dev.sh spad shows I, W and SB events and a stop before 3,000 m, kill -9 on either channel latches CHANNEL_LOST, and the auto-ACK releases after the restart.

**M4:**
> Implement qnx/telemd (§8.4; curve samples with libcurves at 2 Hz), host/bridge (Node + TypeScript, TCP 7400 to WebSocket 7401, reconnecting) and a minimal host/dmi wired to live data (speed dial, permitted speed, status colours, ACK button, observer schematic, channel panel, event log). I will do the visual design; keep components clean and unstyled-but-tidy.

**M5:**
> Implement qnx/faultctl (init, kill, stall <s>, corrupt, radio on/off, sbfail on/off, slip, tagskip, status) and qnx/cpuhog (-p prio -C cpus -t seconds), then scripts/run_scenarios.sh, scripts/fault_campaign.sh and tools/summarize_runs.py producing docs/RESULTS.md (§15). Done when the MVP rows of §4.1 all show PASS.

**M6:**
> Write config/rakshak-slm.xml from §13.5 after checking the QNX 8.0 SLM reference; make the campaign run under SLM. Add the permission demo commands to the README. Fill docs/ARCHITECTURE.md (with the list of blocking calls in vital code), docs/EVIDENCE.md (§18.3) and docs/SAFETY_NOTES.md (§5, §9.10). Make sure the README meets every item in §2.2.

**N1–N6:** name the scenario row in §11.5 and the rules in §9.6–9.8, and ask for test_atp cases first.

**N2 extra:**
> tools/train_advisor.py trains a logistic regression on synthetic data (rain flag, wheel-slide events per km, brake demand), writes its coefficients into qnx/advisord/coeffs.h, and advisord publishes k = 0.9 − 0.2·p at 1 Hz. In libatp: k_used = (advice fresh && advice > 0) ? clamp(advice, K_SAFE_FLOOR, K_SAFE) : K_SAFE.

## 20. Risks

| Risk | Mitigation |
|---|---|
| QNX setup on your machine (macOS unsupported, licence, VM networking) | M0 tonight; the Fri 23:00 decision point; the QNX Discord |
| VM has fewer than 4 vCPUs | The 2-vCPU layout in §7.2 |
| False mismatches between channels | Field-wise digest, `-ffp-contract=off`, determinism and replay tests |
| SLM or secpol syntax unknowns | `start_dev.sh` works without them; read the docs before writing either |
| Time (Neo4j overlap, five days) | Milestone gates, the cut line on Sat, the cut order |
| Overclaiming | The §6 rules; describe results as simulated |
| Judges aren't rail experts | Observer view, plain-language captions, the pitch line |

## 21. Open questions for you

1. Host OS: Windows or Linux? If macOS, we need another machine; SDP 8.0 doesn't install there.
2. Do you have a Raspberry Pi 4 or 5? Running on real hardware would be a strong extra; otherwise it goes under "what's next".
3. Will anyone join you? A teammate could take N1 or N2, or the codelab.
4. Is Apache-2.0 fine?

## 22. Glossary

| Term | Meaning |
|---|---|
| **ATP** | Automatic train protection |
| **DMI** | Driver-machine interface (cab display) |
| **SPAD** | Signal passed at danger |
| **EOA / SvL** | End of authority (where the train must stop) / supervised location (the danger point, EOA + 50 m) |
| **MRSP** | Most restrictive speed profile |
| **TSR** | Temporary speed restriction |
| **EBD / SBD** | Emergency / service brake deceleration curves |
| **EBI / SBI / W / P / I** | Emergency brake intervention / service brake intervention / warning / permitted / indication limits |
| **V_ura** | Speed measurement inaccuracy |
| **K_safe** | Safety factor on emergency braking |
| **2oo2** | Two-out-of-two: both channels must agree before the train may run |
| **FS** | Full supervision mode |
| **Trip / Post-trip** | EB after passing a danger point / restricted movement after the pilot acknowledges |
| **Stationary Kavach** | Trackside unit that sends signal aspects by radio |
| **RDSO** | Research Designs and Standards Organisation (Indian Railways) |
| **SIL 4** | Highest safety integrity level |

## 23. Decision log

| Date | Decision | Why |
|---|---|---|
| 7 Dec | Hot Swap dropped (four similar entries); Alarm Guardian deprioritised (Systole, crowded medical) | Competition |
| 10 Dec | **Rakshak chosen**; category Automotive & Mobility | No direct competitor; impact story; QNX fit |
| 10 Dec | T_traction = the full cut-off time; no release speed; EB held to standstill + ACK; SB for EOA targets held to standstill | Conservative and simpler |
| 10 Dec | Position from the last tag in the frame (inputd); all ATP time from the frame; resync on ACK at standstill | Makes 2oo2 bit-exact and lets restarted channels rejoin |
| 10 Dec | `braked` takes no non-vital input; ACK reaches it only through both channels' `release_req` | A DMI bug can't release the brakes |
| 10 Dec | `simd` at priority 54 (it stands in for physics) | The CPU-hog demo must not freeze the world |
| 10 Dec | DMI in a host browser via a Node bridge | Speed; plays to your design and TypeScript strengths |
| 10 Dec | Train: illustrative 400 m, 1,000 t trainset with strong traction | Short demo runs (~2 min for `spad`) |
| 10 Dec | Speed targets end at V_target without a margin | Simpler, more restrictive |
| 10 Dec | Golden reference = our Python model (`tools/curves_ref.py`), not ERA's tool; ERA only for optional spot checks | ERA's tool models brakes differently; we need exact, scriptable vectors |
| 10 Dec | Report detection in cycles and counts, never in µs | Licence 4.6(i); VM timings aren't meaningful |

## 24. Sources

- 2024 West Bengal train collision, Wikipedia: https://en.wikipedia.org/wiki/2024_West_Bengal_train_collision
- Deccan Herald on the CRS inquiry, July 2024: https://www.deccanherald.com/amp/story/india%2Fwest-bengal%2Fkanchanjunga-accident-probe-finds-lapses-at-multiple-levels-says-incident-was-waiting-to-happen-3107808
- Business Standard, CRS calls Kavach a top priority: https://www.business-standard.com/india-news/accident-in-waiting-crs-slams-railways-on-kanchenjunga-accident-124071700263_1.html
- Kavach (train protection system), Wikipedia: https://en.wikipedia.org/wiki/Kavach_(train_protection_system)
- PIB, Kavach review, March 2026: https://pib.gov.in/PressReleasePage.aspx?PRID=2245720
- Business Standard, Kavach coverage (about 4.4% of the network): https://www.business-standard.com/india-news/railways-kavach-shield-north-india-rewari-delhi-bathinda-126071000691_1.html
- Railway Supply, Kavach 4.0 at 2,633 route km (31 Jul 2026): https://www.railway.supply/indian-railways-kavach-rollout-reaches-2633-route-km/
- ERA, SUBSET-041 v4.0.0 (accuracy §5.3.1.1 and §5.3.1.2): https://www.era.europa.eu/system/files/2023-09/index014_-_SUBSET-041_v400.pdf
- ERA, "Introduction to ETCS braking curves", and the University of Strathclyde dissertation on ETCS braking curves (fixed values, EBI and SBI formulas)
- QNX SDP 8.0 documentation: System Launch and Monitor; Security policies; Writing a Resource Manager; `on`, `slay`, `waitfor`, `mkqnximage`
- Hackathon rules and updates: https://qnx.devpost.com
