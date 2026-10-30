#pragma once

#include <QCoreApplication>
#include <QString>
#include <atomic>

/// Things that happen on the mixer or the controller, each of which can make
/// the visualizer react (see VisualizerReaction). Chosen in the preferences.
enum class VisualizerEvent {
    ControllerButton = 0, // any button (or pad, knob...) on a controller sends a message
    FilterOn,             // a deck's filter (quick effect) switched on
    EffectOn,             // an effect or effect unit switched on
    HotCue,               // a hot cue pressed
    LoopOn,               // a loop starts
    Play,                 // a deck starts or stops playing
    Sync,                 // sync switched on
    Count
};
constexpr int kVisualizerEventCount = static_cast<int>(VisualizerEvent::Count);

/// What the visualizer does when an event happens. Kicks are short pushes
/// that fade out by themselves.
enum class VisualizerReaction {
    Nothing = 0,
    NextPreset,
    RandomPreset,
    Flash,        // brightness
    ZoomKick,
    SpinKick,     // rotation
    ColorKick,    // colour shift
    RippleKick,
    KaleidoscopeKick,
    Count
};
constexpr int kVisualizerReactionCount = static_cast<int>(VisualizerReaction::Count);

struct VisualizerEventInfo {
    const char* configId;
    const char* label;
    VisualizerReaction defaultReaction;
};

inline const VisualizerEventInfo& visualizerEventInfo(int event) {
    static const VisualizerEventInfo kEvents[kVisualizerEventCount] = {
            {"ControllerButton", QT_TRANSLATE_NOOP("Visualizer", "Any controller button or knob"), VisualizerReaction::Nothing},
            {"FilterOn", QT_TRANSLATE_NOOP("Visualizer", "Filter switched on"), VisualizerReaction::Nothing},
            {"EffectOn", QT_TRANSLATE_NOOP("Visualizer", "Effect switched on"), VisualizerReaction::Nothing},
            {"HotCue", QT_TRANSLATE_NOOP("Visualizer", "Hot cue pressed"), VisualizerReaction::Nothing},
            {"LoopOn", QT_TRANSLATE_NOOP("Visualizer", "Loop switched on"), VisualizerReaction::Nothing},
            {"Play", QT_TRANSLATE_NOOP("Visualizer", "Play / pause"), VisualizerReaction::Nothing},
            {"Sync", QT_TRANSLATE_NOOP("Visualizer", "Sync switched on"), VisualizerReaction::Nothing},
    };
    return kEvents[event];
}

inline QString visualizerReactionName(int reaction) {
    static const char* kNames[kVisualizerReactionCount] = {
            QT_TRANSLATE_NOOP("Visualizer", "Nothing"),
            QT_TRANSLATE_NOOP("Visualizer", "Next preset / style"),
            QT_TRANSLATE_NOOP("Visualizer", "Random preset / style"),
            QT_TRANSLATE_NOOP("Visualizer", "Flash"),
            QT_TRANSLATE_NOOP("Visualizer", "Zoom kick"),
            QT_TRANSLATE_NOOP("Visualizer", "Spin kick"),
            QT_TRANSLATE_NOOP("Visualizer", "Colour kick"),
            QT_TRANSLATE_NOOP("Visualizer", "Ripple kick"),
            QT_TRANSLATE_NOOP("Visualizer", "Kaleidoscope kick"),
    };
    return QCoreApplication::translate("Visualizer", kNames[reaction]);
}

namespace visualizer {

/// Counts messages from controllers (any thread); the visualizer reads it
/// once per frame for VisualizerEvent::ControllerButton.
inline std::atomic<unsigned int> controllerInputCount{0};

inline void noteControllerInput() {
    controllerInputCount.fetch_add(1, std::memory_order_relaxed);
}

} // namespace visualizer
