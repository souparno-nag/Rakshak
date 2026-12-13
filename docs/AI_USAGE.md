# AI usage

> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*

This file says which parts of Rakshak were written or checked with AI help, and how each part was verified (brief §6, rule 9).

## What was AI-assisted

**Tool.** Claude Code (Anthropic's coding agent, in the terminal), working in this repository under the project owner's direction, one
milestone at a time (M0 to M6, then the extension N1), with `docs/PROJECT_BRIEF.md` as the specification. The git history is the record: one or more commits per
milestone, with the milestone ID in the message.

| Part | Files | AI-assisted | Notes |
|---|---|---|---|
| Build, deploy and run scripts | `Makefile`, `scripts/*.sh` | yes | Run on the VM before they were committed; several were corrected after a first run failed (see "Mistakes found by running it") |
| Braking curves and limits | `libcurves/` | yes | Checked against golden vectors from the independent reference model (below) |
| Supervision channel logic | `libatp/` | yes | Pure C11 state machine; unit tests, determinism test and host-versus-VM digest check |
| Common library | `common/` | yes | Shared memory, seqlock, CRC, scenarios, track data, QNX pulse helpers |
| The processes on QNX | `qnx/braked`, `atp`, `inputd`, `simd`, `trackd`, `telemd`, `faultctl`, `cpuhog` | yes | Run on the VM; every milestone's behaviour was checked there |
| Host tests | `host/tests/` | yes | `make host-test`, and the same sources built with `qcc` for the VM (`make qnx-test`) |
| Bridge and DMI code | `host/bridge`, `host/dmi` | yes | The visual design of the DMI is the owner's; the code reads every colour, size and spacing from `host/dmi/src/tokens.ts` |
| Results and summaries | `tools/summarize_runs.py`, `docs/RESULTS.md` | yes (the tool); `RESULTS.md` is generated | The expectations are written in the tool before the runs, and a run that is missing shows as NOT RUN, never PASS |
| SLM configuration | `config/rakshak-slm.xml`, `scripts/start_slm.sh` | yes | Tags checked against the QNX 8.0 `slm` reference in the SDP, then compared with `start_dev.sh` by `scripts/rk_launch_compare.sh` |
| The codelab (N7) | `codelab/` | yes | Text and code written with the agent; every step was built with `qcc` and run on the VM by `codelab/test/run_tests.sh`, and the code blocks and terminal outputs in the codelab are generated from the tested sources and the recorded runs (`codelab/tools/build_codelab.py`), not typed |
| Documents | `README.md`, `docs/ARCHITECTURE.md`, `docs/EVIDENCE.md`, `docs/SAFETY_NOTES.md`, this file | yes | Claims point to a file, a function or a run; see "Documents" below |

**Not AI-written, or decided by the owner:**

- The decisions that changed a number or a rule. For example: the bound for stall and corrupt injections is 2 frames (100 ms), set by the project owner as a correction of the specification on 12 Dec 2026, after the campaign measured exactly 2 for all 40 stall and corrupt injections. The agent had been blocked from raising it on its own.
- The visual design of the DMI.
- The choice to publish only our own software's results, and nothing about QNX performance (brief §2.3, §6).

**The one learned model (N2).** The adhesion advisor (`qnx/advisord`) is a small logistic regression trained on synthetic data by `tools/train_advisor.py`; no real data is used. It is non-vital and advisory only: the channels clamp what it publishes to K_safe in [0.5, 0.9] and ignore it when it is stale, so it can only make braking more cautious (`test_atp` group 16). Every other braking decision comes from deterministic code (`libcurves`, `libatp`) that is a pure function of its input frame.

## How it was verified

AI-written safety logic is only trusted as far as it is checked by something that is not the same AI. These are the checks, with where to look.

1. **Golden vectors from an independent model.** `tools/curves_ref.py` is a separate Python implementation of the braking curves. `make golden` regenerates `host/tests/golden/*.csv` from it; the files are never edited by hand, and the reference is never edited to make a test pass (brief §14). `host/tests/test_curves.c` compares `libcurves` against them (1,133 checks on the host, `make host-test`) and the same test, built with `qcc`, passes on the VM (`make qnx-test`). The agreement required is within 0.5 m (brief §9.11).
2. **Unit tests of the channel logic.** `host/tests/test_atp.c`: 14,911 checks on the host (approach to red, ceiling overspeed, radio timeout, tacho fault, missed tags, ACK and release, trip and post-trip, resync after a channel restart, and for N1 the ON_SIGHT rules and the same-direction peer target, written before the code).
3. **Determinism and digest identity, host versus VM.** In `test_atp` (group 9) two copies of the channel state are stepped on the same 2,000 frames and produce the same digest every frame; one flipped bit makes the digests differ on the next step, and every byte of the logic state is covered by the digest. After frame 2,000 the digest is `0caddf8e455ed33f` on the host, and the same number comes out on the VM (`make host-test` and `make qnx-test`). This is the check that the channels compute the same thing on both machines. The digest identity is on a synthetic closed loop; recording a live run and checking it offline is future work (README, "What's next").
4. **Closed-loop scenario tests.** `host/tests/test_scenarios.c` runs the plant, the pilot models, one channel and a small model of `braked` on the host. Its stop positions match the VM's (for example `spad`: 2,909.8 m on the host, 2,911.5 m on the VM) and it was used to tune the OBEY pilot.
5. **Runs on QNX.** Every scenario, isolation run and single-fault run in `docs/RESULTS.md` was run on the VM and judged by `tools/summarize_runs.py` against expectations that are written in the tool, not read from the logs.
6. **Fault campaign.** Eight fault types, 10 injections each, on the `campaign` scenario, with `faultctl -w` recording the frames from injection to latch. It was run with SLM restarting what was killed and with the script doing it; both are in `docs/RESULTS.md`. Under SLM, `kill inputd` and `kill braked` are undone within about 2 ms, before anything is latched; for those two the project owner set a different pass rule, which `tools/summarize_runs.py` checks for every injection from a trace of `braked`'s output and the frame ring (`faultctl trace`). The proofs were tested with synthetic traces that must fail (a gap in k, a counter that moves, a `braked` that comes up in RUN, a release without an ACK).
7. **SLM.** The configuration is checked against the QNX 8.0 `slm` reference in the SDP and not written from memory. `scripts/rk_launch_compare.sh` starts the system both ways and diffs `pidin` for every process (priority, policy, uid, gid, runmask, abilities).
8. **Compiler.** C11 with `-Wall -Wextra -Werror -O2 -ffp-contract=off`, for the host and for `qcc -Vgcc_ntox86_64` (gcc 12.2.0).
9. **Documents.** The `file:function` references in `docs/EVIDENCE.md` were checked by a script at M6 against the sources (each file exists and each function name occurs in it); numbers in `docs/RESULTS.md` are generated from the logs and not typed.

## Mistakes found by running it

Running on the VM found things that the agent's first version got wrong. They are listed because they are the reason to read the code and not trust it:

- The OBEY pilot of the brief did not finish `normal` without service and emergency brake; it now plans on the indication curve (`docs/ARCHITECTURE.md`, M5).
- After a radio-timeout service brake the train never moved again: the plant locked the traction out and the pilot never closed the throttle. The host test could not show it because its small `braked` has no such delay.
- The target's `sh` does not support `|` inside `${var%%pattern}`, which silently produced an empty first campaign.
- `inputd` could not pulse the channels of another user without the CONNECTION ability; found as EPERM on the VM and fixed in `start_dev.sh` and in the SLM configuration.
- `inputd` pulses ran the channels at its own priority 52 instead of 50; seen with `pidin`, fixed by an explicit pulse priority.
- A note that `slm` was "not in the image" was not the whole story: it is in the SDP and runs on the VM unchanged (M6).
- With SLM, two rows of the fault campaign (`kill inputd`, `kill braked`) did not latch, because SLM restarted the process in about 2 ms. They were first reported as FAIL under the unchanged rule; the owner then replaced the rule for those two rows (a spec correction), and they are now proved per injection instead. The first version of the `kill inputd` proof compared only the first and last latch counter; a synthetic trace showed that a mid-window latch would slip through, and it now checks every sample.

- N1: the first version of the peer target left the far end-of-line signal as the displayed active target while the train was still far from the train ahead, because both targets allowed the same speed and the first one in the list won. `test_atp` found it (the peer target must be the active one); the tie now goes to the nearest target.

## What was not independently reviewed

The code has not been reviewed by a safety engineer or by anyone outside the project, and Rakshak is not certified or certifiable as it stands (`docs/SAFETY_NOTES.md`). The tests show that the software does what the tests say on this VM; they do not show the absence of a mistake that the agent and the tests share.

## Provenance of the idea, the brief and the reference model

The project idea was chosen by the owner from AI-assisted brainstorming. The project brief (`docs/PROJECT_BRIEF.md`) and the reference braking model (`tools/curves_ref.py`) were drafted by Claude (Anthropic) in a planning conversation, directed and reviewed by the owner, who made the design decisions.
The reference model was cross-checked by an independent C port written only from the brief's maths section, which matched all 124 limit vectors of `curves_golden.csv` before implementation began (the owner's account; the port is not part of this repository, so the repository itself cannot show this check).
The implementation was written with an AI coding agent (Claude Code), milestone by milestone, and verified by the golden vectors, bit-identical channel-state digests on the host and the VM, closed-loop scenario runs and the fault campaign (see "How it was verified").

## To be confirmed by the project owner

This file only states what can be checked from the repository and from the work of this agent. These facts are not in the repository and the owner should add or correct them before the file is submitted:

- Which parts of `host/dmi` (layout, components) were written by hand and which by the agent, beyond the visual design.
- Any other AI tool used for the video script, the Devpost text or the artwork.
