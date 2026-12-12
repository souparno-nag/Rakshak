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
| Resource manager: `dispatch_create`, `resmgr_attach` (two paths), `iofunc_func_init`, `iofunc_attr_init`, overridden `io_devctl`, `io_close_ocb`, `io_read`, `io_write` | `qnx/braked/main.c:main`, `brake_devctl`, `brake_close_ocb`, `status_read` | M3b | `/dev/rakshak/brake` 0600 owned by uid 1001; `/dev/rakshak/brake-status` 0444 |
| devctl with a custom command and payload (`__DIOT`), client side and server side | `common/rk_qnx.h` (RK_DCMD_*), `qnx/atp/main.c:brake_connect`, `qnx/braked/main.c:brake_devctl` | M3b | HELLO and VOTE; the server returns errno values (EBUSY, EINVAL, EPERM) that `devctl()` passes straight back |
| Channel-loss detection through `io_close_ocb` (client killed with SIGKILL) | `qnx/braked/main.c:brake_close_ocb` | M3b | CHANNEL_LOST latched in the same millisecond as `faultctl kill atp-b` (frame 909 to frame 909) |
| Pulses on a dispatch handle: `pulse_attach`, `message_connect(MSG_FLAG_SIDE_CHANNEL)`, periodic `timer_create` | `qnx/braked/main.c:main`, `on_tick` | M3b | braked's 10 ms tick |
| Cross-process pulses: `ConnectAttach`, `MsgSendPulse`, `ConnectDetach`, re-attach when the pid changes | `qnx/inputd/main.c:channel_update`, `channel_pulse` | M3b | Frame pulses to atp A and B; a restarted channel is picked up from its status object |
| Per-process users and abilities: `on -u uid:gid`, `on -A connection,allow,nonroot` | `scripts/start_dev.sh` | M3b | inputd (uid 1003) needs `PROCMGR_AID_CONNECTION` to pulse a channel owned by uid 1001; without it `MsgSendPulse` fails with EPERM |
| Device permissions as access control (EACCES) | `qnx/braked/main.c` (`attr.uid/gid`, mode 0600) | M3b | uid 1002 gets EACCES opening `/dev/rakshak/brake`; `cat /dev/rakshak/brake-status` works |
| CPU pinning and priorities per process: `on -C <cpu> -p <prio>f` | `scripts/start_dev.sh` | M3b | braked and inputd on CPU 1, simd and trackd on CPU 0, atp A on CPU 2 and B on CPU 3 |
| Process monitoring: `waitfor`, `slay`, `pidin` | `scripts/start_dev.sh`, `scripts/stop.sh`, `scripts/m3b_check.sh` | M3b | |
| Pulse priority: `MsgSendPulse(coid, 50, ...)` sets the priority the receiving channel runs at while handling the pulse | `qnx/inputd/main.c:channel_pulse`, `common/rk_params.h:RK_FRAME_PULSE_PRIO` | M3b | `pidin` shows atp at 50f (52f with priority -1) |
| BSD sockets on QNX 8.0 (`-lsocket`): `socket`, `bind`, `listen`, `accept`, non-blocking `send`/`recv`, `poll` on sockets, `SO_REUSEADDR`, `TCP_NODELAY` | `qnx/telemd/main.c:main`, `listen_on`, `accept_client`, `client_flush` | M4 | One thread serves up to 4 TCP clients; `Makefile` links `-lsocket` |
| Non-vital process at low priority and its own uid: `on -p 10r -C 0 -u 1002:1002` | `scripts/start_dev.sh`, `qnx/telemd/main.c` | M4 | telemd cannot open `/dev/rakshak/brake` (EACCES, as in M3b); it never sends a message to a vital process |
| Fault isolation shown end to end: telemd killed during `spad`, the train still stops before S2 | `scripts/m4_check.sh isolate`, `qnx/telemd/main.c` | M4 | Result in the README (M4 results) |
| Read-only POSIX shared memory of every other process, through the seqlock, re-opened when a writer restarts | `qnx/telemd/main.c:read_sources`, `src_try_open` | M4 | telemd reads, never writes, the vital objects |
| libcurves on the target for display curves at 2 Hz | `qnx/telemd/main.c:curve_update` | M4 | `rk_target_build`, `rk_permitted_speed_m`, `rk_limits_m` |
| Resource-manager event ring decoded into event lines | `qnx/telemd/main.c:braked_events` | M4 | START, HELLO, RELEASED and the latch reasons from `/rakshak_brake_out` |
| Thread CPU affinity and real-time priority: `ThreadCtl(_NTO_TCTL_RUNMASK)`, `pthread_setschedparam(SCHED_FIFO)` | `qnx/cpuhog/main.c:hog_main` | M5 | One busy thread per CPU at a chosen priority: below the channels' 50 nothing changes, above 50 on one channel's CPU braked times out |
| Process control for fault injection: `kill(SIGKILL)`, `kill(SIGSTOP/SIGCONT)` on QNX processes, restart under `on` with the same user, priority and CPU | `qnx/faultctl/main.c:cmd_kill`, `cmd_stall`, `scripts/rk_launch.sh`, `scripts/restart.sh` | M5 | `faultctl -w` records the frames until braked latched |
| Fail-safe chain measured: channel killed, stalled, corrupted, inputd killed, braked killed | `scripts/rk_run.sh`, `scripts/rk_campaign.sh`, `docs/RESULTS.md` | M5 | Counts in frames, never times |
| Resource-manager access control demonstrated | `scripts/rk_run.sh perm`, `docs/RESULTS.md` | M5 | uid 1002 gets EACCES on `/dev/rakshak/brake`, uid 1001 opens it |
| Same tests built with qcc and run on the VM, including the closed-loop scenarios | `host/tests/test_scenarios.c`, `Makefile:qnx-test` | M5 | Same stop positions on the host and on QNX |
