#pragma once

#include <QString>
#include <array>

#include "preferences/usersettings.h"
#include "visualizer/albumartpreset.h"
#include "visualizer/visualizerevents.h"
#include "visualizer/visualizerknobs.h"

/// Which channel faders can trigger a preset change.
enum class VisualizerFaderScope {
    LeftDecks = 0,  // decks 1 and 3
    AllDecks = 1,
    RightDecks = 2, // decks 2 and 4
};

/// Where the visualizer picture is shown ([Visualizer],placement).
enum class VisualizerPlacement {
    Window = 0,           // separate window
    AboveWaveforms = 1,
    BelowWaveforms = 2,   // between the waveforms and the decks
    BehindWaveforms = 3,  // live background of the waveforms
    AboveLibrary = 4,     // between the decks/effects and the library
};

/// What the visualizer shows ([Visualizer],source).
enum class VisualizerSource {
    Presets = 0,  // MilkDrop presets
    AlbumArt = 1, // presets built from the covers of the loaded tracks
    Both = 2,     // alternate between the two on every change
};

/// Whose covers the album art presets use.
enum class VisualizerArtDecks {
    Loudest = 0, // the deck you hear most
    Blend = 1,   // all decks you can hear, blended by how loud each one is
    Deck1 = 2,   // ... Deck1 + 3 = deck 4, whatever is playing
};
constexpr int kVisualizerArtDeckChoices = 6;

/// All visualizer preferences, stored in mixxx.cfg under [Visualizer].
struct VisualizerSettings {
    bool openOnStartup = false;

    // Presets
    QString presetPath;
    QString texturePath;
    bool shuffle = true;
    bool autoChange = true;       // change preset on a timer at all
    double presetDuration = 30.0; // seconds before projectM moves on by itself
    double softCutDuration = 3.0; // blend time between presets
    bool hardCutOnBeats = false;  // jump to a new preset on big beats
    double hardCutSensitivity = 2.0;

    // Album art (the source can also be changed with the [Visualizer],source control)
    int source = static_cast<int>(VisualizerSource::Presets);
    int artDecks = static_cast<int>(VisualizerArtDecks::Loudest);
    int artStyle = static_cast<int>(albumart::Style::Cover); // style shown first
    bool artCycleStyles = true; // preset changes step through the styles
    // Blend: weights follow the faders and crossfader every frame (smooth)
    // instead of in quarter steps with a new preset each time.
    bool artSmoothBlend = false;
    albumart::Params artParams;

    // Where it shows up (see VisualizerPlacement) and how
    int defaultPlacement = 0;      // VisualizerPlacement used when the visualizer is turned on
    bool showPresetName = true;    // preset name in the top-right corner when it changes
    bool alsoWindow = false;       // embedded placements: also open the separate window
    // Video output: a screen that shows only the picture, fullscreen (projector, HDMI).
    // Empty = off, "*" = any screen other than the one Mixxx is on, else the screen's name.
    QString outputScreen;
    bool outputShowPresetName = false;
    int embedHeightPerDeck = 90;   // panel height per playing deck (min. 2 decks)
    double backgroundBrightness = 0.5; // behind the waveforms, keep them readable

    // Mixer controls changing the picture (not the preset): VisualizerAspect per VisualizerKnob
    std::array<int, kVisualizerKnobCount> knobAspects = defaultKnobAspects();
    double lookStrength = 1.0; // master strength for all controls
    std::array<double, kVisualizerPictureAspectCount> aspectStrength = defaultAspectStrengths();
    // Mixer and controller events: VisualizerReaction per VisualizerEvent
    std::array<int, kVisualizerEventCount> eventReactions = defaultEventReactions();

    // Rendering
    int fps = 60;
    int meshQuality = 1; // index into kMeshSizes
    int renderScale = 100; // % of the view's pixels the picture is rendered at
    // Lower the resolution further by itself while a preset cannot hold the frame rate.
    bool autoResolution = true;

    // Switching triggers
    bool changeOnTrackLoad = true;
    bool changeOnVolumeMax = true;
    bool changeOnEqLow = false;
    bool changeOnEqMid = false;
    bool changeOnEqHigh = false;
    bool changeOnFader = false;
    VisualizerFaderScope faderScope = VisualizerFaderScope::AllDecks;
    double triggerCooldown = 2.0; // seconds between trigger-driven changes

    // Number of playing decks
    bool changeOnPlayingDecks = true;
    std::array<QString, 4> playingDeckFolders; // [0] = 1 deck ... [3] = 4 decks; empty = all presets

    static constexpr int kMeshSizeCount = 4;
    static const int kMeshSizes[kMeshSizeCount][2];

    static std::array<int, kVisualizerKnobCount> defaultKnobAspects() {
        std::array<int, kVisualizerKnobCount> aspects;
        for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
            aspects[knob] = static_cast<int>(visualizerKnobInfo(knob).defaultAspect);
        }
        return aspects;
    }

    static std::array<int, kVisualizerEventCount> defaultEventReactions() {
        std::array<int, kVisualizerEventCount> reactions;
        for (int event = 0; event < kVisualizerEventCount; ++event) {
            reactions[event] = static_cast<int>(visualizerEventInfo(event).defaultReaction);
        }
        return reactions;
    }

    static std::array<double, kVisualizerPictureAspectCount> defaultAspectStrengths() {
        std::array<double, kVisualizerPictureAspectCount> strengths;
        strengths.fill(1.0);
        return strengths;
    }

    static QString defaultPresetPath();
    static QString defaultTexturePath();

    static VisualizerSettings load(const UserSettingsPointer& pConfig);
    void save(const UserSettingsPointer& pConfig) const;
};
