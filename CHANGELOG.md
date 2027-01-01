# Changelog

## 1.0.0-beta6 (beta)

The FM-1's buttons show the page on screen.

**Package:** `splfm-mini1-1.0.0-beta6.fwsc`, identity `FM-1_2577010000`, the same as 1.0.0-beta1.

- Buttons: the button for the page on screen lights (HOME on the Play view, GLO on GLO's pages, and the other page
  buttons on theirs); SAVE lights only while saving a preset and blinks twice when it's saved.

## 1.0.0-beta5 (beta)

Bolder knobs, sharper small text, a smooth intro.

**Package:** `splfm-mini1-1.0.0-beta5.fwsc`, identity `FM-1_2577010000`, the same as 1.0.0-beta1.

- Knobs: a thicker lit track around a shaded cap, with a white pointer at the value.
- Small text: labels and units are drawn from Barlow's bold weight, with the same spacing (nothing moves), cleaner
  edges and a step brighter.
- Intro: the waveform at start-up is one smooth line in a soft glow, with no steps on its bends, and a round head.

## 1.0.0-beta4 (beta)

Cleaner shapes on the screen.

**Package:** `splfm-mini1-1.0.0-beta4.fwsc`, identity `FM-1_2577010000`, the same as 1.0.0-beta1.

- Knobs: the rings have smooth edges, and the lit arc ends cleanly at the value, with a round white mark.
- Dots: the playhead dots, the other voices' dots and the FX pad's puck have smooth round edges.
- The grid, box borders, knob tracks and guide lines are a step brighter, so each page's layout shows on the panel.
- OSC: the layered wavetable frames behind the main wave sit on whole pixels of the FM-1's screen and are a little
  brighter.

## 1.0.0-beta3 (beta)

A crisper screen.

**Package:** `splfm-mini1-1.0.0-beta3.fwsc`, identity `FM-1_2577010000`, the same as 1.0.0-beta1.

- Text: the labels, values and names are drawn with solid strokes instead of grey edges, and words have a pixel
  more space between them. The same typeface and sizes, so every page keeps its layout.
- Curves: the ENV, MOD ENV, FM, LFO, filter, SUB, SPACE and OSC pictures and the Play scope are drawn as one smooth
  line about 1.7 pixels wide, with no stair steps and no glow around it. The scope no longer looks jagged on low notes.

## 1.0.0-beta2 (beta)

Fixes and screen mirroring for 1.0.0-beta1 testers.

**Package:** `splfm-mini1-1.0.0-beta2.fwsc`, identity `FM-1_2577010000`, the same as 1.0.0-beta1.

- SAVE: a press saves the settings again every time. In 1.0.0-beta1 about half of presses opened the save screen
  instead, as if SAVE had been held.
- Memory: the RAM is laid out as one budget (`ram_layout = "packed"`), which frees the slack of the old fixed regions
  for later features.
- Screen mirroring: a viewer on a computer, phone or tablet (FM-1 Big Screen, or fm1-base's web/mirror) can show the
  FM-1's screen large over USB, and play its panel. Nothing runs until a viewer asks. While one watches, the knobs and
  MIDI in can respond a little later on the moving pages; the sound, the sequencer and MIDI clock out keep time.

## 1.0.0-beta1 (beta)

The first public build of SPLFM-MINI1, for testers. Back up your FM-1 with M-Flasher before installing, and keep
M-VAVE's stock package so you can go back.

**Package:** `splfm-mini1-1.0.0-beta1.fwsc`, identity `FM-1_2577010000`. Betas and the final 1.0.0 share this
identity; the version on the screen and in the file name tells them apart.

### Sound

- Two-operator FM and 16 wavetables with warp (SYNC, BEND+, BEND−).
- Sub oscillator (sine or square, −1 or −2 octaves) and noise with color and key tracking.
- A per-voice multimode filter: LP 12, LP 24, BP, HP, NOTCH, with drive and key tracking.
- MONO, POLY 4 or ECO 8, with up to 7 unison copies (detune, spread); glide.
- Amp envelope and a MOD ENV; two LFOs with tempo sync; an 8-slot mod matrix.
- Drive, chorus, a BPM-synced ping-pong delay, a plate reverb, OTT and a limiter.

### Sounds

- 128 factory sounds in 8 banks: BASS, LEAD, PAD, KEYS/PLUCK, SEQ/ARP (each with its own pattern), FX/ATMOS,
  EXPERIMENTAL, and CLASSICS + INIT templates. Shown as `B1-03 ACID LINE`.
- 128 user slots (U1-01 to U8-16): hold SAVE to save a sound, with its pattern when it has one. Saving doesn't
  interrupt the sound.
- BANKS page (GLO three times): pick a bank with PRESET; PRESET then steps through it and wraps.

### Playing

- Arp (UP, DOWN, UP-DN, RAND; 1/4 to 1/32 with triplets; 1–4 octaves; gate) with latch.
- 16-step sequencer with step entry (REC), accents, length 1–16, scale lock and swing.
- MIDI clock in over USB, Bluetooth and TRS, and out over USB and Bluetooth. The keys light with the notes the arp and sequencer play.

### Screen and controls

- Play view with a live oscilloscope and spectrum, in five color palettes.
- SEL steps the modules (OSC → FM → ENV → LFO → FX); EDIT steps the open module's pages.
- The pages move with the sound while notes play: OSC's front wave follows the wavetable position as it plays (LFO
  and matrix included), rises and falls with the amp envelope and lights the nearest frame of the bank behind it,
  with a level meter and a tick for each note's place in the table; FM's curve follows the FM amount as it plays,
  with a sample-clock phase guide; ENV, MOD ENV and the LFOs have playheads, with a dot for each other note sounding in POLY.
- Live screens use coherent voice snapshots, actual effective warp/FM feedback and band-limited frames.
  Fast LFOs show modulation level rather than an aliased phase sweep on the 30 Hz LCD. The Lab receives versioned
  visual telemetry; the audio synthesis and preset formats are unchanged.

### The SPLNTR Lab link

- Over USB in Chrome, Edge or Opera, the Lab page and the FM-1 follow each other: sounds, knobs, patterns, the
  octave and notes, both ways. The Lab saves, loads and renames user banks and exports them as `.syx` files.

### Known limits

- Tested on an FM-1 with the Puya flash chip (`856014`). The newer chip (`B36014`) is supported by fm1-base but not
  yet tested with SPLFM-MINI1.
- This build is made locally; the signed GitHub release ("built from source") follows before the repository goes
  public.

Built on fm1-base (Charles Vestal) and felucca-bsp (Leo Kuroshita), MPL-2.0. Not affiliated with or endorsed by
M-VAVE. Installing custom firmware is at your own risk.
