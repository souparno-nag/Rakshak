# Demo recording tools

Records the DMI demo takes headless (Playwright + Chromium), with an events log taken from the real telemetry, captioned copies, and the terminal clip.
Not part of the product. `npm install && npx playwright install chromium` once; `node_modules/` is ignored by git.

    node record_take.mjs spad|base|rear_end|adhesion_off|adhesion_on   # <OUT>/<take>.webm, <take>_events.json, logs/<take>/   (OUT default ~/Videos/rakshak)
    python3 captions.py <take>_events.json                              # <take>_captions.json and <take>_captioned.mp4 (H.264, 1080p, 30 fps, CRF 18)
    node record_terminal.mjs                                            # terminal.mp4 (25 s) from terminal_capture/*.txt and docs/RESULTS.md
    node shot.mjs out.png [wait_s]                                      # one full-size screenshot of the DMI

Needs: the bridge (`host/bridge`, `npm run dev`) and the DMI (`host/dmi`, `npm run dev`) running, `TARGET` in `.env`, the secure image deployed.

Decisions and limits:
- **Viewport.** The brief says 1920x1080. At that size (browser zoom 100%) the observer pane of the DMI is 132 px taller than the window and its BRAKED panel
  is cut off. The recorder therefore uses a CSS viewport of 2560x1440 at device scale 0.75 (browser zoom 75%) and records 1920x1080: every panel is visible. The DMI itself is not changed.
- **Timing.** Event times are seconds from the start of the video (the page, and so the video, is created at t0). They are the arrival times of the telemetry the DMI received.
  Checked against the pixels: the first change of Channel A's status field is 0.04 s before the event time. Playwright keeps recording about 0.9 s after the stop request; the stop request is
  moved earlier by that, so the tail after the run end is 5.0 s (`seconds_after_run_end` in the events file says what it was).
- **Format.** Raw takes are Playwright's WebM (VP9, 25 fps, no audio). The captioned copies repeat frames to reach 30 fps; nothing is cut or sped up.
- **Font.** Inter SemiBold is not installed here; the captions use DejaVu Sans Bold.
- **Base take.** Each fault after the first is injected when braked is back in RUN *and* the train is above 25 km/h again (otherwise the fault would hit a train that is standing still).
