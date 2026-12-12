# Rakshak

> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*

Rakshak is a Kavach-style onboard train protection unit on QNX 8.0. It stops a train before a red signal when the loco pilot doesn't, using ETCS-style braking curves. Two supervision channels on separate cores must agree every 50 ms, or a QNX resource manager applies the emergency brake. If Rakshak fails, the train stops too.

All train, track and brake parameters are illustrative.

## Status

Milestones done: M0 (skeleton, build/deploy), M1 (libcurves: braking curves and supervision limits, tested against golden vectors from `tools/curves_ref.py`).

## Build and run (M0)

The target VM's IP changes when it is rebuilt (`mkqnximage --getip`). It lives in one place, `.env`:

```sh
cp .env.example .env      # then edit TARGET if the VM's IP changed
source ~/qnx800/qnxsdp-env.sh
make qnx                  # builds build/qnx-x86_64/hello
make deploy               # or: scripts/deploy.sh [ip]   (uses TARGET from .env)
scripts/run_remote.sh hello   # or: scripts/run_remote.sh <ip> hello
```

`TARGET=<ip> make deploy` and an explicit IP argument both override `.env`.

### Tests

```sh
make host-test    # libcurves vs golden vectors, host gcc
make qnx-test     # same tests built with qcc, deployed with the golden files, run on the VM (needs TARGET)
make golden       # regenerate host/tests/golden/*.csv from tools/curves_ref.py (never edit them by hand)
```

### Target directory

`RAKSHAK_DIR=/data/rakshak`. On the QEMU VM (checked 12 Dec 2026) `/data` is a writable 63 MB disk partition, so files survive reboots. `/tmp/rakshak` would be lost on reboot; set `RAKSHAK_DIR=/tmp/rakshak` in `.env` only if `/data` is unavailable. Logs and pid files go to `/tmp/rakshak/logs` and `/tmp/rakshak/run` regardless (brief §13.3).

### Target tools (checked on the VM)

`on`, `slay`, `waitfor` and `slog2info` are present. **`slm` is not present** in this VM image, so the dev launch path (`scripts/start_dev.sh`, brief §13.4) is the one to use for now; the SLM config (§13.5) will need an image that includes it.

## License

Apache-2.0. See `LICENSE`.
