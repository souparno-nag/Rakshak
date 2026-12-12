# Evidence of QNX use

| Feature | Where (file:function) | Milestone | Notes |
|---|---|---|---|
| QNX SDP 8.0.6 cross-compiler `qcc -Vgcc_ntox86_64` | `Makefile` (`$(BUILD)/hello`) | M0 | Builds `qnx/hello/hello.c` for the QEMU x86_64 VM |
| Native QNX process on the target VM | `qnx/hello/hello.c:main` | M0 | Smoke test run through `scripts/run_remote.sh` |
