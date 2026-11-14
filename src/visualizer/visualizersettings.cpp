#include "visualizer/visualizersettings.h"

#include <QCoreApplication>
#include <QDir>

namespace {

const QString kGroup = QStringLiteral("[Visualizer]");

ConfigKey key(const char* item) {
    return ConfigKey(kGroup, QString::fromLatin1(item));
}

ConfigKey artParamKey(albumart::Param param) {
    return ConfigKey(kGroup, QStringLiteral("Art_") + QString::fromLatin1(albumart::paramInfo(param).id));
}

// Where the bundled preset packs live: next to mixxx.exe in an installed
// build, otherwise in the development checkout.
QString findBundledDir(const QString& name) {
    const QString besideExe = QDir(QCoreApplication::applicationDirPath())
                                      .filePath(QStringLiteral("visualizer/") + name);
    if (QDir(besideExe).exists()) {
        return besideExe;
    }
    return QStringLiteral("C:/mixxx-dev/deps/presets/") + name;
}

} // namespace

const int VisualizerSettings::kMeshSizes[kMeshSizeCount][2] = {
        {48, 32},
        {64, 48},
        {96, 72},
        {128, 96},
};

QString VisualizerSettings::defaultPresetPath() {
    return findBundledDir(QStringLiteral("cream-of-the-crop"));
}

QString VisualizerSettings::defaultTexturePath() {
    return findBundledDir(QStringLiteral("textures"));
}

VisualizerSettings VisualizerSettings::load(const UserSettingsPointer& pConfig) {
    VisualizerSettings s;
    s.openOnStartup = pConfig->getValue(key("OpenOnStartup"), s.openOnStartup);
    s.presetPath = pConfig->getValue(key("PresetPath"), defaultPresetPath());
    s.texturePath = pConfig->getValue(key("TexturePath"), defaultTexturePath());
    s.shuffle = pConfig->getValue(key("Shuffle"), s.shuffle);
    s.autoChange = pConfig->getValue(key("AutoChange"), s.autoChange);
    s.alsoWindow = pConfig->getValue(key("AlsoWindow"), s.alsoWindow);
    s.outputScreen = pConfig->getValue(key("OutputScreen"), s.outputScreen);
    s.outputShowPresetName = pConfig->getValue(key("OutputShowPresetName"), s.outputShowPresetName);
    // Until a default view is saved, keep the view that was last used.
    const int lastView = qRound(pConfig->getValue(key("placement"), 0.0));
    s.defaultPlacement = qBound(0, pConfig->getValue(key("DefaultPlacement"), lastView), 4);
    s.showPresetName = pConfig->getValue(key("ShowPresetName"), s.showPresetName);
    for (int aspect = 1; aspect < kVisualizerPictureAspectCount; ++aspect) {
        s.aspectStrength[aspect] = qBound(0.0,
                pConfig->getValue(ConfigKey(kGroup, QStringLiteral("AspectStrength_%1").arg(aspect)),
                        s.aspectStrength[aspect]),
                3.0);
    }
    s.embedHeightPerDeck = qBound(30, pConfig->getValue(key("EmbedHeightPerDeck"), s.embedHeightPerDeck), 600);
    s.backgroundBrightness = qBound(0.05, pConfig->getValue(key("BackgroundBrightness"), s.backgroundBrightness), 1.0);
    for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
        const ConfigKey knobKey(kGroup,
                QStringLiteral("KnobAspect_") + QString::fromLatin1(visualizerKnobInfo(knob).configId));
        s.knobAspects[knob] = qBound(0,
                pConfig->getValue(knobKey, s.knobAspects[knob]),
                kVisualizerAspectCount - 1);
    }
    s.lookStrength = qBound(0.0, pConfig->getValue(key("LookStrength"), s.lookStrength), 2.0);
    s.presetDuration = pConfig->getValue(key("PresetDuration"), s.presetDuration);
    s.softCutDuration = pConfig->getValue(key("SoftCutDuration"), s.softCutDuration);
    s.hardCutOnBeats = pConfig->getValue(key("HardCutOnBeats"), s.hardCutOnBeats);
    s.hardCutSensitivity = pConfig->getValue(key("HardCutSensitivity"), s.hardCutSensitivity);
    s.source = qBound(0, pConfig->getValue(key("Source"), s.source), 2);
    s.artDecks = qBound(0, pConfig->getValue(key("ArtDecks"), s.artDecks), kVisualizerArtDeckChoices - 1);
    s.artStyle = qBound(0, pConfig->getValue(key("ArtStyle"), s.artStyle), albumart::kStyleCount - 1);
    s.artCycleStyles = pConfig->getValue(key("ArtCycleStyles"), s.artCycleStyles);
    s.artSmoothBlend = pConfig->getValue(key("ArtSmoothBlend"), s.artSmoothBlend);
    s.renderScale = qBound(25, pConfig->getValue(key("RenderScale"), s.renderScale), 100);
    s.autoResolution = pConfig->getValue(key("AutoResolution"), s.autoResolution);
    for (int event = 0; event < kVisualizerEventCount; ++event) {
        const ConfigKey eventKey(kGroup,
                QStringLiteral("EventReaction_") + QString::fromLatin1(visualizerEventInfo(event).configId));
        s.eventReactions[event] = qBound(0,
                pConfig->getValue(eventKey, s.eventReactions[event]),
                kVisualizerReactionCount - 1);
    }
    s.artParams.fineBands = pConfig->getValue(key("ArtFineBands"), s.artParams.fineBands);
    for (int i = 0; i < albumart::kParamCount; ++i) {
        const auto param = static_cast<albumart::Param>(i);
        s.artParams.set(param,
                static_cast<float>(pConfig->getValue(artParamKey(param),
                        static_cast<double>(s.artParams.get(param)))));
    }
    s.fps = pConfig->getValue(key("Fps"), s.fps);
    s.meshQuality = qBound(0, pConfig->getValue(key("MeshQuality"), s.meshQuality), kMeshSizeCount - 1);
    s.changeOnTrackLoad = pConfig->getValue(key("ChangeOnTrackLoad"), s.changeOnTrackLoad);
    s.changeOnVolumeMax = pConfig->getValue(key("ChangeOnVolumeMax"), s.changeOnVolumeMax);
    s.changeOnEqLow = pConfig->getValue(key("ChangeOnEqLow"), s.changeOnEqLow);
    s.changeOnEqMid = pConfig->getValue(key("ChangeOnEqMid"), s.changeOnEqMid);
    s.changeOnEqHigh = pConfig->getValue(key("ChangeOnEqHigh"), s.changeOnEqHigh);
    s.changeOnFader = pConfig->getValue(key("ChangeOnFader"), s.changeOnFader);
    s.faderScope = static_cast<VisualizerFaderScope>(qBound(0,
            pConfig->getValue(key("FaderScope"), static_cast<int>(s.faderScope)),
            2));
    s.triggerCooldown = pConfig->getValue(key("TriggerCooldown"), s.triggerCooldown);
    s.changeOnPlayingDecks = pConfig->getValue(key("ChangeOnPlayingDecks"), s.changeOnPlayingDecks);
    for (int i = 0; i < 4; ++i) {
        s.playingDeckFolders[i] = pConfig->getValue(
                ConfigKey(kGroup, QStringLiteral("PresetsFor%1Decks").arg(i + 1)),
                QString());
    }
    return s;
}

void VisualizerSettings::save(const UserSettingsPointer& pConfig) const {
    pConfig->setValue(key("OpenOnStartup"), openOnStartup);
    pConfig->setValue(key("PresetPath"), presetPath);
    pConfig->setValue(key("TexturePath"), texturePath);
    pConfig->setValue(key("Shuffle"), shuffle);
    pConfig->setValue(key("AutoChange"), autoChange);
    pConfig->setValue(key("AlsoWindow"), alsoWindow);
    pConfig->setValue(key("OutputScreen"), outputScreen);
    pConfig->setValue(key("OutputShowPresetName"), outputShowPresetName);
    pConfig->setValue(key("DefaultPlacement"), defaultPlacement);
    pConfig->setValue(key("ShowPresetName"), showPresetName);
    for (int aspect = 1; aspect < kVisualizerPictureAspectCount; ++aspect) {
        pConfig->setValue(ConfigKey(kGroup, QStringLiteral("AspectStrength_%1").arg(aspect)),
                aspectStrength[aspect]);
    }
    pConfig->setValue(key("EmbedHeightPerDeck"), embedHeightPerDeck);
    pConfig->setValue(key("BackgroundBrightness"), backgroundBrightness);
    for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
        pConfig->setValue(ConfigKey(kGroup,
                                  QStringLiteral("KnobAspect_") +
                                          QString::fromLatin1(visualizerKnobInfo(knob).configId)),
                knobAspects[knob]);
    }
    pConfig->setValue(key("LookStrength"), lookStrength);
    pConfig->setValue(key("PresetDuration"), presetDuration);
    pConfig->setValue(key("SoftCutDuration"), softCutDuration);
    pConfig->setValue(key("HardCutOnBeats"), hardCutOnBeats);
    pConfig->setValue(key("HardCutSensitivity"), hardCutSensitivity);
    pConfig->setValue(key("Source"), source);
    pConfig->setValue(key("ArtDecks"), artDecks);
    pConfig->setValue(key("ArtStyle"), artStyle);
    pConfig->setValue(key("ArtCycleStyles"), artCycleStyles);
    pConfig->setValue(key("ArtSmoothBlend"), artSmoothBlend);
    pConfig->setValue(key("RenderScale"), renderScale);
    pConfig->setValue(key("AutoResolution"), autoResolution);
    for (int event = 0; event < kVisualizerEventCount; ++event) {
        pConfig->setValue(ConfigKey(kGroup,
                                  QStringLiteral("EventReaction_") +
                                          QString::fromLatin1(visualizerEventInfo(event).configId)),
                eventReactions[event]);
    }
    pConfig->setValue(key("ArtFineBands"), artParams.fineBands);
    for (int i = 0; i < albumart::kParamCount; ++i) {
        const auto param = static_cast<albumart::Param>(i);
        pConfig->setValue(artParamKey(param), static_cast<double>(artParams.get(param)));
    }
    pConfig->setValue(key("Fps"), fps);
    pConfig->setValue(key("MeshQuality"), meshQuality);
    pConfig->setValue(key("ChangeOnTrackLoad"), changeOnTrackLoad);
    pConfig->setValue(key("ChangeOnVolumeMax"), changeOnVolumeMax);
    pConfig->setValue(key("ChangeOnEqLow"), changeOnEqLow);
    pConfig->setValue(key("ChangeOnEqMid"), changeOnEqMid);
    pConfig->setValue(key("ChangeOnEqHigh"), changeOnEqHigh);
    pConfig->setValue(key("ChangeOnFader"), changeOnFader);
    pConfig->setValue(key("FaderScope"), static_cast<int>(faderScope));
    pConfig->setValue(key("TriggerCooldown"), triggerCooldown);
    pConfig->setValue(key("ChangeOnPlayingDecks"), changeOnPlayingDecks);
    for (int i = 0; i < 4; ++i) {
        pConfig->setValue(ConfigKey(kGroup, QStringLiteral("PresetsFor%1Decks").arg(i + 1)),
                playingDeckFolders[i]);
    }
}
