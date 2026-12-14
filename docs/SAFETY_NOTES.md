# Safety notes

> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*

This file says what Rakshak does not do, what it simplifies, and where a rule of the brief is not followed to the letter. It is
meant to be read together with `docs/RESULTS.md` (what was measured) and `docs/ARCHITECTURE.md` (what the code does). Every
train, track and brake parameter is illustrative. The runs are on a QNX 8.0 VM and the simulation runs at real time, so
nothing here is a statement about QNX timing, and VM timings are not representative.

## 1. What this is, and is not

Rakshak is a Kavach-style demonstration: a supervision unit that brakes a simulated train before a red signal, built from
QNX primitives (a resource manager, message passing, per-process users and abilities, SLM). It is **not** Kavach, not
Kavach-compatible, not certified, and its numbers do not describe any real train. Nobody should use it near real trains.
"Kavach-style" is the most it claims. The braking maths is "simplified from the ETCS braking-curve model (SUBSET-026 §3.13)".

This is the kind of accident onboard train protection exists to prevent. We make no claim that Rakshak would have prevented any specific one.

## 2. Scope and non-goals (brief §5)

In scope: onboard supervision, fail-safe voting, simulation of the plant, track and wayside, the DMI, fault injection, evidence.

Not in scope:

- real Kavach messages, radio protocols or data formats (RDSO specifications);
- real RFID, radio or brake hardware;
- interlocking logic;
- certification;
- redundant hardware: both channels share one VM, so a hardware fault, a hypervisor fault or a QNX fault takes both down together;
- real Indian Railways data;
- supervising train B: it is scripted, not run by Rakshak.

## 3. Simplifications we state openly (brief §5)

1. Static track data (signal and tag positions, speed profile, gradients) is compiled into the onboard database. Real Kavach receives much of this from the Stationary unit. Dynamic data (aspects, temporary speed restrictions, other trains) does come by "radio" from `trackd`.
2. One input snapshotter (`inputd`) feeds both channels. The vote catches faults in the channels, not common-mode input faults. Frames carry a CRC and the channels range-check their inputs.
3. The braking maths is simplified from ETCS (section 4 below).
4. Train and brake parameters are illustrative.
5. The DMI runs in a browser on the host, not on QNX.

## 4. Braking-maths simplifications versus ETCS (brief §9.10)

1. No release speed (V_release = 0); SvL = EOA + 50 m.
2. For speed-decrease targets the EBD ends at V_target, with no extra speed margin at the target. This is more restrictive than ETCS.
3. T_traction is the full cut-off time (conservative). A_est is derived from measured speed.
4. The gradient is taken at the front end only. ETCS uses the most restrictive gradient under the train. Where the gradient under the train differs from the one at the front, Rakshak can therefore be less conservative than ETCS.
5. One set of brake parameters with a single K_safe, instead of ETCS's separate dry and wet rail factors.
6. No guidance curve, no section timers, no level transitions.
7. SB for an EOA target is held to standstill (simpler and conservative).

The reference model is `tools/curves_ref.py`. The C code in `libcurves` is checked against golden vectors produced from it
(`make host-test`, `make qnx-test`); the Python model is the golden reference and the golden files are never edited by hand.
There is no cross-check against ERA's own braking-curves tool.

## 5. The TAG_MISSED limitation

**What the brief says (§9.7, item 4).** A service brake for RADIO_TIMEOUT, TAG_MISSED or TACHO_FAULT is "held until standstill, then
released by an ACK once the condition has cleared".

**What the code does** (`libatp/atp.c:rk_atp_step`; `docs/ARCHITECTURE.md`, libatp decision 2).

- Two expected tags in a row that are not read (the front passes the tag position plus 20 m, i.e. `pos_min` does), or two unknown tag ids in a row, set the TAG_MISSED service brake.
- The radio and the tachometers can recover on their own, and the brake is released only when they have (an ACK at standstill with a fresh radio, with the tacho disagreement gone).
- The missed-tag condition **cannot** clear that way: it clears only by reading a tag, and a train that has stopped cannot read one. So an ACK at standstill clears the TAG_MISSED brake and resets the missed-tag count to zero **without the condition having cleared**. The next tag that is read re-anchors the position.

**What this means.**

- After the ACK the train can move off with a position that has not been re-anchored. The position doubt (`L_doubt`, and with it `pos_min` and `pos_max`) keeps growing with the distance since the last tag that was read, so the supervision limits stay conservative, but the check that would stop the train for missing tags is re-armed only after two further tags go unread.
- The release depends on the loco pilot's ACK. Rakshak does not know whether the pilot has made sure that the train can still locate itself.
- A real implementation would need a rule for this case (for example an on-sight or reduced-speed mode until the next tag). Rakshak does not have one.

**What is tested.** `host/tests/test_atp.c` (group 7 and the unknown-id case) checks that one missed tag is tolerated, that two give the brake at
`pos_min > tag + 20 m`, and that a good read resets the count. The behaviour after the ACK is as described above and is not covered by a
campaign or scenario row in `docs/RESULTS.md`. `faultctl tagskip` can create the fault on the VM; the MVP runs do not use it.

## 6. Other limits that matter

- **Common-mode and systematic faults.** Both channels run the same binary built from the same source (`libatp`). The 2oo2 vote catches a channel that dies, stalls, or computes a different answer (a flipped bit, corrupted state). It does not catch a mistake in the logic that both channels share. Tests, golden vectors and the closed-loop runs are what protect against that, and they do not prove its absence.
- **One frame builder.** A wrong frame from `inputd` is seen identically by both channels. The CRC and the range checks catch corruption in transit, not a wrong measurement.
- **Detection is measured, not timed.** The fault campaign reports frames from injection to latch: kill a channel at most 1 frame (N5; the latch is logged against the 50 ms frame counter, `braked` notices the close at once, in a 10 ms tick), stall or corrupt within 2 frames (100 ms), kill `inputd` 3 frames, kill `braked` 1 frame (the plant's fail-safe valve). The 2 frames for stall and corrupt follow from the rule that `braked` evaluates the vote for frame K when frame K+1 appears (brief §10.2). We make no wall-clock claim.
- **A restart that is faster than the detection.** Under SLM a killed `inputd` or `braked` is started again within about 2 ms, so the thresholds that detect their death (150 ms without a new frame; 50 ms of stale heartbeat) are never reached and nothing is latched. For these two kills the project owner set a different pass rule (a spec correction): `inputd`: the frame sequence has no gap in k and `braked` never evaluated a frame without both votes; `braked`: every new instance starts in EB_LATCHED (INIT) with EB applied and goes to RUN only after a pilot ACK. `docs/RESULTS.md` proves both for every injection from a trace of `braked`'s output and the frame ring. What this does not show: that nothing is lost in an outage of that length in a real system (the simulated plant keeps its state through a 2 ms gap), and nothing about outages longer than the restart (those latch, as the script-supervised campaign shows).
- **Fail-safe, not available.** Absence of a valid, agreed "no brake" vote means emergency brake (brief §7.3, P1). `braked` starts latched, and the plant applies EB when `braked`'s heartbeat stops. Every latch needs standstill and an ACK. So any fault makes the train stop; Rakshak does not try to keep the train running.
- **SLM can stop restarting.** SLM stops restarting a component that dies too often (its default is 2 per minute; `scripts/start_slm.sh` raises it to 30 per minute so that a fault campaign can kill a process every few seconds). A component that SLM has given up on stays dead, and the system stays in emergency brake. That is fail-safe, but it is not recovery. SLM itself is not supervised: what happens to the running processes if `slm` is killed has not been tested.
- **`simd` is not restarted.** The plant ending ends the run; the SLM configuration marks it `repair none`. When `simd` is killed the fail-safe chain is not exercised.
- **The advisor is a learned model on synthetic data and can be wrong.** It can only lower K_safe (the channels clamp the advice to [0.5, 0.9] and ignore advice older than 5 s), so a wrong answer costs earlier braking, never later. It does not make the train safe on slippery rail: with K 0.7 the supervision limits move earlier, but the true brake distance is whatever the adhesion allows. It reads the simulator's rain flag and wheel-slide events, which stand in for sensors that a real unit would have to provide and validate. Its training data is generated from a few lines in `tools/train_advisor.py`; it says nothing about real rail.
- **Peers: only a standing or slow train ahead in the same direction (N1).** The peer target uses the peer's rear from the last radio message (up to 1 s old, then dropped with the radio) and ignores its speed, so a train ahead that moves backwards or is still moving is not covered. Opposing trains (N3) are not used and there is no SOS reaction (N6); the reason bits are reserved. OVERRIDE is the pilot's authority to pass: Rakshak cannot tell a truly defective signal from a pilot who is mistaken, it only holds the train to 15 km/h and stops it short of a train that has been reported.
- **Non-vital code cannot release a brake.** `telemd`, the bridge and the DMI can only ask for an ACK, which the channels evaluate (brief §7.3, P7). The DMI's manual driving mode drives the simulated plant only, and Rakshak brakes over it.
- **Access control is by user and device mode.** `/dev/rakshak/brake` is mode 0600, owned by uid 1001 (the channels); uid 1002 (`telemd`) gets EACCES (`docs/RESULTS.md`, run `perm`). The CONNECTION ability is given to `inputd` only. Since N5 there is also a security policy (next bullet).
- **The security policy (N5) limits which processes can reach the brake, not what root can do.** On the secure image only `atp_t` can connect to `braked`'s channel (nothing else can open, `stat` or read `/dev/rakshak/brake` and `brake-status`; `telem_t` has no rule: `telemd` reads braked's state from `/rakshak_brake_out`), only `braked_t` can provide those two paths, only `input_t` can pulse `atp_t`; the same uid 1001 as any other type, or as root, is refused (`docs/RESULTS.md`, run `secpol`). **Root is trusted.** The operator's login type can start a process as any Rakshak type (`settypeid`, needed by the launch scripts), so whoever is root on the target can start an `atp_t` process and connect; the policy keeps other processes out, it does not guard against the operator. To read the brake state as the operator use `faultctl status` (shared memory); `on -T telem_t -u 1002:1002 cat /dev/rakshak/brake-status` does not work any more (refused, `telem_t` has no connection to `braked_t`). Not covered either: (a) the `/data` partition is not mounted `noexec`/`nosuid` and pathtrust is off, so root can replace the binaries; (b) `system.pol` is a policy learned from one set of runs, broader than a reviewed one (the login type holds many abilities), and nobody has reviewed it; (c) a policy only controls processes that are started with a type, and a start-up bug that leaves one untyped is not caught by it (`pidin -f an_` shows the types, the `secpol` run records them). The policy is also a source of new failures: a missing ability stops a process at start, which is fail-safe here (no vote, so EB) but not available.
- **The measurements are on a VM.** The simulation runs at real time on a 4-vCPU QEMU guest. Nothing here shows what the system would do on slower hardware, under real I/O load or with real sensors.
