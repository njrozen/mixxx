// Pioneer DDJ-T1 lights over HID.
//
// The DDJ-T1 ignores LED messages sent to its MIDI port. Traktor drives its lights through the
// controller's HID interface instead: one output report (ID 0x01) in which every LED is a small bit field.
// The layout below was read out of Traktor Pro 4's built-in DDJ-T1 device definition (PortClassDDJT1).
//
// This mapping only handles lights. Run it on the "DDJ-T1 HID" device at the same time as the
// Pioneer DDJ-T1 MIDI mapping, which keeps handling the buttons, knobs and jog wheels.
//
// Decks A and C share the left-hand LEDs and decks B and D share the right-hand ones, exactly like in
// Traktor. Each side shows whichever of its two decks you last used (pressed a button, moved the tempo
// fader or touched the jog on).

var DDJT1HID = {};

// ---- Settings ----

// Value written for a lit LED, as a fraction of the field's full scale (two-bit fields: 3 = full).
// Lower it (e.g. 0.34 → level 1) if you prefer dimmer lights.
DDJT1HID.brightness = 1.0;

// What the jog wheel light does while a deck plays:
//   "pulse" - flashes on every beat and fades out until the next one (follows the track's beat grid)
//   "spin"  - steps around the ring in time with the track, one turn every beatsPerSpin beats
//   "on"    - simply lit while playing (Traktor's behaviour)
// The light has 16 levels; whether those are brightness steps or positions around the ring is not
// known yet. Run DDJ-T1-LightTest.ps1 -JogRing to see which, then pick the mode that suits it.
DDJT1HID.jogLight = "pulse";
DDJT1HID.beatsPerSpin = 4;

// Print every incoming HID report to the Mixxx log (start Mixxx with --controller-debug).
DDJT1HID.logIncomingReports = false;

// ---- Report layout (from Traktor) ----

// The DDJ-T1's HID interface has no report IDs (Windows reports output packets of 1 + 32 bytes).
// Byte 0 of each 32-byte packet is a packet type; the LED packet is type 0x01, and Traktor's
// byte offsets below count from that type byte.
DDJT1HID.reportId = 0x00;
DDJT1HID.packetType = 0x01;
DDJT1HID.packetLength = 32;

// Per-deck LEDs: [byte offset on the left side, lowest bit, width in bits].
// The right side uses the same layout 10 bytes further on.
DDJT1HID.rightSideShift = 0x0A;
DDJT1HID.deckLeds = {
    playStatus: [0x02, 0, 4],
    play: [0x03, 6, 2],
    cue: [0x03, 4, 2],
    loopIn: [0x03, 2, 2],
    loopOut: [0x03, 0, 2],
    loopActive: [0x04, 7, 1],
    keylock: [0x04, 6, 1],
    movePanel: [0x04, 5, 1],
    cuePanel: [0x04, 4, 1],
    moveMode: [0x04, 3, 1],
    moveSizeLeft: [0x04, 2, 1],
    moveSizeRight: [0x04, 1, 1],
    moveBackward: [0x04, 0, 1],
    moveForward: [0x05, 7, 1],
    cueDelete: [0x05, 6, 1],
    hotcue1: [0x05, 2, 2],
    hotcue2: [0x05, 0, 2],
    hotcue3: [0x06, 6, 2],
    hotcue4: [0x06, 4, 2],
    hotcue5: [0x06, 2, 2],
    hotcue6: [0x06, 0, 2],
    hotcue7: [0x07, 6, 2],
    hotcue8: [0x07, 4, 2],
    needleSearchMode: [0x07, 2, 2],
    filterOn: [0x07, 0, 2],
};

// Mixer LEDs, one bit per deck: [byte offset, [bit for deck A, B, C, D]].
DDJT1HID.mixerLeds = {
    fx1Assign: [0x18, [7, 5, 3, 1]],
    fx2Assign: [0x18, [6, 4, 2, 0]],
    pfl: [0x19, [7, 6, 5, 4]],
    sync: [0x19, [3, 2, 1, 0]],
    master: [0x1A, [3, 2, 1, 0]],
};

// The move panel's lights (lit on that panel; MODE only while not in beat jump mode).
DDJT1HID.moveLeds = ["moveMode", "moveSizeLeft", "moveSizeRight", "moveBackward", "moveForward"];

// Effect unit LEDs: FX1 uses byte 0x16 and FX2 byte 0x17, one bit each.
DDJT1HID.fxUnitOffsets = [0x16, 0x17];
DDJT1HID.fxLeds = {
    easyMode: 5,
    singleMode: 4,
    assign: 3,
    button1: 2,
    button2: 1,
    button3: 0,
};

// ---- State ----

DDJT1HID.decks = {};        // deck number → {ledName: on/off}
DDJT1HID.mixer = {};        // ledName → [on/off per deck 1..4]
DDJT1HID.fx = [{}, {}];     // per unit: ledName → on/off
DDJT1HID.sideDeck = [1, 2]; // deck currently shown on the left / right side
DDJT1HID.jog = {};          // deck number → {level, lastDistance, beats}
DDJT1HID.connections = [];
DDJT1HID.sendTimer = 0;
DDJT1HID.animationTimer = 0;

DDJT1HID.init = function(id, debugging) {
    DDJT1HID.debugging = debugging;
    for (let deck = 1; deck <= 4; deck++) {
        DDJT1HID.decks[deck] = {};
        DDJT1HID.jog[deck] = {level: 0, lastDistance: 0, beats: 0};
        DDJT1HID.connectDeck(deck);
    }
    if (DDJT1HID.jogLight === "pulse" || DDJT1HID.jogLight === "spin") {
        DDJT1HID.animationTimer = engine.beginTimer(25, DDJT1HID.animateJogLights);
    }
    DDJT1HID.blinkTimer = engine.beginTimer(280, DDJT1HID.blink);
    Object.keys(DDJT1HID.mixerLeds).forEach(function(name) {
        DDJT1HID.mixer[name] = [false, false, false, false];
    });
    DDJT1HID.connectMixer();
    DDJT1HID.connectFxUnit(1);
    DDJT1HID.connectFxUnit(2);

    DDJT1HID.connections.forEach(function(connection) {
        connection.trigger();
    });
    // Triggering also fired the focus connections; start out showing decks A and B.
    DDJT1HID.sideDeck = [1, 2];
    DDJT1HID.send();
};

DDJT1HID.shutdown = function() {
    if (DDJT1HID.sendTimer !== 0) {
        engine.stopTimer(DDJT1HID.sendTimer);
        DDJT1HID.sendTimer = 0;
    }
    if (DDJT1HID.animationTimer !== 0) {
        engine.stopTimer(DDJT1HID.animationTimer);
        DDJT1HID.animationTimer = 0;
    }
    if (DDJT1HID.blinkTimer !== 0) {
        engine.stopTimer(DDJT1HID.blinkTimer);
        DDJT1HID.blinkTimer = 0;
    }
    DDJT1HID.connections.forEach(function(connection) {
        connection.disconnect();
    });
    controller.sendOutputReport(DDJT1HID.reportId, DDJT1HID.newPacket().buffer, true);
};

DDJT1HID.incomingData = function(data, length) {
    if (DDJT1HID.logIncomingReports) {
        const bytes = new Uint8Array(data);
        const hex = [];
        for (let i = 0; i < length; i++) {
            hex.push(("0" + bytes[i].toString(16)).slice(-2));
        }
        console.log("DDJ-T1 HID in: " + hex.join(" "));
    }
};

// ---- Wiring Mixxx controls to LEDs ----

DDJT1HID.connect = function(group, key, callback) {
    const connection = engine.makeConnection(group, key, callback);
    if (connection) {
        DDJT1HID.connections.push(connection);
    } else {
        console.warn("DDJ-T1 HID lights: cannot connect to " + group + " " + key);
    }
};

DDJT1HID.connectDeck = function(deck) {
    const group = "[Channel" + deck + "]";
    const setLed = function(name) {
        return function(value) {
            DDJT1HID.decks[deck][name] = value > 0;
            DDJT1HID.scheduleSend();
        };
    };

    DDJT1HID.connect(group, "play_indicator", function(value) {
        DDJT1HID.decks[deck].play = value > 0;
        DDJT1HID.decks[deck].playStatus = value > 0;
        DDJT1HID.scheduleSend();
    });
    DDJT1HID.connect(group, "cue_indicator", setLed("cue"));
    DDJT1HID.connect(group, "loop_enabled", function(value) {
        DDJT1HID.decks[deck].loopIn = value > 0;
        DDJT1HID.decks[deck].loopOut = value > 0;
        DDJT1HID.decks[deck].loopActive = value > 0;
        DDJT1HID.scheduleSend();
    });
    DDJT1HID.connect(group, "keylock", setLed("keylock"));
    for (let i = 1; i <= 8; i++) {
        DDJT1HID.connect(group, "hotcue_" + i + "_status", setLed("hotcue" + i));
    }
    DDJT1HID.connect("[QuickEffectRack1_" + group + "]", "enabled", setLed("filterOn"));

    // Pad mode, as switched by the MIDI mapping (custom build deck controls): pad_mode says what the
    // pads do (for their lights), pad_page which of the mapping's pad modes it is, 1st to 6th, shown
    // on HOT CUE / MOVE (see panelLights).
    DDJT1HID.decks[deck].padMode = 0;
    DDJT1HID.decks[deck].padPage = 0;
    DDJT1HID.connect(group, "pad_mode", function(value) {
        DDJT1HID.decks[deck].padMode = value;
        DDJT1HID.panelChanged();
    });
    DDJT1HID.connect(group, "pad_page", function(value) {
        DDJT1HID.decks[deck].padPage = value;
        DDJT1HID.panelChanged();
    });
    // MODE lit while BWD / FWD move the loop (not a beat jump).
    DDJT1HID.connect(group, "move_mode", function(value) {
        DDJT1HID.decks[deck].moveMode = value > 0;
        DDJT1HID.scheduleSend();
    });

    // Anything you do on a deck's controls brings that deck to the front of its side.
    ["play", "cue_default", "rate", "jog", "scratch2_enable", "keylock", "beatloop_size",
        "loop_in", "loop_out", "reloop_toggle", "beats_translate_earlier", "beats_translate_later",
        "pad_mode", "pad_page", "move_mode", "beatjump_size", "loop_start_position", "loop_end_position",
    ].forEach(function(key) {
        DDJT1HID.connect(group, key, function() {
            DDJT1HID.focusDeck(deck);
        });
    });
    for (let i = 1; i <= 8; i++) {
        DDJT1HID.connect(group, "hotcue_" + i + "_activate", function() {
            DDJT1HID.focusDeck(deck);
        });
    }
};

DDJT1HID.connectMixer = function() {
    for (let deck = 1; deck <= 4; deck++) {
        const group = "[Channel" + deck + "]";
        const setLed = function(name) {
            return function(value) {
                DDJT1HID.mixer[name][deck - 1] = value > 0;
                DDJT1HID.scheduleSend();
            };
        };
        DDJT1HID.connect(group, "pfl", setLed("pfl"));
        DDJT1HID.connect(group, "sync_enabled", setLed("sync"));
        DDJT1HID.connect(group, "sync_leader", setLed("master"));
        DDJT1HID.connect("[EffectRack1_EffectUnit1]", "group_" + group + "_enable", setLed("fx1Assign"));
        DDJT1HID.connect("[EffectRack1_EffectUnit2]", "group_" + group + "_enable", setLed("fx2Assign"));
    }
};

DDJT1HID.connectFxUnit = function(unitNumber) {
    const unit = "[EffectRack1_EffectUnit" + unitNumber + "]";
    const leds = DDJT1HID.fx[unitNumber - 1];
    // Same meaning as the MIDI mapping: parameters shown = ADVANCED (single), hidden = CHAINED (easy).
    DDJT1HID.connect(unit, "show_parameters", function(value) {
        leds.singleMode = value > 0;
        leds.easyMode = !(value > 0);
        DDJT1HID.scheduleSend();
    });
    DDJT1HID.connect(unit, "enabled", function(value) {
        leds.assign = value > 0;
        DDJT1HID.scheduleSend();
    });
    for (let m = 1; m <= 3; m++) {
        DDJT1HID.connect("[EffectRack1_EffectUnit" + unitNumber + "_Effect" + m + "]", "enabled", function(value) {
            leds["button" + m] = value > 0;
            DDJT1HID.scheduleSend();
        });
    }
};

// HOT CUE / MOVE for each pad mode, by its place in the MIDI mapping's order (pad_page):
// [HOT CUE, MOVE], each "on", "blink" or "off".
DDJT1HID.panelPages = [
    ["on", "off"],      // 1st (hot cues by default)
    ["off", "on"],      // 2nd (move panel)
    ["blink", "off"],   // 3rd
    ["off", "blink"],   // 4th
    ["on", "on"],       // 5th
    ["blink", "blink"], // 6th
];
DDJT1HID.blinkOn = true;   // blinking lights: currently on
DDJT1HID.blinkTimer = 0;

// Whether HOT CUE (index 0) or MOVE (1) is lit for `state` right now.
DDJT1HID.panelLight = function(state, index) {
    const page = DDJT1HID.panelPages[Math.max(0, Math.min(5, state.padPage || 0))];
    return page[index] === "on" || (page[index] === "blink" && DDJT1HID.blinkOn);
};

DDJT1HID.anyPanelBlinking = function() {
    return DDJT1HID.sideDeck.some(function(deck) {
        const page = DDJT1HID.panelPages[Math.max(0, Math.min(5, DDJT1HID.decks[deck].padPage || 0))];
        return page[0] === "blink" || page[1] === "blink";
    });
};

// A pad mode changed: show it at once, and again a moment later, so the HOT CUE / MOVE lights end up
// right even if the controller lit them by itself when the button was pressed.
DDJT1HID.panelChanged = function() {
    DDJT1HID.send();
    engine.beginTimer(150, DDJT1HID.send, true);
};

// Blinking HOT CUE / MOVE lights (about twice a second), only sent while a shown deck needs it.
DDJT1HID.blink = function() {
    DDJT1HID.blinkOn = !DDJT1HID.blinkOn;
    if (DDJT1HID.anyPanelBlinking()) {
        DDJT1HID.send();
    }
};

DDJT1HID.focusDeck = function(deck) {
    const side = (deck - 1) % 2; // A/C → left, B/D → right
    if (DDJT1HID.sideDeck[side] !== deck) {
        DDJT1HID.sideDeck[side] = deck;
        DDJT1HID.scheduleSend();
    }
};

// ---- Jog wheel light animation ----

// Runs every 25 ms: works out the jog light level for the deck shown on each side from where the
// track is within its current beat (beat_distance goes 0 → 1 between two beats of the beat grid).
DDJT1HID.animateJogLights = function() {
    let changed = false;
    DDJT1HID.sideDeck.forEach(function(deck) {
        const group = "[Channel" + deck + "]";
        const jog = DDJT1HID.jog[deck];
        const distance = engine.getValue(group, "beat_distance");
        const playing = engine.getValue(group, "play") > 0;

        // Count beats so the spin can span several of them; a big backwards jump means a new beat began.
        if (distance < jog.lastDistance - 0.5) {
            jog.beats = (jog.beats + 1) % DDJT1HID.beatsPerSpin;
        } else if (distance > jog.lastDistance + 0.5) {
            jog.beats = (jog.beats + DDJT1HID.beatsPerSpin - 1) % DDJT1HID.beatsPerSpin;
        }
        jog.lastDistance = distance;

        let level = 0;
        if (playing && DDJT1HID.jogLight === "pulse") {
            // Full on the kick, fading out quickly so the beat stands out.
            const fade = 1 - distance;
            level = Math.round(15 * fade * fade * fade);
        } else if (playing && DDJT1HID.jogLight === "spin") {
            const turn = (jog.beats + distance) / DDJT1HID.beatsPerSpin;
            level = Math.floor(turn * 16) % 16;
        }
        if (level !== jog.level) {
            jog.level = level;
            changed = true;
        }
    });
    if (changed) {
        DDJT1HID.send();
    }
};

DDJT1HID.jogLevel = function(deck) {
    if (DDJT1HID.jogLight === "pulse" || DDJT1HID.jogLight === "spin") {
        return DDJT1HID.jog[deck].level;
    }
    return DDJT1HID.decks[deck].playStatus ? 15 : 0;
};

// ---- Building and sending the report ----

// An all-off LED packet.
DDJT1HID.newPacket = function() {
    const packet = new Uint8Array(DDJT1HID.packetLength);
    packet[0] = DDJT1HID.packetType;
    return packet;
};

DDJT1HID.setField = function(report, offset, bit, width, level) {
    const mask = ((1 << width) - 1) << bit;
    report[offset] = (report[offset] & ~mask) | ((level << bit) & mask);
};

DDJT1HID.ledLevel = function(width, on) {
    if (!on) {
        return 0;
    }
    const full = (1 << width) - 1;
    return Math.max(1, Math.round(full * DDJT1HID.brightness));
};

DDJT1HID.scheduleSend = function() {
    if (DDJT1HID.sendTimer === 0) {
        DDJT1HID.sendTimer = engine.beginTimer(15, function() {
            DDJT1HID.sendTimer = 0;
            DDJT1HID.send();
        }, true);
    }
};

DDJT1HID.send = function() {
    const report = DDJT1HID.newPacket();

    [0, 1].forEach(function(side) {
        const shift = side === 0 ? 0 : DDJT1HID.rightSideShift;
        const deck = DDJT1HID.sideDeck[side];
        const state = DDJT1HID.decks[deck];
        Object.keys(DDJT1HID.deckLeds).forEach(function(name) {
            const field = DDJT1HID.deckLeds[name];
            // The pads show hot cues, or on the move panel which of its buttons there are.
            let on = state[name];
            if (name === "cuePanel" || name === "movePanel") {
                on = DDJT1HID.panelLight(state, name === "cuePanel" ? 0 : 1);
            } else if (DDJT1HID.moveLeds.indexOf(name) >= 0) {
                on = state.padMode === 1 && (name !== "moveMode" || state.moveMode);
            } else if (name.indexOf("hotcue") === 0) {
                on = on && !(state.padMode > 0);
            }
            const level = name === "playStatus"
                ? DDJT1HID.jogLevel(deck)
                : DDJT1HID.ledLevel(field[2], on);
            DDJT1HID.setField(report, field[0] + shift, field[1], field[2], level);
        });
    });

    Object.keys(DDJT1HID.mixerLeds).forEach(function(name) {
        const offset = DDJT1HID.mixerLeds[name][0];
        const bits = DDJT1HID.mixerLeds[name][1];
        for (let i = 0; i < 4; i++) {
            DDJT1HID.setField(report, offset, bits[i], 1, DDJT1HID.mixer[name][i] ? 1 : 0);
        }
    });

    [0, 1].forEach(function(unit) {
        Object.keys(DDJT1HID.fxLeds).forEach(function(name) {
            DDJT1HID.setField(report, DDJT1HID.fxUnitOffsets[unit], DDJT1HID.fxLeds[name], 1,
                DDJT1HID.fx[unit][name] ? 1 : 0);
        });
    });

    controller.sendOutputReport(DDJT1HID.reportId, report.buffer);
};
