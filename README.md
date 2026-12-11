# Mutable Vibe MPC

**A native Akai MPC instrument built on Mutable Instruments Rings + Plaits.**
Version **1.1.0**, built with Akai's [MPC Plugin SDK](https://github.com/inmusic-software/mpc-plugin-builder-sdk).

Mutable Vibe MPC brings the *Rings* resonator and the *Plaits* macro-oscillator into a single instrument
that runs **inside MPC OS**, with no bridge and no background app. It plays from pads, keys and the
sequencer, turns with the Q-Links, and saves with the project, with its own touchscreen pages.

## What's in it

- **20 engines** — 6 Rings modes (modal / sympathetic-string / string+reverb / FM / ...) and
  14 Plaits engines (virtual-analog, waveshaping, FM, granular, additive, wavetable, chords,
  speech, noise, particle and the percussion models). Engine names are prefixed `R:` (Rings)
  and `P:` (Plaits). The four macro knobs carry both names, Rings first and Plaits second: Structure/Harm,
  Bright/Timbre, Damping/Morph, Position/Color (Harmonics, Timbre, Morph, LPG Color on Plaits engines).
- **State-variable filter** — cutoff, resonance, dedicated filter envelope, 12/24 dB slope.
- **Effects** — drive, chorus, then reverb and tape delay (one Division selector: Free or a tempo-synced note value).
- **Full modulation** — amp env, filter env, 2 assignable envelopes, **4 LFOs** (free or
  tempo-synced, uni/bipolar, per-destination), 2 velocity-mod slots, mod-wheel and aftertouch,
  all through a mod matrix.
- **Polyphony**, octave shift, tempo sync, per-voice velocity.
- **6 touchscreen pages** — SYNTH / FILT/MOD / FX / ENV 3-4 / LFO 1-2 / LFO 3-4 — with a matching Q-Link
  map (each row of four controls is one Q-Link group).

86 parameters. Notes start on their exact sample, not at the start of the audio block.

## Status

Version 1.1 is the first release built with the official SDK, for both processor families
(`arm32` for MPC X, Live, Live II, One, Key and Force; `arm64` for MPC Live III, XL and later).
Earlier versions (0.9.x) were community ports for MPC OS 3.9.x and Gen1 only.

Changes in 1.1 compared with 0.9: the filter morph (which was switched off) and the unused ADSR
parameters of the two velocity slots are gone; the LPG Decay destination now actually modulates the
Plaits LPG; envelope times and the LFO rate use finer steps at the short end. Projects saved with 0.9 do
not load into 1.1, because the parameters were reorganised.

See `tested.json` for the devices each version has been verified on.

## Install

Needs **MPC OS 3.10.1 or later**, with **Preferences > Enhancements (Beta) > Enable Enhancements** and
**External Plugin Support** switched on.

1. Download the zip from the [latest release](../../releases/latest) and unzip it.
2. Copy the folder `nachtaktiv303 - VST - Mutable Vibe` into a folder named exactly `VST2 Plugins` at the
   root of a USB stick, SD card or the internal drive.
3. The instrument appears under **External Plugins** in the browser.

## Build

```sh
git clone --recursive https://github.com/nachtaktiv303/mpc-vst-mutable-vibe
cd mpc-vst-mutable-vibe
python3 vendor/mpc-plugin-builder-sdk/tools/build.py .
```

The build downloads the Zig cross compiler on first use and writes
`build/nachtaktiv303 - VST - Mutable Vibe/`. The 45 small `src/mi_*.cpp` files each compile one vendored
Mutable Instruments source file; the SDK build only picks up `.cpp` files directly in `src/`.

## Credits & licence

- **Rings** and **Plaits** DSP © 2012–2016 Émilie Gillet / Mutable Instruments — MIT.
  See [`src/VENDORED.md`](src/VENDORED.md) for exactly what is vendored and any local patches.
- Port, MPC integration and skin: **nachtaktiv303**.

Released under the MIT License — see [`LICENSE`](LICENSE). Unofficial, non-commercial; not
affiliated with Mutable Instruments.
