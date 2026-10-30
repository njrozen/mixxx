#pragma once

#include <QCoreApplication>
#include <QString>

/// A property of the picture that a mixer control can drive.
enum class VisualizerAspect {
    Nothing = 0,
    Zoom,          // in / out
    Rotation,      // turns the whole picture
    Swirl,         // twists around the centre (direction follows the knob)
    Ripple,        // wobbly water-like distortion
    Kaleidoscope,  // mirrored slices, more slices further up
    ColorShift,    // rotates the colours around the colour wheel
    ColorStrength, // grey ... normal ... vivid
    Brightness,
    Reactivity, // how strongly the picture reacts to the music
    // Strength aspects: scale how strongly other controls change the picture.
    OverallStrength, // all controls
    Fx1Strength,     // the FX1 effect knobs
    Fx2Strength,     // the FX2 effect knobs
    Count
};

/// Aspects up to here change the picture directly (and have their own strength).
constexpr int kVisualizerPictureAspectCount = static_cast<int>(VisualizerAspect::OverallStrength);

/// The mixer controls that can drive the picture (as on the DDJ-T1).
enum class VisualizerKnob {
    EqLow = 0,
    EqMid,
    EqHigh,
    FilterLeft,  // filter knob of decks 1/3 (only while the filter is on)
    FilterRight, // filter knob of decks 2/4
    Fx1Knob1,    // effect knobs: only while that effect is on and the
    Fx1Knob2,    // unit is applied to a playing deck
    Fx1Knob3,
    Fx2Knob1,
    Fx2Knob2,
    Fx2Knob3,
    Fx1DryWet, // only while the unit is applied to a playing deck
    Fx2DryWet,
    TempoLeft, // tempo slider of decks 1/3
    TempoRight,
    JogLeft,    // jog wheel spin (decks 1/3), signed: faster spin = more
    JogRight,   // jog wheel spin (decks 2/4)
    Crossfader, // -1 (left) .. +1 (right)
    Count
};

constexpr int kVisualizerAspectCount = static_cast<int>(VisualizerAspect::Count);
constexpr int kVisualizerKnobCount = static_cast<int>(VisualizerKnob::Count);

struct VisualizerKnobInfo {
    const char* configId;
    const char* label;
    VisualizerAspect defaultAspect;
};

inline const VisualizerKnobInfo& visualizerKnobInfo(int knob) {
    // Defaults: the dry/wet knobs scale their own unit's effect knobs.
    static const VisualizerKnobInfo kKnobs[kVisualizerKnobCount] = {
            {"EqLow", QT_TRANSLATE_NOOP("Visualizer", "EQ LOW"), VisualizerAspect::Zoom},
            {"EqMid", QT_TRANSLATE_NOOP("Visualizer", "EQ MID"), VisualizerAspect::ColorStrength},
            {"EqHigh", QT_TRANSLATE_NOOP("Visualizer", "EQ HIGH"), VisualizerAspect::Brightness},
            {"FilterLeft", QT_TRANSLATE_NOOP("Visualizer", "Filter, left (decks 1/3)"), VisualizerAspect::ColorShift},
            {"FilterRight", QT_TRANSLATE_NOOP("Visualizer", "Filter, right (decks 2/4)"), VisualizerAspect::ColorShift},
            {"Fx1Knob1", QT_TRANSLATE_NOOP("Visualizer", "FX1 effect knob 1"), VisualizerAspect::Swirl},
            {"Fx1Knob2", QT_TRANSLATE_NOOP("Visualizer", "FX1 effect knob 2"), VisualizerAspect::Ripple},
            {"Fx1Knob3", QT_TRANSLATE_NOOP("Visualizer", "FX1 effect knob 3"), VisualizerAspect::Kaleidoscope},
            {"Fx2Knob1", QT_TRANSLATE_NOOP("Visualizer", "FX2 effect knob 1"), VisualizerAspect::Swirl},
            {"Fx2Knob2", QT_TRANSLATE_NOOP("Visualizer", "FX2 effect knob 2"), VisualizerAspect::Ripple},
            {"Fx2Knob3", QT_TRANSLATE_NOOP("Visualizer", "FX2 effect knob 3"), VisualizerAspect::Kaleidoscope},
            {"Fx1DryWet", QT_TRANSLATE_NOOP("Visualizer", "FX1 dry/wet"), VisualizerAspect::Fx1Strength},
            {"Fx2DryWet", QT_TRANSLATE_NOOP("Visualizer", "FX2 dry/wet"), VisualizerAspect::Fx2Strength},
            {"TempoLeft", QT_TRANSLATE_NOOP("Visualizer", "Tempo slider, left (decks 1/3)"), VisualizerAspect::Nothing},
            {"TempoRight", QT_TRANSLATE_NOOP("Visualizer", "Tempo slider, right (decks 2/4)"), VisualizerAspect::Nothing},
            {"JogLeft", QT_TRANSLATE_NOOP("Visualizer", "Jog wheel spin, left (decks 1/3)"), VisualizerAspect::Nothing},
            {"JogRight", QT_TRANSLATE_NOOP("Visualizer", "Jog wheel spin, right (decks 2/4)"), VisualizerAspect::Nothing},
            {"Crossfader", QT_TRANSLATE_NOOP("Visualizer", "Crossfader"), VisualizerAspect::Nothing},
    };
    return kKnobs[knob];
}

inline QString visualizerAspectName(int aspect) {
    static const char* kNames[kVisualizerAspectCount] = {
            QT_TRANSLATE_NOOP("Visualizer", "Nothing"),
            QT_TRANSLATE_NOOP("Visualizer", "Zoom"),
            QT_TRANSLATE_NOOP("Visualizer", "Rotation"),
            QT_TRANSLATE_NOOP("Visualizer", "Swirl"),
            QT_TRANSLATE_NOOP("Visualizer", "Ripple"),
            QT_TRANSLATE_NOOP("Visualizer", "Kaleidoscope"),
            QT_TRANSLATE_NOOP("Visualizer", "Colour shift"),
            QT_TRANSLATE_NOOP("Visualizer", "Colour strength"),
            QT_TRANSLATE_NOOP("Visualizer", "Brightness"),
            QT_TRANSLATE_NOOP("Visualizer", "Reactivity"),
            QT_TRANSLATE_NOOP("Visualizer", "Overall strength"),
            QT_TRANSLATE_NOOP("Visualizer", "FX1 strength"),
            QT_TRANSLATE_NOOP("Visualizer", "FX2 strength"),
    };
    return QCoreApplication::translate("Visualizer", kNames[aspect]);
}
