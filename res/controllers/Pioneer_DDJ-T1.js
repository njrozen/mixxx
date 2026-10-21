var DDJ = new components.ComponentContainer();

DDJ.init = function (id, debugging) {
    DDJ.deckA = new DDJ.Deck(1, 0);
    DDJ.deckB = new DDJ.Deck(2, 1);
    DDJ.deckC = new DDJ.Deck(3, 2);
    DDJ.deckD = new DDJ.Deck(4, 3);
    DDJ.fx1 = new DDJ.FxUnit(1);
    DDJ.fx2 = new DDJ.FxUnit(2);


}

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
    this.loopInButton = new components.Button({
        midi: [0x90 + midiChannel, 0x10],
        group: channel,
        key: 'loop_in',
        type: components.Button.prototype.types.toggle,
        on: 0x7F,
        off: 0x00,
    });
    this.loopOutButton = new components.Button({
        midi: [0x90 + midiChannel, 0x11],
        group: channel,
        key: 'loop_out',
        type: components.Button.prototype.types.toggle,
        on: 0x7F,
        off: 0x00,
    });

    this.autoLoopLength = function (_, __, value, ___, ____) {
        const currentValue = engine.getParameter(channel, "beatloop_size");
        const nextValue = value < 0x40 ? currentValue * 2 : currentValue / 2;
        if (nextValue >= 0.03125 && nextValue <= 512) {
            engine.setParameter(channel, "beatloop_size", nextValue);
        }
    };

    // Tempo Range button: cycle the tempo slider range 6% -> 10% -> 16% -> 100%
    this.tempoRange = function (_, __, value, ___, ____) {
        if (value === 0) {
            return; // ignore button release
        }
        const ranges = [0.06, 0.10, 0.16, 1.0];
        const current = engine.getValue(channel, "rateRange");
        let next = ranges[0];
        for (let i = 0; i < ranges.length; i++) {
            if (ranges[i] > current + 0.001) {
                next = ranges[i];
                break;
            }
        }
        engine.setValue(channel, "rateRange", next);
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

    // DELETE button (0x2D, or 0x5E while SHIFT is held): hold it and press a hot cue pad to clear that hot cue
    this.deleteHeld = false;
    this.deleteButton = function (_, __, value, ___, ____) {
        deck.deleteHeld = value > 0;
        midi.sendShortMsg(status, 0x2D, value > 0 ? 0x7F : 0x00);
        midi.sendShortMsg(status, 0x5E, value > 0 ? 0x7F : 0x00);
    };

    // Hot cue pads: 1-4 unshifted, 5-8 with SHIFT (the controller sends different notes while SHIFT is held)
    this.pads = [];
    for (let i = 1; i <= 8; i++) {
        this.pads[i] = function (_, __, value, ___, ____) {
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

    // The pads are always in hot cue mode in this mapping, so light the HOT CUE indicator
    midi.sendShortMsg(status, 0x2C, 0x7F);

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
