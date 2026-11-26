# Mixxx with a projectM visualizer

This custom build of Mixxx 2.5 has a built-in music visualizer based on
[projectM](https://github.com/projectM-visualizer/projectm) (the open-source MilkDrop). It plays
MilkDrop presets, can build its own presets from the album art of the loaded tracks, and can be
steered from any DJ controller: some parts with no mapping at all, others by mapping buttons and
knobs to the `[Visualizer]` controls.

Contents:

1. [What is in this build](#1-what-is-in-this-build)
2. [Building and running it](#2-building-and-running-it)
3. [Using the visualizer](#3-using-the-visualizer)
4. [Controlling it from a controller](#4-controlling-it-from-a-controller)
5. [Not every controller can do everything](#5-not-every-controller-can-do-everything)
6. [Pioneer DDJ-T1 setup](#6-pioneer-ddj-t1-setup)
7. [Album art presets](#7-album-art-presets)

---

## 1. What is in this build

| File(s) | What it is for |
|---|---|
| `src/visualizer/visualizermanager.*` | The heart of it: turns the visualizer on and off, picks presets, owns the `[Visualizer]` controls, watches the mixer (EQs, filters, effects, faders, tempo) and the loaded tracks. |
| `src/visualizer/visualizerrenderer.*` | Runs projectM off screen, on its own thread, and draws the mixer-driven picture effects (zoom, swirl, kaleidoscope, colour...) on top. One picture is shared by every place it is shown. |
| `src/visualizer/visualizeroutput.*` | The video output: a native window covering one screen with only the picture. The render thread owns and draws it, so it does not depend on Mixxx's main thread (Windows; other systems have no video output yet). |
| `src/visualizer/visualizeraudiotap.*` | Copies the main mix out of the audio engine for projectM to listen to (hooked into `src/engine/enginemixer.cpp`). |
| `src/visualizer/visualizersettings.*`, `visualizerknobs.h`, `visualizerlook.h` | The preferences (stored in `mixxx.cfg` under `[Visualizer]`), the list of mixer controls that can drive the picture and what they can drive. |
| `src/visualizer/visualizerwindow.*`, `visualizertexturedrawer.*`, `src/widget/wvisualizer.*` | The visualizer's own window and the panels in the skin. |
| `src/visualizer/albumartpreset.*` | Builds MilkDrop presets around album covers (shared with the DualAmp Android app; keep both copies identical). |
| `src/visualizer/visualizerglew.*` | Loads the OpenGL functions projectM needs. |
| `src/preferences/dialog/dlgprefvisualizer.*` | **Preferences > Visualizer**. |
| `src/controllers/controlpickermenu.cpp` | Adds a **Visualizer** section to the controller Learning Wizard, so any controller can be mapped to it without editing files. |
| `res/skins/LateNight/*`, `src/skin/legacy/*`, `src/waveform/renderers/allshader/waveformrenderbackground.*` | The VISUALIZER button in the LateNight skin's top bar, the panels, and the picture behind the waveforms. |
| `res/controllers/Pioneer_DDJ-T1.midi.xml`, `Pioneer_DDJ-T1.js` | Mapping for the Pioneer DDJ-T1 (buttons, knobs, faders, jogs). See [section 6](#6-pioneer-ddj-t1-setup). |
| `src/mixer/deck.*` | Two deck controls a controller's MIDI and HID mappings can share, since they run as separate scripts: `pad_mode` (0 = hot cues, 1 = move panel, 2 = beat loop, 3 = roll, 4 = Pad FX, 5 = sampler) `move_mode` (0 = beat jump, 1 = loop, 2 = loop in, 3 = loop out) and `pad_page` (the mode's position in the mapping's own order, for the lights). The DDJ-T1 uses them for its pads and their lights. |
| `src/visualizer/visualizerevents.h`, `src/controllers/controller.cpp`, `src/controllers/midi/midicontroller.cpp` | The events the visualizer can react to (filter or effect on, hot cue, loop, play, sync, any controller message) and the counter controllers feed. |
| `src/effects/effectslot.*` | `load_builtin` on every effect slot: loads a built-in effect by number (1 Tremolo, 2 Echo, 3 Flanger, 4 Phaser, 5 Bitcrusher, 6 Reverb, 7 Filter, 8 White noise), so a mapping can pick an effect by name. Used for the DDJ-T1's Pad FX. |
| `src/effects/backends/builtin/tremoloeffect.cpp` | Tremolo goes up to 16 per beat (1/16 beat), for the TRANS pad FX. |
| `src/analyzer/plugins/tempocorrection.h`, `analyzerqueenmarybeats.cpp` | BPM analysis: the beat tracker leans towards 120 BPM and read music at about 170 BPM as 113 (two thirds). The tracked tempo is now checked against the onsets themselves; if 1.5 x the tempo fits at least as well, the track is tracked again at that tempo. In the same way, a tempo is doubled when the half beats repeat about as well as the beats. The result always lies in the **BPM range** set in Preferences > Beat Detection (70 to 180 by default, the analysis range of RBXPORT and Rekordbox): a tempo outside it is halved or doubled into it, so a track faster than the upper limit shows half its tempo (186 reads 93, as in RBXPORT); raise the limit for very fast music. "Analysis mode" on the same page is Mixxx's constant-tempo setting under its usual name: Electronic music (one tempo, straight grid) or Varying tempo. Changing the range analyses tracks again when they are next loaded or analysed. Tracks analysed before the correction are analysed once more by themselves, whatever the "re-analyze" preferences say: when they are loaded on a deck, or all at once in the library's **Analyze** view (All > Select All > Analyze). Lock the BPM of a track (the padlock in the BPM column) to keep its grid as it is. Grids imported from Rekordbox and BPM-locked tracks are never touched (`src/analyzer/analyzerbeats.cpp`). `C:\mixxx-dev\tools\bpm-test` runs the same analysis on audio files from the command line. |
| `src/waveform/renderers/waveformsignalcolors.*`, `allshader/waveformrendererfiltered.cpp`, the overview drawing | Preferences > Waveforms > "3-band colours like RBXPORT and CDJs": the Filtered waveform and overview look like RBXPORT: bass in blue, mids in orange and highs in white, mids and highs a little shorter in front of the bass. The scrolling waveform is the same above and below the line, scaled to each track so its loud parts fill the lane (it no longer shrinks with the deck gain or ReplayGain), drawn fuller and smoothed into rounded shapes. The beat grid gets white marks at the top and bottom edge on every beat and red ones on the first beat of each bar (bars count in fours from the grid's first beat). The deck overview is drawn one-sided from the bottom; turn on "Normalize waveform overview" (Preferences > Waveforms) so it fills its strip. Needs the waveform type and the overview type set to Filtered, and a restart. |
| `src/library/related/*`, `res/images/library/ic_library_related.svg` | **Related Tracks** in the library sidebar: the tracks that mix best with what is playing, by tempo and key (see below). |
| `res/controllers/Pioneer-DDJ-T1-HID-Lights.hid.xml`, `Pioneer-DDJ-T1-HID-Lights.js` | Drives the DDJ-T1's lights, which only listen on its HID interface. |
| `tools/DDJ-T1-LightTest.ps1` | Stand-alone test for the DDJ-T1 lights (no Mixxx needed). |

It needs **libprojectM 4.1.8 with small patches** (in the projectM checkout next to Mixxx,
branch `mixxx-dualamp-patches`): rendering into a framebuffer chosen by Mixxx, 16 fine
frequency bands for the album art presets, and four "host values" (`projectm_set_host_values`,
the `_hv0` shader uniform) that Mixxx sets every frame for the smooth cover blend. It also needs
GLEW.

**Two versions.** This branch (`visualizer-2.6`, in `C:\mixxx-dev\mixxx-2.6`) is the same custom
build on **Mixxx 2.6**, which adds **stems**: NI-format `.stem.mp4` files load with their four stems
(drums, bass, melody, vocals), each with its own volume and mute. Mixxx 2.6 is not released yet
(beta, the `2.6` branch), so expect the odd rough edge. The Mixxx 2.5.6 version stays in
`C:\mixxx-dev\mixxx` (branch `visualizer-album-art`).

### Related Tracks

**Related Tracks** in the library sidebar lists the tracks that should mix well with what is
playing, best first, with a **Match %** column:

- **Related Tracks** itself and **All playing decks** use every playing deck together, so a track
  has to suit all of them (the weakest fit counts as much as the average). While nothing plays,
  every loaded deck is used.
- **Deck 1**, **Deck 2** ... (expand the item) use that deck alone, playing or not.
- **Tempo** is the deck's current tempo, with the pitch fader: 100 % at the same BPM, nothing at
  8 % apart. Half and double tempo (87 against 174) count, a little lower.
- **Key** is the deck's current key, on the Camelot / Open Key wheel: same key best, then one step
  around the wheel or the relative major / minor, then one step and the other mode, then two steps
  or a semitone up ("energy boost"). Tempo counts a little more than key (55 / 45).
- Tracks on the decks are left out, and so are tracks below 40 %; at most 300 are listed. Tracks
  without a BPM or key count as half a match on that part.
- The list follows the decks while it is open: a track loaded or ejected, a deck started or
  stopped, the key changed, or the tempo moved by more than 1 %. Load, preview, add to Auto DJ,
  crates and playlists work as in any track list.
- Tracks Mixxx shows as missing (moved files) are not suggested: relocate or rescan them first.

## 2. Building and running it

On the development PC everything sits in `C:\mixxx-dev`:

| | |
|---|---|
| `build-projectm.bat` | Builds the patched projectM into `deps\projectm-install` (only needed when projectM changes). |
| `build-2.6.bat` | Builds this Mixxx 2.6 version, with FFmpeg and stems (`build-2.6.bat reconfigure` to start the configuration over). Its build dependencies are in `deps\buildenv-2.6`. The projectM and GLEW DLLs are copied next to `mixxx.exe`. |
| `Mixxx-Visualizer-2.6.bat` | **Starts the 2.6 build.** It uses its own copy of your Mixxx settings and library (`settings-2.6`, made on its first start from your normal ones), because Mixxx 2.6 upgrades them and 2.5 could no longer read them. Close any other Mixxx first (same controller). |
| `build.bat`, `Mixxx-Visualizer.bat` | The same for the Mixxx 2.5.6 version (`C:\mixxx-dev\mixxx`), with your normal Mixxx settings. |
| `deps\presets` | The bundled preset packs (`cream-of-the-crop`) and their textures. |

The built program is `mixxx-2.6\build\x64-portable\mixxx.exe` (2.5.6: `mixxx\build\x64-portable\mixxx.exe`).

## 3. Using the visualizer

- **VISUALIZER** in the skin's top bar turns it on. Right-click it to switch views: its own window,
  above the waveforms, below the waveforms, behind the waveforms (as their live background) or
  above the library.
- **Preferences > Visualizer** has everything else: the default view, preset folders, timing,
  reactivity, quality, album art, what each mixer control does to the picture, and what makes it
  change preset.
- In the visualizer window: double-click or **F** = fullscreen, **Esc** = leave fullscreen,
  **N** / Right = next preset, **P** / Left = previous, **R** = random, **L** = lock.
- **LIBRARY** (top bar, or `[Skin],show_library` on a controller) hides the library. The
  visualizer panel (views above / below the waveforms, above the library) then moves into the
  library's space and fills it. The big library (**BIG LIBRARY**, or the browse knob press on the
  DDJ-T1) still opens and closes as usual.

**Video output (projector, TV or second monitor).** **Preferences > Visualizer > Video output
(visualizer only)** picks a screen that shows nothing but the visualizer, fullscreen, while Mixxx
with the waveforms and the library stays on your own screen. Pick a screen by name, or "Any other
screen" to use whichever screen Mixxx is not on. It starts by itself when the visualizer is on and
that screen is connected (also when the HDMI cable is plugged in later) and goes away when it is
unplugged. It never takes the focus or the mouse, and can show the preset name or not. The view
inside Mixxx keeps working next to it; with the view set to "In its own window" the video output
takes that window's place. `[Visualizer],video_output` switches it off and on from a controller.

**Performance:** projectM runs on its own thread, so drawing the picture does not hold up the
waveforms, the library or a search, and the video output keeps its frame rate while Mixxx itself
is busy (the views inside Mixxx's window are drawn by the main thread and follow it). It draws only
as often as its frame rate setting asks for and not at all while nothing shows it.
**Preferences > Visualizer > Resolution** draws it at fewer pixels (75 / 50 / 35 %) and scales it
up; "Lower it automatically" does that by itself for presets that are too heavy for the graphics
card and goes back to the sharp picture when there is room. Some presets are heavy on the
processor instead: for those, lower the Detail setting. With debug logging on, the log has a line
every 10 seconds with the frame rate, the picture size and the time per frame.

## 4. Controlling it from a controller

There are two ways, and they work together.

### 4a. Mixer controls: no mapping needed

The visualizer listens to Mixxx's own mixer controls. So **whatever your controller already controls
through its normal mapping also changes the visualizer**; there is nothing to map.

**The picture** (in **Preferences > Visualizer > Mixer controls change the picture**): each of these
mixer controls can be set to change one thing about the picture, or nothing:

| Mixer control | Default | Counts only while... |
|---|---|---|
| EQ LOW / MID / HIGH | zoom / colour strength / brightness | the deck is playing (averaged over playing decks, weighted by volume) |
| Filter knob, left (decks 1/3) and right (decks 2/4) | colour shift | that deck's filter (quick effect) is on |
| FX1 and FX2 effect knobs 1, 2 and 3 | swirl, ripple, kaleidoscope | that effect is on and its unit is assigned to a playing deck |
| FX1 and FX2 dry/wet | strength of that unit's knobs | its unit is assigned to a playing deck |
| Tempo slider, left and right | nothing | the deck is playing |
| Jog wheel spin, left and right | nothing | always: turning (or scratching) pushes it, it fades out when the wheel stops |
| Crossfader | nothing | always (-1 left ... +1 right) |

The things a control can change: zoom, rotation, swirl, ripple, kaleidoscope, colour shift,
colour strength, brightness, reactivity, plus three "strength" settings (overall, FX1, FX2) that
scale how much the other controls do. Several controls can change the same thing; their effects add
up. Each picture effect also has its own strength slider, and there is a master strength.

**Preset changes** (in **Change the preset when...**): loading a track, pushing a channel fader all
the way up, turning an EQ knob, moving a channel fader (left, right or all channels), and a change
in how many decks are playing (each number of playing decks can even have its own preset folder).
A minimum time between changes keeps a knob turn from flipping through many presets.

**Buttons and lights** (in **Buttons and lights make the picture react**): each of these events can
do nothing, change the preset (or album art style), or give the picture a short kick that fades out
by itself: a flash, a zoom, a spin, a colour shift, a ripple or a kaleidoscope.

| Event | Happens when... |
|---|---|
| Any controller button or knob | any controller sends a message: a MIDI button press or knob move, or a HID report (jog wheels included) |
| Filter switched on | a deck's filter (quick effect) is switched on (the FILTER light comes on) |
| Effect switched on | an effect or effect unit (1-4, Pad FX included) is switched on |
| Hot cue pressed | a hot cue is pressed |
| Loop switched on | a loop starts |
| Play / pause | a deck starts or stops |
| Sync switched on | sync is switched on |

They work with any controller (and with the keyboard and mouse), because they watch Mixxx's own
controls, the same ones that turn the lights on.

### 4b. `[Visualizer]` controls: map any button or knob

These work like any other Mixxx control. The easiest way to map them:
**Preferences > Controllers > (your controller) > Learning Wizard**, pick the control from the
**Visualizer** section, then press or turn the button or knob on your controller.

| Control | Type | What it does |
|---|---|---|
| `enabled` | button (toggle) | visualizer on / off |
| `next_view` | button | next view (own window, above / below / behind the waveforms, above the library); turns it on if it is off |
| `placement` | value 0-4 | the current view (for scripts) |
| `fullscreen` | button (toggle) | its own window fullscreen |
| `video_output` | button (toggle) | the video output screen shows the picture (on by default; the screen is picked in the preferences) |
| `next_preset`, `prev_preset`, `random_preset` | button | change preset (with album art: change style) |
| `lock` | button (toggle) | keep the current preset; the timer and triggers are ignored |
| `reactivity` | knob, 0-3 (1 = normal) | how strongly it reacts to the music |
| `art_style_lock` | button (toggle) | keep the album art style when the preset changes; the covers still follow and blend the decks (unlike `lock`, which freezes everything) |
| `next_source` | button | step through MilkDrop presets, album art, both |
| `next_art_style` | button | step through the album art styles |
| `source` | value 0-2 | 0 = presets, 1 = album art, 2 = both taking turns (for scripts) |
| `art_style` | value 0-4 | 0 = cover, 1 = melt, 2 = kaleidoscope, 3 = tunnel, 4 = living photo (for scripts) |
| `preset_count` | read-only | number of presets in the folder in use |

Mapped by hand in a `.midi.xml` file, a button that changes preset looks like this
(use your controller's status and note numbers):

```xml
<control>
    <group>[Visualizer]</group>
    <key>next_preset</key>
    <description>Visualizer: next preset</description>
    <status>0x96</status>
    <midino>0x46</midino>
    <options>
        <normal/>
    </options>
</control>
```

From a controller script (JavaScript):

```js
engine.setValue("[Visualizer]", "next_preset", 1);       // next preset
engine.setValue("[Visualizer]", "source", 1);            // album art
engine.setValue("[Visualizer]", "reactivity", 1.5);      // react 50 % more
var on = engine.getValue("[Visualizer]", "enabled");    // e.g. to light a button
engine.makeConnection("[Visualizer]", "lock", function (value) { /* update an LED */ });
```

A good place for visualizer controls is a **shift layer**: e.g. Shift + browse buttons for
next / previous preset, Shift + a pad for lock, Shift + a spare knob for reactivity. That way they
never get in the way of mixing.

## 5. Not every controller can do everything

Controllers differ, so how much of the visualizer you can steer from yours depends on what it has.
The visualizer simply uses what is there:

| Your controller has... | What you get |
|---|---|
| Channel faders | Fader-pushed-to-max and fader-moved preset changes; the playing-deck count (deck folders, panel height); album art following the deck you hear most |
| A crossfader | Album art follows (and blends) the decks the crossfader lets through |
| EQ knobs | Zoom / colour / brightness (or whatever you choose) per band; EQ preset triggers |
| Filter knobs | Colour shift (or any picture effect) while the filter is on |
| Effect units with knobs | Swirl / ripple / kaleidoscope (or anything else), scaled by the dry/wet |
| Tempo sliders | Any picture effect you assign (off by default) |
| Spare buttons, pads or a shift layer | Direct `[Visualizer]` control: on/off, views, presets, lock, source, album art style |
| A spare knob | Reactivity |
| Nothing mappable (keyboard and mouse only) | The skin button, the keyboard keys in the visualizer window, and the preferences |

A 2-deck controller without effect knobs still drives zoom, colour and brightness from its EQs and
changes presets with its faders. A big 4-deck controller can steer nearly everything. Whatever your
controller is missing simply does nothing; the defaults for the rest still apply.

## 6. Pioneer DDJ-T1 setup

The DDJ-T1 was made for Traktor. It shows up in Mixxx as two devices, and each gets its own
mapping:

1. **Pioneer DDJ-T1 (MIDI)**: in **Preferences > Controllers**, choose the MIDI device and load
   the **Pioneer DDJ-T1** mapping (`Pioneer_DDJ-T1.midi.xml` + `Pioneer_DDJ-T1.js`, based on the
   community mapping by kumy and sibelius84). It handles the buttons, knobs, faders and jog wheels
   for all four decks and both effect units. Tick **Enabled**.
2. **DDJ-T1 HID**: choose the HID device and load **Pioneer DDJ-T1 (HID lights)**
   (`Pioneer-DDJ-T1-HID-Lights.*`). The DDJ-T1 ignores light messages on its MIDI port; this mapping
   drives its LEDs over HID, the way Traktor does (play, cue, sync, loops, hot cues, FX, the jog
   light...). Decks A/C share the left LEDs and B/D the right ones; each side shows the deck you
   last touched. Settings at the top of the `.js` file: brightness and what the jog light does
   (`"pulse"` on the beat, `"spin"` with the track, or `"on"`). Tick **Enabled**.

The deck buttons follow the DDJ-T1 manual:

- **IN (IN ADJUST):** sets the loop in point; while playing it also sets the cue point (real-time cue).
- **OUT (OUT ADJUST):** sets the loop out point and starts the loop.
- **While a loop plays,** IN or OUT switches fine-adjusting of that point on (press again to switch it off);
  the jog wheel then moves the point in 1/64-beat steps. ACTIVE ends the loop and the adjusting.
- **TEMPO RANGE:** steps through the ranges ticked in the settings (default ±6, 10, 16, 100 %). By
  default the track keeps its speed when the range changes (like rekordbox and Traktor) and the
  TEMPO slider takes over again once you move it to that speed; untick "Keep the tempo" to have the
  slider position set the new speed instead. SHIFT + TEMPO RANGE: quantize on / off.
- **Browser (like the manual):** turn the knob to move through the tracks; hold **TREE** and turn to
  move through the folders, playlists and crates, hold TREE and press the knob to open or close one.
  A short press on TREE alone switches between the tree and the track list, so the knob alone can
  do both (setting). Press the knob: the big library on / off. LOAD A-D load the selected track.

**Pads.** MOVE / HOT CUE steps through the pad modes picked in the settings (default: hot cues, move
panel, Pad FX, roll, beat loop, sampler); SHIFT + MOVE / HOT CUE goes back to hot cues. The lights show
which mode in that order is on: 1st HOT CUE, 2nd MOVE, 3rd HOT CUE blinking, 4th MOVE blinking, 5th
both, 6th both blinking. They follow the mode whichever button changes it. Pads 1-4, and with SHIFT
5-8:

| Mode | Pads |
|---|---|
| Hot cues | hot cues 1-4 (SHIFT: 5-8); hold DELETE and press a pad to clear it |
| Move panel | SIZE smaller / bigger (beat jump size), BWD / FWD; MODE (DELETE) picks what moves: beat jump, loop, loop in point, loop out point |
| Pad FX (like the FLX4) | hold a pad for its effect: TRANS (cuts the sound in time), Echo, Flanger, Phaser, Reverb, Bitcrush, low or high cut, each with its own beat fraction. **Hold a pad and turn AUTO LOOP** to change its fraction (1/16, 1/8, 1/4, 1/2, 1, 2, 4 beats) on the board. Defaults: TRANS 1/4, TRANS 1/8, Echo 1/2, Flanger 2; SHIFT: TRANS 1/16, Echo 1, Reverb, Bitcrush. They run in effect unit 3 (setting), so show 4 effect units to see and tweak them |
| Roll | slip roll while held: 1/16, 1/8, 1/4, 1/2 (SHIFT: 1, 2, 4, 8) beats |
| Beat loop | 1, 2, 4, 8 beat loops (SHIFT: 1/4, 1/2, 16, 32) |
| Sampler | play samplers 1-4 (SHIFT: 5-8); the right decks use samplers 9-16 (setting); hold DELETE and press a pad to stop one |

**Spare buttons.** Ten button combinations the DDJ-T1 sends but the manual leaves free can each do
one of: slip roll while held (at the AUTO LOOP size), reverse roll (censor), slip on / off,
quantize, visualizer next / previous / random preset, lock, next album art style, album art style
lock, source, on / off, next view, fullscreen, library show / hide, big library, pads back to hot
cues, or nothing. Defaults:

| Button | Default |
|---|---|
| FUNCTION | slip roll while held |
| SHIFT + FUNCTION | visualizer: next preset |
| SHIFT + IN / SHIFT + OUT | visualizer: previous / random preset |
| SHIFT + ACTIVE | slip mode on / off |
| SHIFT + PLAY | reverse roll (censor) while held |
| SHIFT + KEY LOCK | visualizer: next album art style |
| SHIFT + FILTER | visualizer: album art style lock |
| SHIFT + AUTO LOOP press | library show / hide |
| SHIFT + MOVE / HOT CUE | pads back to hot cues |

**All of these are in Preferences > Controllers > Pioneer DDJ-T1 (MIDI) > Settings**: tempo ranges,
TREE, the pad modes and their order, loop / roll / sampler pads, every Pad FX pad, and every spare
button.

With the default visualizer settings, the DDJ-T1 then steers it like this, with no extra mapping:
EQ LOW / MID / HIGH = zoom / colour strength / brightness, the filter knobs = colour shift,
FX1 / FX2 knobs = swirl / ripple / kaleidoscope with the dry/wet knob as their strength, and the
channel faders change presets (when pushed all the way up). Change any of that in
**Preferences > Visualizer**. To also put the `[Visualizer]` buttons on the DDJ-T1, use the
Learning Wizard on the MIDI device (section 4b).

**Light test without Mixxx:** close Traktor and Mixxx, then run

```
powershell -ExecutionPolicy Bypass -File tools\DDJ-T1-LightTest.ps1           (all lights on, then off)
powershell -ExecutionPolicy Bypass -File tools\DDJ-T1-LightTest.ps1 -Walk     (each byte in turn)
powershell -ExecutionPolicy Bypass -File tools\DDJ-T1-LightTest.ps1 -JogRing  (the jog light's 16 levels)
```

## 7. Album art presets

**Preferences > Visualizer > Album art** turns the covers of the loaded tracks into visualizer
presets that still react to the music.

- **Show:** MilkDrop presets, album art, or both taking turns (`[Visualizer],source`). Tracks
  without a cover use the presets until a cover turns up.
- **Covers from:** the deck you hear most, a blend of every deck you can hear (by volume and
  crossfader), or always one deck. The picture follows track loads and fader moves.
- **Smooth blend** (option, for the blend): the covers fade into each other continuously as you
  move the channel faders and the crossfader, e.g. from decks 1 and 3 on the left to 2 and 4 on
  the right, with no delay and no preset changes. Off, the blend changes in quarter steps (each a
  new preset blending in), as before.
- **Styles:** Cover, Melt, Kaleidoscope, Tunnel and Living photo (the picture itself bulges,
  ripples, sways, splits colours and glitches with the music). Preset changes step through the
  styles, unless the style is **locked** ("Lock the style", or `[Visualizer],art_style_lock` on a
  controller): then it stays while the covers still follow and blend the decks. Colours for the
  glow and the waveform come from the cover itself.
- **Sliders** for every element: size, bass pulse, warp, spin, trails, glow, sparkle, waveform,
  background, colour drift, kaleidoscope slices and the six Living photo effects.
- **Frequency detail:** lows / mids / highs, or 16 bands, so that each part of the picture follows
  its own frequencies. The 16 bands need the patched projectM; MilkDrop presets always use lows,
  mids and highs, because they are written for those three.

The mixer-driven picture effects (section 4a) work on album art presets too.

## MixxxDroid link (AYN Thor)

`src/mixxxdroid/mixxxdroidlink.*`: MixxxDroid, the Android DJ app in `C:\mixxx-dev\dualamp-dj`, running on an AYN
Thor on the PC's USB cable, becomes the screen and controls of **decks 3 and 4**. Mixxx still plays them (with decks
1 and 2, through the same sound card, with sync and effects), so the DDJ-T1's decks C and D work on them as usual.

- Mixxx listens on `localhost:50547` and runs `adb reverse tcp:50547 tcp:50547` every few seconds while the Thor
  is not connected, so the cable carries the connection (adb from PATH or the Android SDK's platform-tools). The app
  connects by itself (Settings > Audio > Mixxx link). Nothing else can reach the port.
- To the Thor, 30 times a second: position, tempo, loops, hot cues, cue point, keylock, headphone cue, volume, gain,
  EQ, filter (quick effect), VU, crossfader. For each loaded track: title, beat grid, key, a 3-band waveform (Mixxx's
  own, 100 points a second) and the cover. The library (all tracks, crates, playlists, covers on request), and the
  main mix at 11 kHz for the visualizer behind the Thor's waveforms (a second ring in `VisualizerAudioTap`).
- Decks 1 and 2 are sent too (state and tracks), only to be shown beside 3 or 4 on the Thor; nothing from the Thor
  reaches them. The position sent is the one heard now (`VisualPlayPosition`, as Mixxx's waveforms; `playposition`
  only moves 15 times a second), with the rate it moves at (measured between reports, so the DDJ's jog counts) and
  the `wheel`. The Thor's held wheel is reset when it disconnects.
- From the Thor: knobs and buttons of decks 3 and 4 only (and the crossfader), tracks to load on them, seeking,
  the jog (`wheel`), beat grid nudges (`beats_translate_*`, `beats_adjust_*`).
- Messages are JSON after a 4-byte big-endian length.
