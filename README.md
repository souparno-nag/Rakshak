# Rakshak

> *Rakshak is an independent student project. It is not affiliated with or endorsed by Indian Railways, RDSO or any Kavach supplier, is not safety-certified, and must not be used with real trains.*

Rakshak is a Kavach-style onboard train protection unit on QNX 8.0. It stops a train before a red signal when the loco pilot doesn't, using ETCS-style braking curves. Two supervision channels on separate cores must agree every 50 ms, or a QNX resource manager applies the emergency brake. If Rakshak fails, the train stops too.

All train, track and brake parameters are illustrative.

## Status

Milestone M0: repository skeleton and build/deploy plumbing only. No Rakshak logic yet.

## Build and run (M0)

```sh
source ~/qnx800/qnxsdp-env.sh
make qnx                                   # builds build/qnx-x86_64/hello
scripts/deploy.sh <target-ip>              # copies binaries to $RAKSHAK_DIR/bin (default /data/rakshak)
scripts/run_remote.sh <target-ip> hello    # runs it on the target
```

## License

Apache-2.0. See `LICENSE`.
