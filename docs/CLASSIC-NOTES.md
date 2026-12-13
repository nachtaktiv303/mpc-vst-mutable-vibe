# Classic line (1.2.x): the 0.9.3 skin and engine, now with a Gen2 build

The SDK port (Akai's MPC Plugin SDK, 1.1.0) lives on the branch `sdk-port`; it was never published. This line (branch `classic-0.9`,
to become `main`) keeps the original open-mpc wrapper build and look and adds an aarch64 build for Gen2 (`targets` in `vst/vst.json`).
Name `Mutable Vibe`, uid `MtVb` (as 0.9.3, so old projects load).

## In the source since 0.9.3
- Drive and chorus run before the reverb and delay sends (old projects with drive sound different).
- LPG Decay works as a modulation destination; sample-accurate MIDI (`defines` in `vst/vst.json`, measured on device).
- `refresh_display` on the two-way switches; POLYPHONY is a detent (`qlink_ticks: 3`) so 2 and 3 voices can be hit with a Q-Link.
- `vst/skin_post.py` (run by the builder after the skin is generated): Q-Link banks = screen rows (`RowTopDown`, Q13-16 top row),
  POLYPHONY shown only for Rings models, LPG DECAY only for Plaits models. Fails when a page or control is missing.

## Wrapper
`nachtaktiv303/mpc-vst-plugins`, branch `classic-wrapper-fix` = open-mpc `10ffa294` plus one commit that reports the value a Q-Link
nudge settled on back to the host (options, whole numbers: POLY, OCTAVE, model, switches). Without it MPC's Q-Link display lags one
step behind. Pin = `d976bbbfc191c0bd701f7130f615f72c2923b6dc` (`.github/workflows/release.yml`); push that branch before running the
workflow. The same change as a patch: `tools/classic/wrapper-two-way-switch.patch`.

## Local Gen2 build and device test (no Docker)
`tools/classic/build_aarch64.sh` builds the .so with zig for the Live III (see the header for the work directory layout). Gen2 plugins
live as a folder in `<drive>/VST2 Plugins/` (`plugin.json` + `.so` + `Plugin Skins/`). Stop the MPC program (`systemctl stop acvs`)
before replacing a loaded `.so`: overwriting it in place crashes MPC with SIGBUS ("recovered from an internal error").

## Open
- Run the release workflow as a dry run and compare the previews with `screenshots/`; install the Gen2 zip on the Live III.
- `tested.json`: add the Live III entry once the release zip has been tested.
