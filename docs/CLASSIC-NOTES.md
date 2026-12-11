# Classic 0.9 branch: old skin, Gen2 build (work in progress, not released)

Branched from `mutable-vibe-vst-v0.9.3`. The author prefers this skin to the 1.1.0 (Akai SDK) one.
State on 2026-12-11, tested by hand on an MPC Live III (MPC OS 3.10.1) as a side-by-side test plugin
("Mutable Vibe Alt", uid `MtVa`). A release has to keep the 0.9.3 name and uid `MtVb` so old projects load.

## In the source
- Drive and chorus run before the reverb and delay sends (old projects with drive sound different).
- LPG Decay works as a modulation destination (not yet checked by ear).
- Sample-accurate MIDI (`defines` in `vst/vst.json`; measured on device).
- `refresh_display` on the two-way switches (did not fix the Q-Link display by itself; the wrapper patch did).

## Not in the build pipeline yet (`tools/classic/`)
- `wrapper-two-way-switch.patch`: open-mpc wrapper (commit 10ffa294): report a settled two-way switch back to
  the host, otherwise the Q-Link display shows the opposite state. Confirmed on device. Propose upstream.
- `fix_skin.py`: applied to the 0.9.3 skin after generation. Q-Link banks = screen rows
  (`RowTopDown`, Q13-16 top row); Polyphony only for Rings models, LPG Decay only for Plaits.
- `build_aarch64.sh`: local Zig build used for the test (no Docker). The params header comes from
  `gen_vst.py vst/vst.json --params-h`; the skin was taken from the 0.9.3 release zip.
- Paths in the two scripts were generalised afterwards and not re-run.

## Open
- Build armv7 as well (Gen1, MPC OS 3.9) and release through the normal workflow.
- Vibe FX and Dub Station: old versions not yet tried on Gen2.
- 1.1.0 is released; catalog PRs open-mpc/mpc-vst-plugins #1536-#1538 await changes
  (real page screenshot, drop "for Gen1 and Gen2"; #1538 name decision by maintainers).
