# Codelab (N7): a fail-safe 2-out-of-2 voter on QNX

"Build a Fail-Safe 2-out-of-2 Voter with QNX Message Passing, Pulses and a Resource Manager": a standalone codelab for
[github.com/qnx/codelabs](https://github.com/qnx/codelabs), in that repository's format. It does not depend on Rakshak.

| Path | What |
|---|---|
| `markdown/fail-safe-voter-qnx/` | **What goes in the pull request**: the codelab (`fail-safe-voter-qnx.md`) and `src/`, the complete program of every step. The contribution guide says a PR may only add files under `markdown/<id>/` |
| `fail-safe-voter-qnx.md.in` | The text of the codelab with `@@` directives. `tools/build_codelab.py` expands them into code blocks taken from `src/` and into terminal output taken from `test/out/`, so nothing a reader sees in a code block is typed by hand |
| `src/step1 ... step6` | The programs: step 1 a pulse timer, 2 a resource manager with a devctl, 3 two voting clients (with the single-slot trap), 4 `io_close_ocb`, 5 the vote history and deadline, 6 the fault-injection scripts (it runs the step 5 programs) |
| `test/` | `run_tests.sh` builds every step with `qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror`, copies it to the target (`TARGET` in `../.env`) and runs `test/vm/stepN.sh`; what each step printed is kept in `test/out/` |
| `tools/build_codelab.py` | assembles the markdown; `--check` fails when the committed markdown is not what the template and the recorded outputs give |

## Rebuild and re-test

```sh
source ~/qnx800/qnxsdp-env.sh
codelab/test/run_tests.sh            # all six steps on the target; or: run_tests.sh 3 5
python3 codelab/tools/build_codelab.py
```

If the outputs change (frame numbers, pids), the code blocks follow them. The prose avoids run-specific numbers except where it says
"in the run above"; read the generated markdown once after a re-run.

## Opening the pull request

Follow the repository's own guide (`markdown/codelab-to-create-codelab`):

```sh
git clone https://github.com/<you>/codelabs.git && cd codelabs      # your fork of qnx/codelabs
git checkout -b fail-safe-voter-qnx
cp -r <rakshak>/codelab/markdown/fail-safe-voter-qnx markdown/
git add markdown/fail-safe-voter-qnx && git commit -m "add the fail-safe 2oo2 voter codelab" && git push -u origin fail-safe-voter-qnx
```

Touch nothing else: the guide says changes outside `markdown/<id>/` get a PR rejected. Check before you push:

* `authors:` in the metadata is `souparno-nag` (the git user of this repository): put the name you want shown.
* `published: 2026-12-13` is "the date it first goes live" and the guide says never to change it afterwards: set it to the day you open the PR.
* `categories: Real-Time & Safety` is a **new** topic label (none of the existing ones fits: Getting Started, Porting & Open Source, AI & ML, Graphics & Games, Camera & Sensors, OTA, Contributing). The guide says a new label becomes a new filter by itself.
* `tags: advanced`, `platforms: QEMU`, `status: published` (the template starts at `draft`).
* The sources link points at `https://github.com/qnx/codelabs/tree/main/markdown/fail-safe-voter-qnx/src`, which exists once the PR is merged.
* The overview names Rakshak in one sentence; delete it if you want the codelab to be entirely free of the project.

The page was rendered with the QNX fork of `claat` (`github.com/qnx/tools`, built from source) to check the metadata, nine steps (overview, set-up,
the six steps, summary) and the 90 minutes of total duration. `node generate-codelabs.js` and the landing-page tests were not run, since a PR
that follows the guide does not touch them.
