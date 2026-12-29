# SPLFM-MINI1 (pre-alpha)

SPLFM-MINI1 is the FM wavetable synth from the SPLNTR Lab, as firmware for the M-VAVE FM-1. **This pre-alpha build plays
the SPLFM-MINI1 engine**, the same one as on the Lab page, with its ten factory presets, and the FM-1 edits it:
the Lab's five pages (OSC, FM, ENV, LFO, FX) on the knobs, and a Play view with a live oscilloscope. On the FM-1 it
also plays chords (POLY, 4 notes, or ECO, 8) and unison, with three templates to start from.

![The Play view: REESE GROWL large, a two-cycle oscilloscope in the Cyber palette and a spectrum strip under it](img/screen-play.png "The Play view")

---

## Contents

1. Install
2. The screen
3. Controls
4. Saving
5. MIDI and audio
6. The screen reader
7. Troubleshooting

---

## 1. Install

To try it first, open the emulator. It runs the same code in your browser, with sound, and you can play it with a
mouse, a touch screen or your computer keyboard.

To install it from the browser, use Chrome or Edge. Connect the FM-1 by USB, open the installer and press Install.
The browser asks once to allow MIDI, so allow it. Don't unplug the cable while it writes.

To install it from a terminal, run `python3 base/tools/fm1_install.py splfm-VERSION.fwsc` from this repository.

To go back to the stock firmware, use the installer's last section, which writes M-VAVE's own firmware back. You
can recover an FM-1 that doesn't start, too. For details, see felucca-bsp's `tools/fm1_rescue.sh`.

---

## 2. The screen

SPLFM starts with a short intro (3.6 s): a scope trace draws across, then settles into the line under the
SPLFM-MINI1 wordmark. The keys play over it, and any button or knob ends it. Then the **Play view** (above): the preset's name, the note you play, a live oscilloscope of the sound
(two cycles of the note, so it stands still) and a spectrum strip. It's the view for playing once the sound is set.

The **pages** are the Lab's five tabs. Each has the Lab's display on top, the four knobs K1 to K4 under it, and the
page's two switches on SELECT and ALGO.

**Moving around:** **SEL** steps through the five modules, OSC → FM → ENV → LFO → FX and round to OSC (from the Play
view, GLO, SEQ or BANKS it opens OSC). **EDIT** steps through the open module's own pages and wraps to its first: OSC →
VOICE → SUB, ENV → MOD ENV, LFO → LFO 2 → MATRIX, FX → FILTER → SPACE (FM has one page). **HOME** leaves for the Play
view. ENV, LFO and FX still open their pages directly too.

| Page | Button | Display | K1 – K4 | SELECT · ALGO |
| --- | --- | --- | --- | --- |
| OSC | EDIT, or SEL | The table's frames, the frame WT POS picks lit in front (warped as it sounds) | WT pos, semi, fine, level | Table · warp |
| FM | SEL from OSC | The modulator (dotted) bending the carrier | Ratio, amount, feedback, op env | Glide mode · glide time |
| ENV | ENV | The amp envelope's curve | Attack, decay, sustain, release | Retrigger · – |
| LFO | LFO | The LFO's waveform, a dot moving at its rate, and its note value when synced | Rate, amount, sync, BPM | Destination · shape |
| LFO 2 | LFO twice | LFO 2's waveform and where it is (the latest note's, in RETRIG), its note value when synced, and its route | Rate, sync, shape, mode | Target · amount |
| FX | FX | The X/Y pad (drive across, delay mix up) and the filter's curve | Cutoff, res, drive (X), delay mix (Y) | Delay time · feedback |
| VOICE | EDIT on OSC | The voices, lit with their notes while they sound, and the unison copies across the stereo field | Unison, detune, spread, warp amount | Mode (MONO, POLY 4, ECO 8) · octave |
| SUB | EDIT on VOICE | The sub's wave under the note's, and the noise, brighter or darker with its color | Sub level, noise level, noise color, key tracking | Sub octave (−1, −2) · sub wave (sine, square) |
| MOD ENV | ENV twice | The MOD ENV's curve (upside down for a negative amount) and where it goes | Attack, decay, sustain, release | Target · amount |
| MATRIX | LFO three times | The 8 slots: source > target, and each amount as a bar from the middle; the slot on the knobs is framed | The slot's source, target, amount · – | Slot · – |
| SPACE | FX three times | The reverb's tail to scale (its height the mix, its length the size, the chorus's sway on it), OTT's three bands' gains live, and the delay's note value when synced | Chorus, reverb, size, OTT | Delay sync · chorus rate |
| GLOBAL | GLO | The tempo (a MIDI clock's, when it follows one), whose clock it is, and a bar of 16ths as the swing places them | Tempo, swing, MIDI channel, clock | Scale · root |
| ARP | GLO twice | The arp's order over a chord, step by step, each as long as its gate; its state | Rate, octaves, gate, swing | Mode · – |
| SEQ | SEQ | The pattern's 16 steps by pitch (accents bright, rests as dashes), the playhead, the step on the knobs; its state | Step, note, accent, length | – |
| FILTER | FX twice | The filter's response, its cutoff marked, and dotted lines where key tracking moves it an octave either way | Cutoff, res, filter drive, key tracking | Type (LP 12, LP 24, BP, HP, NOTCH) · – |

![The OSC page: the wavetable display, WT POS 70 % lit on K1, octave and retrigger on the switches](img/screen-osc.png "The OSC page")

![The FX page: the X/Y pad's puck at drive 60 % and delay mix 5 %, the filter's curve beside it](img/screen-fx.png "The FX page")

**Voices.** MODE on the VOICE page picks how notes play:
- **MONO**, as on the Lab page: one note at a time, the last key pressed, gliding back to the one still held.
- **POLY 4**: chords of up to 4 notes. A fifth note takes over the oldest.
- **ECO 8**: chords of up to 8 notes, with no unison, for pads and keys.

**Unison** plays up to 7 copies of each note, **detuned** up to 50 cents apart and **spread** from left to right.
In POLY a note has 4 copies at most, so a full chord stays within the FM-1's CPU; the knob shows "7 >4" when it is
past that. The library's INIT templates in bank 8 (Init Poly, Init Unison, Init Eco and the rest) are starting
points for these voice modes.

![The VOICE page: four notes of POLY 4, each lit, and four unison copies spread wide](img/screen-voice.png "The VOICE page")

**Wavetables and warp.** TABLE (SELECT on the OSC page) picks one of 16 wavetables; WT POS moves through its 32
frames:
- **Classic:** BASIC (sine to triangle to saw, the Lab's), PWM, ORGAN, HOLLOW;
- **Vocal:** VOWEL (A E I O U), CHOIR;
- **Modern:** HARMONIC, GROWL, METAL, DIGITAL, COMB, FM SWEEP;
- **Textural:** NOISE BAND, GLASS, SUB, CLANG.

A new table takes a moment to make, so the sound dips briefly (a few hundredths of a second) when you change it.
**WARP** (ALGO on OSC) bends how the oscillator reads its table:
- **SYNC** restarts it up to 8 times a cycle, for hard-sync sweeps.
- **BEND+** and **BEND−** stretch the start or the end of the cycle.

The warp's amount is K4 on the VOICE page.

**Sub and noise.** The SUB page adds weight and air under each note:
- **SUB** plays a sine or a square one or two octaves down, in the middle of the stereo field.
- **NOISE** adds noise that follows the note's envelope. **COLOR** takes it from white (bright) to dark, and **KEY TRK** lets that darkness follow the note: higher notes get brighter noise.
- Both are off in every preset, so the Lab's ten sound as on the website.

![The SUB page: a sine sub an octave down under the note, and dark noise](img/screen-sub.png "The SUB page")

**Filter.** Each note has its own filter, so chords and unison stay clear. The FILTER page (FX twice) sets it:
- **TYPE** (SELECT): **LP 12** (the Lab's, gentle), **LP 24** (steeper, darker), **BP** (only a band around the cutoff), **HP** (takes the lows away) and **NOTCH** (takes a band out).
- **CUTOFF** and **RES** are the same as on the FX page.
- **DRIVE** saturates the sound going into the filter, per note. It is not the FX page's drive, which comes after.
- **KEY TRK** lets the cutoff follow the note: at 100 % it moves an octave for each octave you play, so high notes are as bright as low ones.
- In every preset the type is LP 12, with no filter drive or key tracking, so the Lab's ten sound as on the website.

![The FILTER page: LP 24 with 65 % resonance and key tracking at 60 %](img/screen-filter.png "The FILTER page")

**Modulation.** Two sources move other sounds' settings while you play, each note on its own:
- **MOD ENV** (ENV twice) is a second ADSR. It starts with each note and lets go when the note does. **TO** (SELECT) picks what it moves, and **AMT** (ALGO) how far and which way, −100 % to +100 %. At 0 it is off. A pluck: attack 1 ms, decay 200 ms, sustain 0, TO CUTOFF, AMT +60 %.
- **LFO 2** (LFO twice) is a second LFO with its own route: **TO** (SELECT) and **AMT** (ALGO), as the MOD ENV's. K1 **RATE**, K2 **SYNC**, K3 **SHAPE** (sine, triangle, square, S&H) and K4 **MODE**:
  - **RETRIG** (the default) gives each note its own LFO 2, starting from the top at its note-on, so every note's wobble begins the same way.
  - **FREE** runs one LFO 2 for all the notes, which keeps running between notes.
- **MATRIX** (LFO three times) has 8 slots. SELECT picks the slot; K1 is its **SOURCE** (OFF, MOD ENV, LFO 1 or LFO 2), K2 its **TARGET** and K3 its **AMOUNT**. The LFOs here are at full depth: LFO 1's own AMOUNT is only for its own destination.

**Space: chorus, reverb, OTT and the synced delay.** FX three times opens SPACE. The effects run in a fixed order: drive, **chorus**, the delay, **reverb**, **OTT**, then the FM-1's safety limiter.
- **CHORUS** (K1) widens the sound with two slowly moving copies, one per side; **RATE** (ALGO) sets how fast they move.
- **REVERB** (K2) is a plate: its level, with **SIZE** (K3) from a short room (about 1 s) to a long hall (about 8 s). The display draws the tail to scale.
- **OTT** (K4) is a three-band compressor that brings quiet detail up and pushes loud parts down, for a dense, bright sound. Its three bars show each band's gain as you play: up (cyan) or down (grey).
- **SYNC** (SELECT) times the delay to the BPM: OFF uses the FX page's TIME, or pick a note value from 1/32 to 4 bars. The delay holds half a second, so a value longer than that at the tempo is halved until it fits (1/2 at 120 BPM plays as 1/4): it stays on the beat. While synced, the FX page's TIME shows SYNC.
- All four are off in every preset, so the Lab's ten sound as on the website.

![The SPACE page: chorus 40 %, reverb 45 % at size 70 %, OTT 50 %, the delay at 1/4T](img/screen-space.png "The SPACE page")

**Global settings.** GLO opens **GLOBAL**: K1 **TEMPO** (40 to 240 BPM), K2 **SWING** (0 to 50 %, as the Lab's: each 8th's off-beat 16th pushed back), K3 **MIDI CH** (OMNI, or 1 to 16: the channel the FM-1 listens on and sends its keys on). The footer shows where the CPU goes (VC, FX, LM), the heaviest block lately (PK) and the dropouts (XR).
- **SCALE** (SELECT: MIN, PENT, MAJ, DOR, PHR, or CHROM, the default: no lock) and **ROOT** (ALGO: C to B) lock the keys to a scale: a key outside it plays the nearest note below that is in it.
- These, the arp's settings and the sequencer's pattern are **global**: choosing a preset does not change them, and SAVE keeps them with the other settings.
- The tempo is the one the synced LFOs and the delay follow; LFO 1's BPM knob is the same setting.

**Arp.** The **ARP** button switches it: **ON** plays the keys you hold (and the notes MIDI sends) in turn, on the tempo; **LATCH** keeps playing the chord after you let go, until you play a new one; a third press is **OFF**. The footer shows ARP or LATCH while it runs.
- GLO twice opens the **ARP** page: K1 **RATE** (1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32), K2 **OCT** (1 to 4 octaves), K3 **GATE** (how long each note sounds, 5 to 100 % of a step), K4 **SWING**; **MODE** on SELECT: UP, DOWN, UP-DN or RAND.
- The first note plays as soon as you press a key. With every key up (ON) it stops.

**Sequencer.** **PLAY** starts the pattern from step 1 and stops it, on any page. It plays 16ths on the tempo with the swing; each step is a note (an accented one louder) or a rest. With the arp running too, both play on the same clock. The first pattern is the Lab's starter groove.
- **SEQ** opens its page: K1 **STEP** (the step on the knobs), K2 **NOTE** (turned below the lowest, a rest; from a rest, the note before it), K3 **ACCENT**, K4 **LENGTH** (1 to 16 steps).
- **Step entry:** on the SEQ page, press **REC**. Each key you press fills the next step and moves on (it sounds too); press it hard to accent the step. **SEL**, or **OCT−** and **OCT+** together, puts a rest. Press REC again to finish. It starts at step 1 and wraps at the length; steps you don't reach keep their notes.
- Steps hold any note. With a scale on (GLOBAL), the keys fill steps with its notes.
- The pattern and its length are kept with SAVE. The footer shows SEQ while it plays, and REC during step entry.
- The keys light up for the notes the arp and the sequencer play (those in the keys' range at the current octave), so you can see the pattern as it runs.

![The GLOBAL page: 120 BPM, swing 10 %](img/screen-global.png "The GLOBAL page")

![The ARP page: UP-DN over 2 octaves at 1/16](img/screen-arp.png "The ARP page")

![The SEQ page: the starter groove playing](img/screen-seq.png "The SEQ page")

![The SEQ page in step entry: step 1 filled, step 2 next](img/screen-seq-rec.png "Step entry")

**Glide.** The FM page's switches set it: **GLIDE** (SELECT) and **TIME** (ALGO, 5 ms to 2 s). A gliding note starts at the pitch of the last note played and slides to its own.
- **OFF** (every preset's): no glide.
- **ALWAYS**: every note glides.
- **LEGATO**: only notes played while another key is still held glide, so you choose by how you play. Detached notes start on their own pitch.
- It works in every voice mode. In POLY and ECO each new note glides from the last note played, while the notes already sounding stay where they are.
- Most of the way there takes the glide time; a glide cut short by the next note goes on from where it got to.

**Tempo sync.** Both LFOs can follow a tempo. **SYNC** (LFO 1's K3, LFO 2's K2) picks a note value from 1/32 to 4 bars, with dotted (D) and triplet (T) values; at OFF the RATE knob sets the speed, and while synced RATE shows SYNC. The tempo is the patch's **BPM** (LFO 1's K4, 40 to 240, saved with the sound). From F4 an incoming MIDI clock will set it. The LFOs keep their own phase: they run at the tempo, not yet in step with a sequencer's beat.

![The LFO 2 page: a triangle at 1/8D, RETRIG, to warp at +60 %](img/screen-lfo2.png "The LFO 2 page")

- **Targets:** PITCH (±24 semitones at full), WT POS, FM AMT, FM FB, CUTOFF (±7 octaves), RES, LEVEL (down to silence, or up to double), WARP (when a warp is on), SUB and NOISE.
- Several routes to one target add up. The settings move once every 2.9 ms (the LFO's rate of change too), smoothly enough for sweeps and plucks.
- In every preset all routes are off, so the Lab's ten sound as on the website.

![The MOD ENV page: a fast pluck to the cutoff, +70 %](img/screen-menv.png "The MOD ENV page")

![The MATRIX page: slot 3, the LFO to warp at +50 %](img/screen-matrix.png "The MATRIX page")

Turning a knob lights it and shows its value top right for a moment. The footer shows the preset, the volume and
CPU, the share of its time the sound takes.

---

## 3. Controls

| Control | What it does |
| --- | --- |
| Keys | Play SPLFM, louder the harder they land. Each key also sends its note with its velocity over USB and Bluetooth, on channel 1. Press a held key harder to send aftertouch. In MONO one note sounds at a time (the last key pressed); POLY and ECO play chords (see Voices). |
| GLO | GLOBAL, then ARP, then BANKS, then the Play view. |
| ARP | The arp: OFF, ON (lit), LATCH (half-lit). |
| SEQ | The SEQ page (again: the Play view). |
| PLAY | Starts and stops the sequencer, on any page. Lit green while it plays (red during step entry). |
| SEL | The next module: OSC → FM → ENV → LFO → FX → OSC (from a page that isn't a module's, OSC). |
| EDIT | The open module's next page, wrapping: OSC → VOICE → SUB, ENV → MOD ENV, LFO → LFO 2 → MATRIX, FX → FILTER → SPACE (from a page that isn't a module's, OSC). |
| ENV · LFO · FX | Open the ENV, LFO and FX pages. Again: ENV goes ENV, MOD ENV; LFO goes LFO, LFO 2, MATRIX; FX goes FX, FILTER, SPACE; then the Play view. |
| HOME | The Play view, and from it back to the last page. |
| K1 – K4 | The page's four knobs. On the Play view they're the last page's, and the value shows by the note. |
| SELECT · ALGO | The page's two switches. On the Play view, SELECT shows the scope and bars, the scope, or the bars, and ALGO picks the displays' colors (below). |
| PRESET | Steps through the 16 sounds of the bank you're in, on any page, and wraps round (in a user bank, only its filled slots). The header shows the sound's tag, `B1-03` for the factory library, `U1-03` for your own. To change bank, open BANKS (GLO three times) and turn PRESET there. A fresh FM-1 starts on B1-01 SUB BASS. |
| OCT− · OCT+ | Set the keys' octave, from −2 to +2. Each preset has its own octave too. |
| MASTER | Sets the volume. |
| SAVE | Press: saves the settings (the octave, the preset, the colors, whether Bluetooth is on or off, the global settings and the pattern); lit while there's something to save. Hold: saves the sound as a patch in one of the 128 user slots (see Saving). |
| REC | On the SEQ page, step entry on and off (see Sequencer); lit during step entry. Elsewhere, press it to find and connect a Bluetooth MIDI device. Hold it for a second, on any page, to switch Bluetooth off or on. For details, see MIDI and audio. |

**Colors.** The displays take one of the Lab's five palettes: Cyber, Acid, Sunset, Ultraviolet and Toxic. Turn ALGO
on the Play view to pick one; it tints the scope, the bars and every page's display, and SAVE keeps it.

![The Play view in Sunset](img/screen-play-sunset.png "The Sunset palette")

---

## 4. Saving

Press SAVE to keep the settings: the octave, the preset in use, the colors, whether Bluetooth is on, the global
settings and the pattern. They come back the next time the FM-1 starts. SAVE stays lit while there are changes to
save.

**Your own patches.** The FM-1 has 128 user slots, U1-01 to U8-16 (8 banks of 16), for sounds you've made:
1. Edit a preset until it sounds the way you want.
2. **Hold SAVE** for about half a second. The save screen opens at the patch's own slot (when it's already one of
   yours) or the first empty one. The header shows the slot and what's in it now.
3. Turn **PRESET** to pick any of the 128 slots.
4. Press **SAVE** to save it there. Any other button cancels, and nothing is saved.

A saved patch keeps the name of the sound it came from. When another slot already has that name, it gets the next
number ("REESE GROWL 2"); saving over its own slot keeps its name. Saving takes a moment, and the sound keeps
playing while it does. The global settings (tempo, swing, the arp, the MIDI channel and the clock, the scale) aren't part of a patch:
they stay as they are when you change patches.

Pick a user bank (U1 to U8) on the BANKS page; PRESET then steps through its filled slots, and the header shows
USER U1-03 for one of yours. Your banks are also files for the companion page (bank1 to bank8), to back them up or copy them to another
FM-1.

![The save screen](img/screen-save.png "The save screen")

---

## 5. MIDI and audio

MIDI comes in over USB, Bluetooth and the TRS jack. A note on any channel plays SPLFM, and a note off releases it.
Pitch bend bends it up to 2 semitones either way, and All Notes Off (CC 123) or All Sound Off (CC 120) releases it. The keys send notes with their velocity, and poly aftertouch, out over USB and Bluetooth.

Over Bluetooth, SPLFM shows up as "FM-1". On a Mac, open Audio MIDI Setup, choose Window > Show MIDI Studio,
click the Bluetooth button, then click Connect next to FM-1. On an iPad or iPhone, connect from a music app's
Bluetooth MIDI settings.

To switch Bluetooth off, hold REC for a second. The screen says BLUETOOTH OFF, and the FM-1 stops advertising and
drops any connection. Hold REC again to switch it back on. To keep your choice for the next time the FM-1 starts,
press SAVE.

To connect SPLFM to a Bluetooth MIDI device, such as a keyboard or a controller, first put the device in its
pairing or advertising mode. Then press REC, and the screen says BLE SCANNING. Turn ALGORITHM to pick the device
by its name, and press REC again to connect. DEV in the header lights while it's connected, and the bottom line
shows the last message it sent. To disconnect, press REC once more.

**MIDI clock.** CLOCK, K4 on the GLOBAL page, sets whose tempo the arp and the sequencer follow:
- **IN** (the default): a MIDI clock coming in, from a DAW or another instrument, over USB, Bluetooth or the TRS jack. The arp, the sequencer, the synced LFOs and the delay follow its tempo, and the GLOBAL page shows it to a tenth of a BPM with MIDI CLOCK IN. Start and Continue start the pattern from step 1, and Stop stops it. With no clock for a quarter of a second, the FM-1 goes back to its own tempo.
- **OUT**: the FM-1 sends MIDI clock at its tempo, all the time, over USB and Bluetooth. PLAY sends Start before the pattern's first step, and Stop when it stops. In your DAW, set the FM-1's port as the clock source.
- **INT**: its own tempo; no clock is sent, and an incoming one is ignored.

The keys sense how hard you play them, with no change to the FM-1. The 20 lowest keys
(F3 to C5) give velocity and pressure. The top seven give velocity only.

Over the USB cable, the FM-1 is also a sound card. Your computer can record what it plays from an input named
"SPLFM FM-1". It can also play through the FM-1: choose "SPLFM FM-1" as the output, and you'll hear it from
the FM-1's speaker and headphones, mixed with the FM-1's own sound, at MASTER's volume.

---

## 6. The screen reader

SPLFM tells a screen reader what's on its screen, through the
[FM-1 Screen Reader](https://charlesvestal.github.io/fm1-reader/). When the reader starts listening, it hears the
name and the settings, and then each change as it happens. The emulator does the same, with your own screen
reader or with its built-in voice.

---

## 7. Troubleshooting

If you hear no sound, turn MASTER up, and check LEVEL on the OSC page. Some presets start slowly (Air Pad, Shimmer): hold the key.

If the installer doesn't find the FM-1, use Chrome or Edge, and allow MIDI when the browser asks. Close any other
programs that use the FM-1's MIDI port.

If the FM-1 doesn't start after an install, it starts in SAFE MODE after two failed starts. There's no sound, but
USB works, so the web installer can reach it. Install again, or put the stock firmware back from the same page.
Press PLAY to try starting the firmware again. If even safe mode fails twice, the FM-1 drops into the chip's own
update mode.

To put the FM-1 in update mode, hold REC while you switch it on. If you installed m-bootloader with the web
installer, the installer can reach the FM-1 from there, and holding PLAY instead opens m-bootloader's recovery
menu. Without m-bootloader, REC starts the chip's own update mode, which only the rescue can reach. For details,
see felucca-bsp's `tools/fm1_rescue.sh`.
