var DDJ = new components.ComponentContainer();

// ---- Settings (Preferences > Controllers > Pioneer DDJ-T1 > Settings; see the <settings> in the .xml) ----

DDJ.setting = function (name, fallback) {
    try {
        const value = engine.getSetting(name);
        return value === undefined || value === null || value === "" ? fallback : value;
    } catch (e) {
        return fallback;
    }
};

DDJ.loadSettings = function () {
    // Tempo ranges the TEMPO RANGE button steps through (fractions of the track's speed).
    DDJ.tempoRanges = [];
    [4, 6, 8, 10, 16, 25, 50, 100].forEach(function (percent) {
        if (DDJ.setting("tempoRange" + percent, [6, 10, 16, 100].indexOf(percent) >= 0)) {
            DDJ.tempoRanges.push(percent / 100);
        }
    });
    if (DDJ.tempoRanges.length === 0) {
        DDJ.tempoRanges = [0.06, 0.10, 0.16, 1.0];
    }
    DDJ.tempoRangeKeepsTempo = DDJ.setting("tempoRangeKeepsTempo", true);

    DDJ.treeTapSwitches = DDJ.setting("treeTapSwitches", true);

    // Pad modes the MOVE/HOT CUE button steps through, in order.
    const defaultModes = ["hotcue", "move", "padfx", "roll", "beatloop", "sampler"];
    DDJ.padModes = [];
    for (let i = 1; i <= 6; i++) {
        const mode = DDJ.setting("padMode" + i, defaultModes[i - 1]);
        if (mode !== "none" && DDJ.padModes.indexOf(mode) < 0) {
            DDJ.padModes.push(mode);
        }
    }
    if (DDJ.padModes.indexOf("hotcue") < 0) {
        DDJ.padModes.unshift("hotcue");
    }
    // Beat loop and roll sizes for pads 1-4 and (with SHIFT) 5-8.
    DDJ.loopSizes = {
        short: [0.25, 0.5, 1, 2, 4, 8, 16, 32],
        normal: [1, 2, 4, 8, 0.25, 0.5, 16, 32],
    }[DDJ.setting("loopSizes", "normal")] || [1, 2, 4, 8, 0.25, 0.5, 16, 32];
    DDJ.rollSizes = {
        short: [0.0625, 0.125, 0.25, 0.5, 1, 2, 4, 8],
        long: [0.125, 0.25, 0.5, 1, 2, 4, 8, 16],
    }[DDJ.setting("rollSizes", "short")] || [0.0625, 0.125, 0.25, 0.5, 1, 2, 4, 8];
    DDJ.samplersPerSide = DDJ.setting("samplerBank", "side") === "side";

    // Pad FX: effect and beat fraction for pads 1-8, and the effect unit they use.
    const defaultFx = [["trans", 0.25], ["trans", 0.125], ["echo", 0.5], ["flanger", 2],
        ["trans", 0.0625], ["echo", 1], ["reverb", 1], ["bitcrush", 1]];
    DDJ.padFx = [null];
    for (let i = 1; i <= 8; i++) {
        DDJ.padFx.push({
            effect: DDJ.setting("padFx" + i, defaultFx[i - 1][0]),
            beats: parseFloat(DDJ.setting("padFxBeats" + i, String(defaultFx[i - 1][1]))) || defaultFx[i - 1][1],
        });
    }
    DDJ.padFxUnit = Math.min(4, Math.max(3, DDJ.setting("padFxUnit", 3)));

    // Spare buttons: what each one does.
    DDJ.buttonActions = {};
    const defaultActions = {
        functionButton: "rollHold", shiftFunction: "vizNext", shiftIn: "vizPrev", shiftOut: "vizRandom",
        shiftActive: "slip", shiftPlay: "censor", shiftKeylock: "vizStyleNext", shiftFilter: "vizStyleLock",
        shiftLoopPress: "library", shiftPanel: "padHome",
    };
    Object.keys(defaultActions).forEach(function (button) {
        DDJ.buttonActions[button] = DDJ.setting(button + "Action", defaultActions[button]);
    });
};

DDJ.init = function (id, debugging) {
    DDJ.loadSettings();
    // Sampler mode plays samplers 1-8 (or 1-16, one bank per side).
    if (engine.getValue("[App]", "num_samplers") < 16) {
        engine.setValue("[App]", "num_samplers", 16);
    }
    DDJ.deckA = new DDJ.Deck(1, 0);
    DDJ.deckB = new DDJ.Deck(2, 1);
    DDJ.deckC = new DDJ.Deck(3, 2);
    DDJ.deckD = new DDJ.Deck(4, 3);
    DDJ.fx1 = new DDJ.FxUnit(1);
    DDJ.fx2 = new DDJ.FxUnit(2);
    DDJ.browser = new DDJ.Browser();
};

// ---- Browser: rotary selector, TREE, as in the manual ----
//  Turn: move in the track list (or in the tree while TREE is held).
//  Hold TREE + turn: move in the tree (folders, playlists, crates...); hold TREE + press the knob:
//  open / close the folder. A short press on TREE alone switches between the tree and the track
//  list for good (setting "treeTapSwitches"), so you can browse one-handed.
//  Press the knob: the big (maximized) library on / off.
DDJ.Browser = function () {
    const browser = this;
    const sidebar = 2;
    const tracks = 3;
    this.treeHeld = false;
    this.treeUsed = false;
    this.tree = function (_, __, value, ___, ____) {
        if (value > 0) {
            browser.treeHeld = true;
            browser.treeUsed = false;
            browser.focusBefore = engine.getValue("[Library]", "focused_widget");
            engine.setValue("[Library]", "focused_widget", sidebar);
            return;
        }
        browser.treeHeld = false;
        if (browser.treeUsed || !DDJ.treeTapSwitches) {
            engine.setValue("[Library]", "focused_widget", tracks);
        } else {
            // Tap: stay in the tree, or go back to the tracks if the tree had the focus already.
            engine.setValue("[Library]", "focused_widget", browser.focusBefore === sidebar ? tracks : sidebar);
        }
    };
    this.turn = function (_, __, value, ___, ____) {
        const steps = value < 0x40 ? value : value - 0x80;
        if (browser.treeHeld) {
            browser.treeUsed = true;
        }
        engine.setValue("[Library]", "MoveVertical", steps);
    };
    this.press = function (_, __, value, ___, ____) {
        if (value === 0) {
            return;
        }
        if (browser.treeHeld) {
            browser.treeUsed = true;
            engine.setValue("[Library]", "GoToItem", 1);
            return;
        }
        engine.setValue("[Skin]", "show_maximized_library", engine.getValue("[Skin]", "show_maximized_library") ? 0 : 1);
    };
};

// What the spare buttons can do (setting "<button>Action"). `pressed` is false on release.
DDJ.doAction = function (action, channel, deck, pressed) {
    const toggle = function (group, key) {
        engine.setValue(group, key, engine.getValue(group, key) ? 0 : 1);
    };
    const hold = function (group, key) {
        engine.setValue(group, key, pressed ? 1 : 0);
    };
    const viz = "[Visualizer]";
    switch (action) {
    case "rollHold": // slip roll at the AUTO LOOP size while held
        hold(channel, "beatlooproll_activate");
        return;
    case "censor": // reverse roll (slip) while held
        hold(channel, "reverseroll");
        return;
    }
    if (!pressed) {
        return;
    }
    switch (action) {
    case "slip": toggle(channel, "slip_enabled"); break;
    case "quantize": toggle(channel, "quantize"); break;
    case "vizNext": engine.setValue(viz, "next_preset", 1); break;
    case "vizPrev": engine.setValue(viz, "prev_preset", 1); break;
    case "vizRandom": engine.setValue(viz, "random_preset", 1); break;
    case "vizLock": toggle(viz, "lock"); break;
    case "vizStyleNext": engine.setValue(viz, "next_art_style", 1); break;
    case "vizStyleLock": toggle(viz, "art_style_lock"); break;
    case "vizSource": engine.setValue(viz, "next_source", 1); break;
    case "vizOnOff": toggle(viz, "enabled"); break;
    case "vizView": engine.setValue(viz, "next_view", 1); break;
    case "vizFullscreen": toggle(viz, "fullscreen"); break;
    case "library": toggle("[Skin]", "show_library"); break;
    case "libraryMax": toggle("[Skin]", "show_maximized_library"); break;
    case "padHome": DDJ.setPadMode(channel, 0); break;
    }
};

// Pad modes as stored in the deck's pad_mode control (custom build).
DDJ.modeNumbers = {hotcue: 0, move: 1, beatloop: 2, roll: 3, padfx: 4, sampler: 5};

// The pad modes in the settings' order, as pad_mode numbers.
DDJ.padModeNumbers = function () {
    return DDJ.padModes.map(function (name) {
        return DDJ.modeNumbers[name];
    });
};

// The one place a deck's pad mode changes (MOVE/HOT CUE, "pads back to hot cues" on any button):
// pad_mode for the pads, and pad_page = the mode's place in the settings' order, which the HID
// lights mapping shows: 1st HOT CUE lit, 2nd MOVE lit, 3rd HOT CUE blinking, 4th MOVE blinking,
// 5th both lit, 6th both blinking.
DDJ.setPadMode = function (channel, mode) {
    const page = DDJ.padModeNumbers().indexOf(mode);
    engine.setValue(channel, "pad_page", page < 0 ? 0 : page);
    engine.setValue(channel, "pad_mode", mode);
};

// The beat fraction names the settings use, smallest first.
DDJ.fractions = [0.0625, 0.125, 0.25, 0.5, 1, 2, 4];

DDJ.shutdown = function () {
    // send MIDI messages to turn off the lights of the controller
};

// Implement a constructor for a custom Deck object specific to the controller
DDJ.Deck = function (deckNumber, midiChannel) {
    // Call the generic Deck constructor to setup the currentDeck and deckNumbers properties, using Function.prototype.call to assign the custom Deck being constructed to 'this' in the context of the generic components.Deck constructor https://developer.mozilla.org/en-US/docs/Web/JavaScript/Reference/Global_Objects/Function/call
    components.Deck.call(this, deckNumber);

    const channel = '[Channel' + (deckNumber) + ']';

    this.playButton = new components.PlayButton([0x90 + midiChannel, 0x0B]);
    this.cueButton = new components.CueButton([0x90 + midiChannel, 0x0C]);
    this.syncButton = new components.SyncButton([0x96, 0x58 + midiChannel]);
    this.syncMaster = new components.Button({
        midi: [0x96, 0x5C + midiChannel],
        group: channel,
        key: 'sync_leader',
        type: components.Button.prototype.types.toggle,
    });

    this.keylock = new components.Button({
        midi: [0x90 + midiChannel, 0x1A],
        group: channel,
        key: 'keylock',
        type: components.Button.prototype.types.toggle,
    });
    this.pflButton = new components.Button({
        midi: [0x96, 0x54 + midiChannel],
        group: channel,
        key: 'pfl',
        type: components.Button.prototype.types.toggle,
    });

    this.autoLoopLength = function (_, __, value, ___, ____) {
        // Holding a Pad FX pad: the knob sets that pad's beat fraction instead.
        if (deck.heldFxPad > 0) {
            deck.padFxFraction(value < 0x40);
            return;
        }
        const currentValue = engine.getParameter(channel, "beatloop_size");
        const nextValue = value < 0x40 ? currentValue * 2 : currentValue / 2;
        if (nextValue >= 0.03125 && nextValue <= 512) {
            engine.setParameter(channel, "beatloop_size", nextValue);
        }
    };

    // TEMPO RANGE button: the next tempo range from the settings (default 6% -> 10% -> 16% -> 100%).
    // By default the track keeps its speed (like rekordbox / Traktor): the slider value is rescaled
    // to the new range, and the physical slider takes over again once it reaches that position
    // (soft takeover). Otherwise the slider position sets the new speed straight away.
    this.tempoRange = function (_, __, value, ___, ____) {
        if (value === 0) {
            return; // ignore button release
        }
        const ranges = DDJ.tempoRanges;
        const current = engine.getValue(channel, "rateRange");
        let next = ranges[0];
        for (let i = 0; i < ranges.length; i++) {
            if (ranges[i] > current + 0.001) {
                next = ranges[i];
                break;
            }
        }
        if (DDJ.tempoRangeKeepsTempo && current > 0) {
            const rate = engine.getValue(channel, "rate");
            const scaled = Math.max(-1, Math.min(1, rate * current / next));
            engine.setValue(channel, "rateRange", next);
            engine.setValue(channel, "rate", scaled);
        } else {
            engine.setValue(channel, "rateRange", next);
        }
    };

    this.hotcues = [];
    for (let i = 1; i <= 4; i++) {
        this.hotcues[i] = new components.HotcueButton({
            midi: [0x90 + midiChannel, 0x2E + i - 1],
            number: i,
        });
    }
    for (let i = 5; i <= 8; i++) {
        this.hotcues[i] = new components.HotcueButton({
            midi: [0x90 + midiChannel, 0x5F + i - 1],
            number: i,
        });
    }

    this.fxAssign1 = new components.Button({
        midi: [0x96, 0x4C + midiChannel],
        group: '[EffectRack1_EffectUnit1]',
        key: `group_${channel}_enable`,
        type: components.Button.prototype.types.toggle,
        on: 0x7F,
        off: 0x00,
    });
    this.fxAssign2 = new components.Button({
        midi: [0x96, 0x50 + midiChannel],
        group: '[EffectRack1_EffectUnit2]',
        key: `group_${channel}_enable`,
        type: components.Button.prototype.types.toggle,
        on: 0x7F,
        off: 0x00,
    });

    this.tempo = new components.Pot({
        group: channel,
        inKey: 'rate',
        invert: true,
    });

    this.pitchWheel = new components.JogWheelBasic({
        deck: deckNumber, // whatever deck this jog wheel controls
        wheelResolution: 360,
        alpha: 1 / 8, // alpha-filter
        beta: 1 / 8 / 32, // optional
        rpm: 33 + 1 / 3, // optional
    });

    this.scratchWheel = new components.JogWheelBasic({
        deck: deckNumber, // whatever deck this jog wheel controls
        wheelResolution: 360,
        alpha: 1 / 8, // alpha-filter
        beta: 1 / 8 / 32, // optional
        rpm: 33 + 1 / 3, // optional
    });

    // Set the group properties of the above Components and connect their output callback functions. Without this, the group property for each Component would have to be specified to its constructor.
    this.reconnectComponents(function (c) {
        if (c.group === undefined) {
            // 'this' inside a function passed to reconnectComponents refers to the ComponentContainer so 'this' refers to the custom Deck object being constructed
            c.group = this.currentDeck;
        }
    });
    // ---- Additions based on the DDJ-T1 manual's MIDI message list ----
    const deck = this;
    const status = 0x90 + midiChannel;

    // Loop points are in samples (two per stereo frame).
    const beatSamples = function () {
        const bpm = engine.getValue(channel, "bpm");
        const rate = engine.getValue(channel, "track_samplerate");
        return bpm > 0 && rate > 0 ? 60 / bpm * rate * 2 : 0;
    };
    // Moves the loop in or out point by `samples`, keeping in before out.
    const moveLoopPoint = function (key, samples) {
        const start = engine.getValue(channel, "loop_start_position");
        const end = engine.getValue(channel, "loop_end_position");
        if (start < 0 || end < 0 || samples === 0) {
            return;
        }
        const value = Math.round((engine.getValue(channel, key) + samples) / 2) * 2;
        const fits = key === "loop_start_position" ? value >= 0 && value < end - 64 : value > start + 64;
        if (fits) {
            engine.setValue(channel, key, value);
        }
    };
    const press = function (key) {
        engine.setValue(channel, key, 1);
        engine.setValue(channel, key, 0);
    };

    // IN (IN ADJUST) and OUT (OUT ADJUST), as in the DDJ-T1 manual:
    //  - not looping: IN sets the loop in point (and, while playing, the cue point: real-time cue);
    //    OUT sets the loop out point and the loop starts;
    //  - looping: IN or OUT switches fine-adjust of that point on or off; while it is on, the jog
    //    wheel moves the point. Ending the loop (ACTIVE) ends the adjusting too.
    this.adjust = null; // null, "in" or "out"
    this.inButton = function (_, __, value, ___, ____) {
        if (value === 0) {
            return;
        }
        if (engine.getValue(channel, "loop_enabled")) {
            deck.adjust = deck.adjust === "in" ? null : "in";
            return;
        }
        if (engine.getValue(channel, "play")) {
            engine.setValue(channel, "cue_set", 1);
        }
        press("loop_in");
    };
    this.outButton = function (_, __, value, ___, ____) {
        if (value === 0) {
            return;
        }
        if (engine.getValue(channel, "loop_enabled")) {
            deck.adjust = deck.adjust === "out" ? null : "out";
            return;
        }
        press("loop_out");
    };
    engine.makeConnection(channel, "loop_enabled", function (value) {
        if (!value) {
            deck.adjust = null;
        }
    });
    // While adjusting, the jog wheel moves the loop point (1/64 beat per tick) instead of the track.
    [this.pitchWheel, this.scratchWheel].forEach(function (wheel) {
        const turn = wheel.inputWheel;
        wheel.inputWheel = function (channelArg, control, value, statusArg, group) {
            if (deck.adjust !== null) {
                moveLoopPoint(deck.adjust === "in" ? "loop_start_position" : "loop_end_position",
                    this.inValueScale(value) * beatSamples() / 64);
                return;
            }
            turn.call(this, channelArg, control, value, statusArg, group);
        };
    });

    // MOVE/HOT CUE selector (0x2A): the next pad mode from the settings (hot cues, move panel, Pad FX,
    // roll, beat loop, sampler); SHIFT + it goes back to hot cues by default. The mode is kept in the
    // deck's pad_mode control (custom build) so the HID lights mapping can show it:
    //   0 = hot cues, 1 = move panel, 2 = beat loop, 3 = roll, 4 = Pad FX, 5 = sampler.
    //   Move panel: pad 1 / 2 = SIZE smaller / bigger (the beat jump size), pad 3 / 4 = BWD / FWD,
    //   MODE (the DELETE button) = what BWD / FWD move: beat jump, loop, loop in, loop out.
    const padMode = function () {
        return engine.getValue(channel, "pad_mode");
    };
    this.panelButton = function (_, __, value, ___, ____) {
        if (value === 0) {
            return;
        }
        const modes = DDJ.padModeNumbers();
        const index = modes.indexOf(padMode());
        DDJ.setPadMode(channel, modes[(index + 1) % modes.length]);
    };
    // The lights mapping shows the mode's place in the settings' order (pad_page); set it for the
    // mode the deck is in now (e.g. after reloading the mapping).
    DDJ.setPadMode(channel, padMode());
    const movePanel = function () {
        return padMode() === 1;
    };
    const panelLeds = engine.makeConnection(channel, "pad_mode", function (value) {
        midi.sendShortMsg(status, 0x2B, value > 0 ? 0x7F : 0x00); // MOVE
        midi.sendShortMsg(status, 0x2C, value > 0 ? 0x00 : 0x7F); // HOT CUE
    });
    if (panelLeds) {
        panelLeds.trigger();
    }
    this.move = function (pad) {
        if (pad === 0) {
            engine.setValue(channel, "beatjump_size_halve", 1);
            return;
        }
        if (pad === 1) {
            engine.setValue(channel, "beatjump_size_double", 1);
            return;
        }
        const direction = pad === 3 ? 1 : -1;
        const beats = engine.getValue(channel, "beatjump_size");
        switch (engine.getValue(channel, "move_mode")) {
        case 1:
            engine.setValue(channel, "loop_move", direction * beats);
            break;
        case 2:
            moveLoopPoint("loop_start_position", direction * beats * beatSamples());
            break;
        case 3:
            moveLoopPoint("loop_end_position", direction * beats * beatSamples());
            break;
        default:
            press(direction > 0 ? "beatjump_forward" : "beatjump_backward");
        }
    };

    // MODE / DELETE button (0x2D, or 0x5E while SHIFT is held). Hot cues: hold it and press a pad to
    // clear that hot cue. Sampler: hold it and press a pad to stop that sampler. Move panel: each
    // press picks the next move mode.
    this.deleteHeld = false;
    this.deleteButton = function (_, __, value, ___, ____) {
        if (movePanel()) {
            deck.deleteHeld = false;
            if (value > 0) {
                engine.setValue(channel, "move_mode", (engine.getValue(channel, "move_mode") + 1) % 4);
            }
            return;
        }
        deck.deleteHeld = value > 0;
        midi.sendShortMsg(status, 0x2D, value > 0 ? 0x7F : 0x00);
        midi.sendShortMsg(status, 0x5E, value > 0 ? 0x7F : 0x00);
    };

    // ---- Pad FX (like the FLX4's): hold a pad for its effect at its beat fraction ----
    // The effects run in effect unit 3 (setting padFxUnit), loaded by the custom build's load_builtin:
    // TRANS = Tremolo with a square wave (beats per cut), Echo, Flanger, Reverb, Bitcrush, and a
    // low / high cut filter. While a pad is held, turning AUTO LOOP changes its beat fraction
    // (1/16 ... 4); the pad keeps it.
    const fxUnit = "[EffectRack1_EffectUnit" + DDJ.padFxUnit + "]";
    const fxSlotGroup = function (slot) {
        return "[EffectRack1_EffectUnit" + DDJ.padFxUnit + "_Effect" + slot + "]";
    };
    // effect -> [slot, load_builtin number, Dry+Wet mix?]
    const fxTypes = {
        trans: [1, 1, false], echo: [2, 2, true], flanger: [3, 3, false], reverb: [3, 6, true],
        bitcrush: [3, 5, false], lowcut: [3, 7, false], highcut: [3, 7, false], phaser: [3, 4, false],
    };
    const applyFx = function (fx) {
        const type = fxTypes[fx.effect] || fxTypes.trans;
        const group = fxSlotGroup(type[0]);
        engine.setValue(group, "load_builtin", type[1]);
        const set = function (key, value) {
            engine.setValue(group, key, value);
        };
        switch (fx.effect) {
        case "echo":
            set("parameter1", Math.min(2, fx.beats)); // delay
            set("parameter2", 0.6);                   // feedback
            set("parameter4", 1);                     // send
            set("button_parameter1", 1);              // quantize
            break;
        case "flanger":
            set("parameter1", Math.max(0.25, fx.beats)); // beats per sweep
            break;
        case "reverb":
            set("parameter4", 1); // send
            break;
        case "bitcrush":
            set("parameter1", 6);                                  // bit depth
            set("parameter2", Math.max(0.05, 0.4 / Math.max(fx.beats, 0.25)));
            break;
        case "lowcut":
            engine.setParameter(group, "parameter1", 1); // low pass fully open
            set("parameter3", 1200);                     // high pass corner (Hz)
            break;
        case "highcut":
            set("parameter1", 900);                      // low pass corner (Hz)
            engine.setParameter(group, "parameter3", 0); // high pass fully open
            break;
        case "phaser":
            break;
        default: // trans: square-wave tremolo, `beats` per cut
            set("parameter1", 1);                                      // depth
            set("parameter2", Math.min(16, Math.max(0.25, 1 / fx.beats))); // rate (cuts per beat)
            set("parameter3", 0.5);                                    // width
            set("parameter4", 0.005);                                  // waveform: square
            set("parameter5", 0);                                      // phase
            set("button_parameter1", 1);                               // quantize
        }
        return type;
    };
    this.heldFxPad = 0;
    this.padFx = function (pad, pressed) {
        const fx = DDJ.padFx[pad];
        if (pressed) {
            deck.heldFxPad = pad;
            const type = applyFx(fx);
            engine.setValue(fxUnit, "mix_mode", type[2] ? 1 : 0);
            engine.setValue(fxUnit, "mix", 1);
            for (let slot = 1; slot <= 3; slot++) {
                engine.setValue(fxSlotGroup(slot), "enabled", slot === type[0] ? 1 : 0);
            }
            engine.setValue(fxUnit, "group_" + channel + "_enable", 1);
            engine.setValue(fxUnit, "enabled", 1);
            return;
        }
        if (deck.heldFxPad === pad) {
            deck.heldFxPad = 0;
            engine.setValue(fxUnit, "group_" + channel + "_enable", 0);
        }
    };
    // Beat fraction of the held pad, one step per AUTO LOOP click.
    this.padFxFraction = function (up) {
        const fx = DDJ.padFx[deck.heldFxPad];
        let index = DDJ.fractions.indexOf(fx.beats);
        if (index < 0) {
            index = 2;
        }
        index = Math.max(0, Math.min(DDJ.fractions.length - 1, index + (up ? 1 : -1)));
        fx.beats = DDJ.fractions[index];
        applyFx(fx);
    };
    // Load TRANS and Echo ahead of time, so the first press sounds straight away.
    if (deckNumber === 1) {
        engine.setValue(fxSlotGroup(1), "load_builtin", 1);
        engine.setValue(fxSlotGroup(2), "load_builtin", 2);
    }

    // Sampler pads: samplers 1-8 (or 9-16 on the right side, setting samplerBank).
    const samplerOffset = DDJ.samplersPerSide && midiChannel % 2 === 1 ? 8 : 0;

    // Pads 1-4 unshifted, 5-8 with SHIFT (the controller sends different notes while SHIFT is held).
    this.pads = [];
    for (let i = 1; i <= 8; i++) {
        this.pads[i] = function (_, __, value, ___, ____) {
            const pressed = value > 0;
            switch (padMode()) {
            case 1: // move panel: SIZE / SIZE / BWD / FWD
                if (pressed) {
                    deck.move((i - 1) % 4);
                }
                return;
            case 2: // beat loop
                if (pressed) {
                    engine.setValue(channel, "beatloop_" + DDJ.loopSizes[i - 1] + "_toggle", 1);
                }
                return;
            case 3: // roll (slip) while held
                engine.setValue(channel, "beatlooproll_" + DDJ.rollSizes[i - 1] + "_activate", pressed ? 1 : 0);
                return;
            case 4:
                deck.padFx(i, pressed);
                return;
            case 5: {
                const sampler = "[Sampler" + (samplerOffset + i) + "]";
                if (pressed) {
                    engine.setValue(sampler, deck.deleteHeld ? "stop" : "cue_gotoandplay", 1);
                }
                return;
            }
            }
            if (deck.deleteHeld) {
                if (value > 0) {
                    engine.setValue(channel, "hotcue_" + i + "_clear", 1);
                }
                return;
            }
            engine.setValue(channel, "hotcue_" + i + "_activate", value > 0 ? 1 : 0);
        };
    }

    // SHIFT + AUTO LOOP (MOVE GRID) knob: shift the beat grid
    this.moveGrid = function (_, __, value, ___, ____) {
        engine.setValue(channel, value < 0x40 ? "beats_translate_later" : "beats_translate_earlier", 1);
    };

    // FILTER button: switch the deck's quick effect (filter) on and off, with its light
    const quickEffect = "[QuickEffectRack1_" + channel + "]";
    this.filterButton = function (_, __, value, ___, ____) {
        if (value > 0) {
            engine.setValue(quickEffect, "enabled", engine.getValue(quickEffect, "enabled") ? 0 : 1);
        }
    };
    const filterLed = engine.makeConnection(quickEffect, "enabled", function (value) {
        midi.sendShortMsg(status, 0x45, value ? 0x7F : 0x00);
    });
    if (filterLed) {
        filterLed.trigger();
    }

    // Spare buttons (FUNCTION, and SHIFT with IN, OUT, ACTIVE, PLAY, KEY LOCK, FILTER, AUTO LOOP press,
    // MOVE/HOT CUE, FUNCTION): each does what its setting says (DDJ.doAction).
    this.buttons = {};
    Object.keys(DDJ.buttonActions).forEach(function (button) {
        deck.buttons[button] = function (_, __, value, ___, ____) {
            DDJ.doAction(DDJ.buttonActions[button], channel, deck, value > 0);
        };
    });


    // when called with JavaScript's 'new' keyword, a constructor function implicitly returns 'this'
};

// Give the custom Deck all the methods of the generic Deck in the Components library
DDJ.Deck.prototype = new components.Deck();

// ---- Effect units FX1 / FX2 (MIDI channels 5 and 6), based on the DDJ-T1 manual ----
DDJ.FxUnit = function (unitNumber) {
    const status = 0x93 + unitNumber; // 0x94 for FX1, 0x95 for FX2
    const unit = "[EffectRack1_EffectUnit" + unitNumber + "]";
    const led = function (note, on) {
        midi.sendShortMsg(status, note, on ? 0x7F : 0x00);
    };
    const toggle = function (group, key) {
        engine.setValue(group, key, engine.getValue(group, key) ? 0 : 1);
    };

    // ADVANCED/CHAINED selector button: show or hide the effect parameters of this unit
    this.advanced = function (_, __, value, ___, ____) {
        if (value > 0) {
            toggle(unit, "show_parameters");
        }
    };

    // Effect button: switch the whole effect unit on or off
    this.unitEnable = function (_, __, value, ___, ____) {
        if (value > 0) {
            toggle(unit, "enabled");
        }
    };

    // Lights (second note of each pair is the address used while SHIFT is held)
    const connections = [];
    connections.push(engine.makeConnection(unit, "show_parameters", function (value) {
        led(0x41, value);  // ADVANCED
        led(0x42, !value); // CHAINED
        led(0x5D, value);
        led(0x5E, !value);
    }));
    connections.push(engine.makeConnection(unit, "enabled", function (value) {
        led(0x43, value);
        led(0x5F, value);
    }));
    for (let m = 1; m <= 3; m++) {
        const effect = "[EffectRack1_EffectUnit" + unitNumber + "_Effect" + m + "]";
        connections.push(engine.makeConnection(effect, "enabled", function (value) {
            led(0x46 + m, value); // effect control buttons 1-3
            led(0x62 + m, value);
        }));
    }
    connections.forEach(function (connection) {
        if (connection) {
            connection.trigger();
        }
    });
};
