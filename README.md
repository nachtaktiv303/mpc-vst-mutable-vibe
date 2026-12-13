# Mutable Vibe

**A native Akai MPC OS instrument built on Mutable Instruments Rings + Plaits.**
Version **1.2** (Gen1 and Gen2).

Mutable Vibe brings the *Rings* resonator and the *Plaits* macro-oscillator into a
single VST2 instrument that runs **inside MPC OS** — no bridge, no background app. It plays
from pads, keys and the sequencer, turns with the Q-Links, and saves with the project, with
its own native MPC touchscreen pages.

> Built with the [mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins) porting kit.

![Overview](screenshots/mutable-vibe_p1.png)
![Envelopes](screenshots/mutable-vibe_p2.png)
![LFOs](screenshots/mutable-vibe_p3.png)
![Effects](screenshots/mutable-vibe_p4.png)
![Modulation](screenshots/mutable-vibe_p5.png)

## What's in it

- **20 engines** — 6 Rings modes (modal / sympathetic-string / string+reverb / FM / ...) and
  14 Plaits engines (virtual-analog, waveshaping, FM, granular, additive, wavetable, chords,
  speech, noise, particle and the percussion models). Engine names are prefixed `R:` (Rings)
  and `P:` (Plaits); the four main macro knobs relabel per engine to match the originals.
- **State-variable filter** — cutoff, resonance, dedicated filter envelope, 12/24 dB slope.
- **Effects** — reverb, tape delay (free or tempo-synced), chorus, drive.
- **Full modulation** — amp env, filter env, 2 assignable envelopes, **4 LFOs** (free or
  tempo-synced, uni/bipolar, per-destination), 2 velocity-mod slots, mod-wheel and aftertouch,
  all through a mod matrix.
- **Polyphony**, octave shift, tempo sync, per-voice velocity.
- **5 touchscreen pages** in the Mutable Instruments style — OVERVIEW / ENVELOPES / LFOS /
  EFFECTS / MOD — with a matching Q-Link map.

95 skinned parameters across the five pages.

## Status

Two builds ship in every release: `*-mpc-armv7.zip` for **Gen1** (MPC One, Live, X, Key 61, Force) and
`*-mpc-aarch64.zip` for **Gen2** (Live III and kin, MPC OS 3.10.1 and later).

Tested on the MPC One (Gen1, MPC OS 3.9) and on the MPC Live III (Gen2, MPC OS 3.10.1). Other devices of
the same generation run the same `MPC` program and are *expected* to behave the same — reports welcome.

Since 0.9: drive and chorus now sit before the reverb and delay sends, LPG Decay can be a modulation
target, MIDI timing is sample-accurate, POLYPHONY is only shown for the Rings models and LPG DECAY only
for the Plaits models, and the Q-Links follow the screen rows.

## Build & install

This port builds with the [mpc-vst-plugins](https://github.com/open-mpc/mpc-vst-plugins) kit. Check
the kit out next to this repo as a sibling named `mpc-vst`, then from this repo's root:

```sh
# offline x86 host test (ASan) — always run first
../mpc-vst/tools/test_port.sh vst/vst.json

# build the ARM .so + skin for the device (needs Docker)
vst/build.sh
```

`vst/build.sh` finds the kit at `../../mpc-vst` (override with `MPC_VST=...`). Then follow the kit's
`docs/RELEASING.md` to package the release zip + installer. The compiled `.so` is device-specific and
is **not** checked in.

### Devices with a read-only `/sdcard` or an exfat (noexec) SD card

Some modded units (certain Hakai / MockbaMod MPC One setups) mount `/sdcard` read-only and only read
plugin skins from the exfat SD card (`/media/MPCONE/Synths`, mounted `noexec`) and the firmware. On
those the portable installer can't place an executable `.so` where MPC would load it, so install by
hand with a **split layout** instead:

1. Copy `portable/nachtaktiv303 - VST - Mutable Vibe MPC/Plugin Skins/` (and `version.xml`) to the SD
   `Synths` folder, e.g. `/media/MPCONE/Synths/nachtaktiv303 - VST - Mutable Vibe MPC/`.
2. Copy `mutable_vibe_mpc.so` to an **executable** path such as `/data/vst/`.
3. Add this line inside `<VALUE name="pluginList-arm"><KNOWNPLUGINS>` in `MPC.settings` (MPC stopped),
   with `file=` pointing at the executable `.so`:
   `<PLUGIN name="Mutable Vibe MPC" descriptiveName="Mutable Vibe MPC" format="VST" category="Synth" manufacturer="nachtaktiv303" version="1.0" file="/data/vst/mutable_vibe_mpc.so" uid="4d745662" isInstrument="1" numInputs="0" numOutputs="2" isShell="0"/>`
4. Restart MPC. (A different SD card doesn't change this — exfat is always `noexec`; it's the device's
   storage layout, not the card.)

## Credits & licence

- **Rings** and **Plaits** DSP © 2012–2016 Émilie Gillet / Mutable Instruments — MIT.
  See [`src/VENDORED.md`](src/VENDORED.md) for exactly what is vendored and any local patches.
- Port, MPC integration and skin: **nachtaktiv303**.

Released under the MIT License — see [`LICENSE`](LICENSE). Unofficial, non-commercial; not
affiliated with Mutable Instruments.
