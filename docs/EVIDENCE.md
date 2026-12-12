# Evidence of QNX use

| Feature | Where (file:function) | Milestone | Notes |
|---|---|---|---|
| QNX SDP 8.0.6 cross-compiler `qcc -Vgcc_ntox86_64` | `Makefile` (`$(BUILD)/hello`) | M0 | Builds `qnx/hello/hello.c` for the QEMU x86_64 VM |
| Native QNX process on the target VM | `qnx/hello/hello.c:main` | M0 | Smoke test run through `scripts/run_remote.sh` |
| Tool availability on target: `on`, `slay`, `waitfor`, `slog2info` present; `slm` absent | n/a (README, "Target tools") | M0 | Checked with `which` over ssh |
| QNX target math library (`-lm`) and C11 libcurves running natively on QNX x86_64 | `libcurves/curves.c:rk_curve_build`, `rk_limits`, `rk_permitted_speed` | M1 | Same golden vectors pass on host gcc and on the VM (`make qnx-test`) |
| Cross-compiled test binary deployed and run on the target | `Makefile:qnx-test`, `scripts/deploy.sh`, `scripts/run_remote.sh` | M1 | `qcc -Vgcc_ntox86_64` build in `build/qnx-x86_64-tests/` |
| POSIX shared memory (`shm_open`, `mmap`, objects under `/dev/shmem`) | `common/rk_shm.c:rk_shm_create`, `rk_shm_open_ro` | M2 | Single-writer objects, readers open read-only and retry; seqlock and frames ring tested on the VM (`test_common`) |
| C11 atomics seqlock across processes and threads on QNX | `common/rk_seqlock.h:rk_sl_write`, `rk_sl_read` | M2 | 200,000-write torn-read stress on the 4-vCPU VM: 0 torn reads |
| Channels and pulses: `ChannelCreate`, `MsgReceive` | `qnx/simd/main.c:main`, `qnx/inputd/main.c:main` | M2 | Each process waits only on its own channel |
| Timer pulses: `timer_create(CLOCK_MONOTONIC)` with `SIGEV_PULSE_INIT`, `timer_settime`, `ConnectAttach(_NTO_SIDE_CHANNEL)` | `common/rk_qnx.h:rk_pulse_timer` | M2 | simd 10 ms tick, inputd 50 ms tick (inputd measured 19.99-20.00 Hz) |
| slog2: `slog2_register`, `slog2f`, `slog2info` | `common/rk_log.h:rk_log_init`, `rk_log` | M2 | Buffer set per process, named after it; events checked with `slog2info` |
| `on -C <cpu> -p <prio>f` (CPU pinning, FIFO priority) | `scripts/m2_demo.sh` | M2 | inputd on CPU 1 at 52f, simd on CPU 0 at 54f (brief 7.2) |
| `pidin`, `slay`, `/dev/shmem` inspection | `scripts/m2_demo.sh` | M2 | Process and pid-file checks after each run |
| libatp (portable C11 state machine, no OS calls) built with qcc and run on QNX x86_64 | `libatp/atp.c:rk_atp_step`, `rk_atp_digest` | M3a | `make qnx-test`: 9,356 checks pass on the VM; the digest after a 2,000-frame closed-loop run (`0caddf8e455ed33f`) is identical on the host and on QNX |
