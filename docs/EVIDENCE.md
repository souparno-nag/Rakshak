# Evidence of QNX use

| Feature | Where (file:function) | Milestone | Notes |
|---|---|---|---|
| QNX SDP 8.0.6 cross-compiler `qcc -Vgcc_ntox86_64` | `Makefile` (`$(BUILD)/hello`) | M0 | Builds `qnx/hello/hello.c` for the QEMU x86_64 VM |
| Native QNX process on the target VM | `qnx/hello/hello.c:main` | M0 | Smoke test run through `scripts/run_remote.sh` |
| Tool availability on target: `on`, `slay`, `waitfor`, `slog2info` present; `slm` absent | n/a (README, "Target tools") | M0 | Checked with `which` over ssh |
| QNX target math library (`-lm`) and C11 libcurves running natively on QNX x86_64 | `libcurves/curves.c:rk_curve_build`, `rk_limits`, `rk_permitted_speed` | M1 | Same golden vectors pass on host gcc and on the VM (`make qnx-test`) |
| Cross-compiled test binary deployed and run on the target | `Makefile:qnx-test`, `scripts/deploy.sh`, `scripts/run_remote.sh` | M1 | `qcc -Vgcc_ntox86_64` build in `build/qnx-x86_64-tests/` |
