# Classic line (1.2.x): the 0.9.3 skin and engine, now with a Gen2 build

This line keeps the original open-mpc wrapper build and look and adds an aarch64 build for Gen2 (`targets` in `vst/vst.json`).
Name `Mutable Vibe`, uid `MtVb` (as 0.9.3, so old projects load).

## In the source since 0.9.3
- Drive and chorus run before the reverb and delay sends (old projects with drive sound different).
- LPG Decay works as a modulation destination; sample-accurate MIDI (`defines` in `vst/vst.json`, measured on device).
- `refresh_display` on the two-way switches; POLYPHONY is a detent (`qlink_ticks: 3`) so 2 and 3 voices can be hit with a Q-Link.
- `vst/skin_post.py` (run by the builder after the skin is generated): Q-Link banks = screen rows (`RowTopDown`, Q13-16 top row),
  POLYPHONY shown only for Rings models, LPG DECAY only for Plaits models. Fails when a page or control is missing.

## Wrapper and release tool (1.2.1)
`nachtaktiv303/mpc-vst-plugins`, branch `classic-wrapper-fix-2` = open-mpc `a689c37a` plus one commit that reports the value a Q-Link
nudge settled on back to the host (options, whole numbers: POLY, OCTAVE, model, switches). Upstream writes `plugin.json` and the Gen2
`INSTALL.md` itself now, so the two earlier `release.py` backports are gone. Pin = `7ea3b68a36c8596541a9c8adbd8d354aaa116ee6`
(`.github/workflows/release.yml`); push that branch before running the workflow. The zips carry `LICENSE` through the `extra` input.

## Local Gen2 build and device test (no Docker)
`tools/classic/build_aarch64.sh` builds the .so with zig for the Live III (see the header for the work directory layout). Gen2 plugins
live as a folder in `<drive>/VST2 Plugins/` (`plugin.json` + `.so` + `Plugin Skins/`). Stop the MPC program (`systemctl stop acvs`)
before replacing a loaded `.so`: overwriting it in place crashes MPC with SIGBUS ("recovered from an internal error").

## Open
- Run the release workflow as a dry run and compare the previews with `screenshots/`; install the Gen2 zip on the Live III.
- `tested.json`: add the Live III entry once the release zip has been tested.
