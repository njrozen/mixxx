#include "preferences/dialog/dlgprefvisualizer.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include "control/controlproxy.h"
#include "moc_dlgprefvisualizer.cpp"
#include "visualizer/visualizermanager.h"

namespace {

const int kFpsChoices[] = {30, 60, 90, 120};

QDoubleSpinBox* makeSeconds(double min, double max, double step) {
    auto* pSpin = new QDoubleSpinBox();
    pSpin->setRange(min, max);
    pSpin->setSingleStep(step);
    pSpin->setDecimals(1);
    pSpin->setSuffix(QObject::tr(" s"));
    return pSpin;
}

} // namespace

DlgPrefVisualizer::DlgPrefVisualizer(QWidget* pParent, UserSettingsPointer pConfig)
        : DlgPreferencePage(pParent),
          m_pConfig(pConfig),
          m_pReactivity(new ControlProxy(QStringLiteral("[Visualizer]"),
                  QStringLiteral("reactivity"),
                  this,
                  ControlFlag::NoAssertIfMissing)),
          m_pLock(new ControlProxy(QStringLiteral("[Visualizer]"),
                  QStringLiteral("lock"),
                  this,
                  ControlFlag::NoAssertIfMissing)),
          m_pPlacement(new ControlProxy(QStringLiteral("[Visualizer]"),
                  QStringLiteral("placement"),
                  this,
                  ControlFlag::NoAssertIfMissing)) {
    auto* pPage = new QVBoxLayout(this);

    m_pOpenOnStartup = new QCheckBox(tr("Open the visualizer when Mixxx starts"));
    pPage->addWidget(m_pOpenOnStartup);

    // ---- Where it appears ----
    auto* pWhereBox = new QGroupBox(tr("Where the visualizer appears"));
    auto* pWhere = new QFormLayout(pWhereBox);
    m_pPlacementBox = new QComboBox();
    m_pPlacementBox->addItem(tr("In its own window"), static_cast<int>(VisualizerPlacement::Window));
    m_pPlacementBox->addItem(tr("Above the waveforms"), static_cast<int>(VisualizerPlacement::AboveWaveforms));
    m_pPlacementBox->addItem(tr("Below the waveforms (above the decks)"), static_cast<int>(VisualizerPlacement::BelowWaveforms));
    m_pPlacementBox->addItem(tr("Behind the waveforms (live background)"), static_cast<int>(VisualizerPlacement::BehindWaveforms));
    m_pPlacementBox->addItem(tr("Above the library (below the decks and effects)"), static_cast<int>(VisualizerPlacement::AboveLibrary));
    m_pPlacementBox->setToolTip(tr("The view used whenever the visualizer is turned on. "
                                   "Right-click the VISUALIZER button to switch views while it runs."));
    pWhere->addRow(tr("Default view (when turned on)"), m_pPlacementBox);
    m_pShowPresetName = new QCheckBox(tr("Show the preset name in the top-right corner when it changes"));
    pWhere->addRow(QString(), m_pShowPresetName);
    m_pAlsoWindow = new QCheckBox(tr("Also open its own window (e.g. fullscreen on a projector or second screen)"));
    pWhere->addRow(QString(), m_pAlsoWindow);
    m_pOutputScreen = new QComboBox();
    m_pOutputScreen->setToolTip(tr("A screen that shows only the visualizer, fullscreen: a projector, TV or "
                                   "second monitor on HDMI. Mixxx itself stays on your own screen with the "
                                   "waveforms and the library. It starts by itself when that screen is "
                                   "connected and the visualizer is on."));
    pWhere->addRow(tr("Video output (visualizer only)"), m_pOutputScreen);
    m_pOutputShowPresetName = new QCheckBox(tr("Show the preset name on the video output too"));
    pWhere->addRow(QString(), m_pOutputShowPresetName);
    m_pEmbedHeight = new QSpinBox();
    m_pEmbedHeight->setRange(30, 600);
    m_pEmbedHeight->setSingleStep(10);
    m_pEmbedHeight->setSuffix(tr(" px per playing deck"));
    m_pEmbedHeight->setToolTip(tr("In the Mixxx window the panel grows with the number of playing decks (2, 3 or 4)."));
    pWhere->addRow(tr("Panel height"), m_pEmbedHeight);
    m_pBackgroundBrightness = new QSlider(Qt::Horizontal);
    m_pBackgroundBrightness->setRange(5, 100);
    m_pBackgroundBrightness->setToolTip(tr("Behind the waveforms: lower keeps the waveforms easier to read."));
    pWhere->addRow(tr("Background brightness"), m_pBackgroundBrightness);
    pPage->addWidget(pWhereBox);

    // ---- Presets ----
    auto* pPresetsBox = new QGroupBox(tr("Presets (MilkDrop .milk / projectM .prjm)"));
    auto* pPresets = new QFormLayout(pPresetsBox);
    m_pPresetPath = addFolderRow(pPresets, tr("Preset folder"), QString());
    m_pPresetCount = new QLabel();
    pPresets->addRow(QString(), m_pPresetCount);
    connect(m_pPresetPath, &QLineEdit::editingFinished, this, &DlgPrefVisualizer::updatePresetCount);
    m_pTexturePath = addFolderRow(pPresets, tr("Texture folder"), QString());

    m_pShuffle = new QCheckBox(tr("Shuffle (pick presets at random)"));
    pPresets->addRow(QString(), m_pShuffle);
    m_pLockPreset = new QCheckBox(tr("Lock the current preset (never change automatically)"));
    pPresets->addRow(QString(), m_pLockPreset);

    m_pAutoChange = new QCheckBox(tr("Change preset automatically every"));
    m_pPresetDuration = makeSeconds(5, 600, 5);
    connect(m_pAutoChange, &QCheckBox::toggled, m_pPresetDuration, &QWidget::setEnabled);
    auto* pAutoRow = new QHBoxLayout();
    pAutoRow->addWidget(m_pAutoChange);
    pAutoRow->addWidget(m_pPresetDuration);
    pAutoRow->addStretch();
    pPresets->addRow(QString(), pAutoRow);
    m_pSoftCut = makeSeconds(0, 30, 0.5);
    pPresets->addRow(tr("Blend between presets for"), m_pSoftCut);
    m_pHardCut = new QCheckBox(tr("Jump to a new preset on big beats (hard cuts)"));
    m_pHardCutSensitivity = new QDoubleSpinBox();
    m_pHardCutSensitivity->setRange(0.1, 10.0);
    m_pHardCutSensitivity->setSingleStep(0.1);
    m_pHardCutSensitivity->setToolTip(tr("Lower = more hard cuts"));
    auto* pHardCutRow = new QHBoxLayout();
    pHardCutRow->addWidget(m_pHardCut);
    pHardCutRow->addWidget(new QLabel(tr("threshold")));
    pHardCutRow->addWidget(m_pHardCutSensitivity);
    pHardCutRow->addStretch();
    pPresets->addRow(QString(), pHardCutRow);
    pPage->addWidget(pPresetsBox);

    // ---- Album art ----
    auto* pArtBox = new QGroupBox(tr("Album art"));
    auto* pArt = new QFormLayout(pArtBox);
    auto* pArtHelp = new QLabel(
            tr("Instead of (or as well as) the presets, the visualizer can build its picture from "
               "the covers of the loaded tracks. It still reacts to the music like a preset, and "
               "follows the decks: load another track or move the faders and the picture changes with them."));
    pArtHelp->setWordWrap(true);
    pArt->addRow(pArtHelp);
    m_pSource = new QComboBox();
    m_pSource->addItem(tr("MilkDrop presets"), static_cast<int>(VisualizerSource::Presets));
    m_pSource->addItem(tr("Album art of the loaded tracks"), static_cast<int>(VisualizerSource::AlbumArt));
    m_pSource->addItem(tr("Both, taking turns at every change"), static_cast<int>(VisualizerSource::Both));
    m_pSource->setToolTip(tr("Tracks without a cover: the presets are shown until there is one."));
    pArt->addRow(tr("Show"), m_pSource);
    m_pArtDecks = new QComboBox();
    m_pArtDecks->addItem(tr("The deck you hear most"), static_cast<int>(VisualizerArtDecks::Loudest));
    m_pArtDecks->addItem(tr("Blend the covers of all decks you hear (by volume and crossfader)"),
            static_cast<int>(VisualizerArtDecks::Blend));
    for (int deck = 0; deck < 4; ++deck) {
        m_pArtDecks->addItem(tr("Always deck %1").arg(deck + 1),
                static_cast<int>(VisualizerArtDecks::Deck1) + deck);
    }
    pArt->addRow(tr("Covers from"), m_pArtDecks);
    m_pArtStyle = new QComboBox();
    m_pArtStyle->addItem(tr("Cover: in the middle, pulsing, with glow and trails"));
    m_pArtStyle->addItem(tr("Melt: fills the screen and melts with the music"));
    m_pArtStyle->addItem(tr("Kaleidoscope: mirrored slices of the cover"));
    m_pArtStyle->addItem(tr("Tunnel: the cover lines a tunnel"));
    m_pArtStyle->addItem(tr("Living photo: the picture itself bulges, ripples and glitches with the music"));
    pArt->addRow(tr("Style"), m_pArtStyle);
    m_pArtCycleStyles = new QCheckBox(
            tr("Lock the style: preset changes keep it, the covers still follow and blend the decks"));
    m_pArtCycleStyles->setToolTip(tr("Off: next / previous / random preset and timed changes step "
                                     "through the styles. Controllers: [Visualizer],art_style_lock."));
    pArt->addRow(QString(), m_pArtCycleStyles);
    m_pArtSmoothBlend = new QCheckBox(
            tr("Smooth blend: covers fade with the channel faders and crossfader as you move them"));
    m_pArtSmoothBlend->setToolTip(tr("For \"Blend the covers\". Off: the blend changes in steps, "
                                     "each a new preset (a short crossfade)."));
    pArt->addRow(QString(), m_pArtSmoothBlend);
    m_pArtBands = new QComboBox();
    m_pArtBands->addItem(tr("3 bands: lows, mids and highs"));
    m_pArtBands->addItem(tr("16 bands: finer, each part follows its own frequencies"));
    m_pArtBands->setToolTip(tr("For every album art style. The MilkDrop presets always use lows, mids and highs: "
                               "they are written for those three."));
    pArt->addRow(tr("Frequency detail"), m_pArtBands);
    for (int i = 0; i < albumart::kParamCount; ++i) {
        const albumart::ParamInfo& info = albumart::paramInfo(static_cast<albumart::Param>(i));
        // 0..100 % of the parameter's range.
        auto* pSlider = new QSlider(Qt::Horizontal);
        pSlider->setRange(0, 100);
        auto* pValue = new QLabel();
        pValue->setMinimumWidth(40);
        connect(pSlider, &QSlider::valueChanged, pValue, [pValue, info](int value) {
            const double v = info.min + (info.max - info.min) * value / 100.0;
            pValue->setText(QString::number(v, 'f', info.max > 4 ? 0 : 2));
        });
        auto* pRow = new QHBoxLayout();
        pRow->addWidget(pSlider);
        pRow->addWidget(pValue);
        m_artParams[i] = pSlider;
        pArt->addRow(QCoreApplication::translate("Visualizer", info.label), pRow);
    }
    pPage->addWidget(pArtBox);

    // ---- Look & reactivity ----
    auto* pLookBox = new QGroupBox(tr("Reactivity and quality"));
    auto* pLook = new QFormLayout(pLookBox);
    m_pReactivitySlider = new QSlider(Qt::Horizontal);
    m_pReactivitySlider->setRange(0, 300);
    m_pReactivityLabel = new QLabel();
    m_pReactivityLabel->setMinimumWidth(40);
    connect(m_pReactivitySlider, &QSlider::valueChanged, this, [this](int value) {
        m_pReactivityLabel->setText(QStringLiteral("%1%").arg(value));
    });
    auto* pReactivityRow = new QHBoxLayout();
    pReactivityRow->addWidget(m_pReactivitySlider);
    pReactivityRow->addWidget(m_pReactivityLabel);
    pLook->addRow(tr("Reactivity"), pReactivityRow);
    m_pFps = new QComboBox();
    for (int fps : kFpsChoices) {
        m_pFps->addItem(tr("%1 fps").arg(fps), fps);
    }
    pLook->addRow(tr("Frame rate"), m_pFps);
    m_pQuality = new QComboBox();
    m_pQuality->addItems({tr("Low (fastest)"), tr("Normal"), tr("High"), tr("Very high (needs a strong GPU)")});
    pLook->addRow(tr("Detail"), m_pQuality);
    m_pRenderScale = new QComboBox();
    for (const int percent : {100, 75, 50, 35}) {
        m_pRenderScale->addItem(percent == 100 ? tr("Full (sharpest)") : tr("%1% (lighter on the GPU)").arg(percent), percent);
    }
    m_pRenderScale->setToolTip(tr("The picture is drawn at this share of the screen's pixels, then scaled up. "
                                  "Lower it if Mixxx stutters with the visualizer on."));
    pLook->addRow(tr("Resolution"), m_pRenderScale);
    m_pAutoResolution = new QCheckBox(tr("Lower it automatically when a preset is too heavy to stay smooth"));
    m_pAutoResolution->setToolTip(tr("Some presets are far heavier on the graphics card than others. "
                                     "With this on, the picture gets a little softer for those instead of stuttering, "
                                     "and sharp again when there is room."));
    pLook->addRow(QString(), m_pAutoResolution);
    pPage->addWidget(pLookBox);

    // ---- Mixer controls changing the picture ----
    auto* pKnobsBox = new QGroupBox(tr("Mixer controls change the picture (not the preset)"));
    auto* pKnobs = new QFormLayout(pKnobsBox);
    auto* pKnobsHelp = new QLabel(
            tr("Choose what each control changes. Several controls can change the same thing; "
               "their effects add up. Filters only count while the filter is on, effect knobs "
               "and dry/wet only while that effect is on and applied to a playing deck."));
    pKnobsHelp->setWordWrap(true);
    pKnobs->addRow(pKnobsHelp);
    for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
        auto* pCombo = new QComboBox();
        for (int aspect = 0; aspect < kVisualizerAspectCount; ++aspect) {
            pCombo->addItem(visualizerAspectName(aspect), aspect);
        }
        m_knobAspects[knob] = pCombo;
        pKnobs->addRow(QCoreApplication::translate("Visualizer", visualizerKnobInfo(knob).label), pCombo);
    }
    m_pLookStrength = new QSlider(Qt::Horizontal);
    m_pLookStrength->setRange(0, 200);
    m_pLookStrength->setToolTip(tr("Master strength for all of the changes below."));
    pKnobs->addRow(tr("Overall strength (master)"), m_pLookStrength);
    auto* pAspectsHelp = new QLabel(tr("Strength of each change:"));
    pKnobs->addRow(pAspectsHelp);
    for (int aspect = 1; aspect < kVisualizerPictureAspectCount; ++aspect) {
        auto* pSlider = new QSlider(Qt::Horizontal);
        pSlider->setRange(0, 300);
        auto* pValue = new QLabel();
        pValue->setMinimumWidth(40);
        connect(pSlider, &QSlider::valueChanged, pValue, [pValue](int value) {
            pValue->setText(QStringLiteral("%1%").arg(value));
        });
        auto* pRow = new QHBoxLayout();
        pRow->addWidget(pSlider);
        pRow->addWidget(pValue);
        m_aspectStrengths[aspect] = pSlider;
        pKnobs->addRow(visualizerAspectName(aspect), pRow);
    }
    pPage->addWidget(pKnobsBox);

    // ---- Events ----
    auto* pEventsBox = new QGroupBox(tr("Buttons and lights make the picture react"));
    auto* pEvents = new QFormLayout(pEventsBox);
    auto* pEventsHelp = new QLabel(
            tr("When one of these happens (on the controller, the keyboard or with the mouse), the picture can "
               "kick for a moment or change preset. \"Any controller button or knob\" counts every message "
               "from a controller, jog wheels included."));
    pEventsHelp->setWordWrap(true);
    pEvents->addRow(pEventsHelp);
    for (int event = 0; event < kVisualizerEventCount; ++event) {
        auto* pCombo = new QComboBox();
        for (int reaction = 0; reaction < kVisualizerReactionCount; ++reaction) {
            pCombo->addItem(visualizerReactionName(reaction), reaction);
        }
        m_eventReactions[event] = pCombo;
        pEvents->addRow(QCoreApplication::translate("Visualizer", visualizerEventInfo(event).label), pCombo);
    }
    pPage->addWidget(pEventsBox);

    // ---- Triggers ----
    auto* pTriggersBox = new QGroupBox(tr("Change the preset when..."));
    auto* pTriggers = new QFormLayout(pTriggersBox);
    m_pOnTrackLoad = new QCheckBox(tr("a track is loaded to a deck"));
    pTriggers->addRow(QString(), m_pOnTrackLoad);
    m_pOnVolumeMax = new QCheckBox(tr("a channel volume fader is pushed all the way up"));
    pTriggers->addRow(QString(), m_pOnVolumeMax);
    m_pOnEqLow = new QCheckBox(tr("LOW"));
    m_pOnEqMid = new QCheckBox(tr("MID"));
    m_pOnEqHigh = new QCheckBox(tr("HIGH"));
    auto* pEqRow = new QHBoxLayout();
    pEqRow->addWidget(new QLabel(tr("an EQ knob is turned:")));
    pEqRow->addWidget(m_pOnEqLow);
    pEqRow->addWidget(m_pOnEqMid);
    pEqRow->addWidget(m_pOnEqHigh);
    pEqRow->addStretch();
    pTriggers->addRow(QString(), pEqRow);
    m_pOnFader = new QCheckBox(tr("a channel fader moves on"));
    m_pFaderScope = new QComboBox();
    m_pFaderScope->addItem(tr("left channels only (1 and 3)"), static_cast<int>(VisualizerFaderScope::LeftDecks));
    m_pFaderScope->addItem(tr("all channels"), static_cast<int>(VisualizerFaderScope::AllDecks));
    m_pFaderScope->addItem(tr("right channels only (2 and 4)"), static_cast<int>(VisualizerFaderScope::RightDecks));
    auto* pFaderRow = new QHBoxLayout();
    pFaderRow->addWidget(m_pOnFader);
    pFaderRow->addWidget(m_pFaderScope);
    pFaderRow->addStretch();
    pTriggers->addRow(QString(), pFaderRow);
    m_pCooldown = makeSeconds(0, 60, 0.5);
    m_pCooldown->setToolTip(tr("Stops a knob or fader move from flipping through many presets at once."));
    pTriggers->addRow(tr("Wait at least this long between changes"), m_pCooldown);
    pPage->addWidget(pTriggersBox);

    // ---- Playing decks ----
    auto* pDecksBox = new QGroupBox(tr("Number of decks playing"));
    auto* pDecks = new QFormLayout(pDecksBox);
    m_pOnPlayingDecks = new QCheckBox(
            tr("Switch preset when the number of playing decks changes, "
               "using the folder set for that number"));
    m_pOnPlayingDecks->setToolTip(tr("A deck counts as playing when it is playing with its volume fader up."));
    pDecks->addRow(m_pOnPlayingDecks);
    for (int i = 0; i < 4; ++i) {
        m_playingDeckFolders[i] = addFolderRow(pDecks,
                i == 0 ? tr("1 deck playing") : tr("%1 decks playing").arg(i + 1),
                tr("All presets (preset folder above)"));
    }
    pPage->addWidget(pDecksBox);

    auto* pHelp = new QLabel(
            tr("Turn the visualizer on with the VISUALIZER button in the skin's top bar. "
               "In the visualizer window: double-click or F = fullscreen, Esc = leave fullscreen, "
               "N / Right = next preset, P / Left = previous, R = random, L = lock. "
               "Double-click a visualizer panel inside Mixxx to show it fullscreen in its own window. "
               "Right-click the VISUALIZER button to switch between the views.<br>"
               "Any controller can be mapped to the visualizer: in Preferences > Controllers, the "
               "Learning Wizard has a Visualizer section (on/off, views, fullscreen, presets, lock, reactivity, "
               "source and album art style). The mixer controls chosen above need no mapping at all. "
               "See VISUALIZER.md for details."));
    pHelp->setWordWrap(true);
    pPage->addWidget(pHelp);
    pPage->addStretch();

    setScrollSafeGuardForAllInputWidgets(this);
    slotUpdate();
}

QLineEdit* DlgPrefVisualizer::addFolderRow(QFormLayout* pForm, const QString& label, const QString& placeholder) {
    auto* pEdit = new QLineEdit();
    pEdit->setPlaceholderText(placeholder);
    auto* pBrowse = new QPushButton(tr("Browse..."));
    connect(pBrowse, &QPushButton::clicked, this, [this, pEdit]() {
        const QString start = pEdit->text().isEmpty() ? m_pPresetPath->text() : pEdit->text();
        const QString folder = QFileDialog::getExistingDirectory(this, tr("Choose a folder"), start);
        if (!folder.isEmpty()) {
            pEdit->setText(QDir::toNativeSeparators(folder));
            if (pEdit == m_pPresetPath) {
                updatePresetCount();
            }
        }
    });
    auto* pRow = new QHBoxLayout();
    pRow->addWidget(pEdit);
    pRow->addWidget(pBrowse);
    pForm->addRow(label, pRow);
    return pEdit;
}

void DlgPrefVisualizer::updatePresetCount() {
    VisualizerManager* pManager = VisualizerManager::instance();
    if (!pManager) {
        m_pPresetCount->clear();
        return;
    }
    const int count = pManager->presetCountIn(QDir::fromNativeSeparators(m_pPresetPath->text()));
    m_pPresetCount->setText(count > 0
                    ? tr("%1 presets found").arg(count)
                    : tr("No presets found in this folder"));
}

void DlgPrefVisualizer::showSettings(const VisualizerSettings& s, double reactivity, bool locked, int placement) {
    Q_UNUSED(placement);
    m_pPlacementBox->setCurrentIndex(qMax(0, m_pPlacementBox->findData(s.defaultPlacement)));
    m_pShowPresetName->setChecked(s.showPresetName);
    for (int aspect = 1; aspect < kVisualizerPictureAspectCount; ++aspect) {
        m_aspectStrengths[aspect]->setValue(qRound(s.aspectStrength[aspect] * 100));
        // Make sure the % label is filled in even if the value did not change.
        emit m_aspectStrengths[aspect]->valueChanged(m_aspectStrengths[aspect]->value());
    }
    m_pAlsoWindow->setChecked(s.alsoWindow);
    // The screens connected right now, plus the saved one if it is unplugged.
    m_pOutputScreen->clear();
    m_pOutputScreen->addItem(tr("Off"), QString());
    m_pOutputScreen->addItem(tr("Any other screen (the one Mixxx is not on)"), QStringLiteral("*"));
    const QList<QScreen*> screens = QGuiApplication::screens();
    for (int i = 0; i < screens.size(); ++i) {
        const QScreen* pScreen = screens[i];
        const QSize pixels = pScreen->size() * pScreen->devicePixelRatio();
        QString label = tr("Screen %1: %2 (%3 x %4)")
                                .arg(i + 1)
                                .arg(QString(pScreen->manufacturer() + QLatin1Char(' ') + pScreen->model()).trimmed())
                                .arg(pixels.width())
                                .arg(pixels.height());
        if (pScreen == QGuiApplication::primaryScreen()) {
            label += tr(" - main screen");
        }
        m_pOutputScreen->addItem(label, pScreen->name());
    }
    if (m_pOutputScreen->findData(s.outputScreen) < 0) {
        m_pOutputScreen->addItem(tr("%1 (not connected)").arg(s.outputScreen), s.outputScreen);
    }
    m_pOutputScreen->setCurrentIndex(m_pOutputScreen->findData(s.outputScreen));
    m_pOutputShowPresetName->setChecked(s.outputShowPresetName);
    m_pEmbedHeight->setValue(s.embedHeightPerDeck);
    m_pBackgroundBrightness->setValue(qRound(s.backgroundBrightness * 100));
    m_pAutoChange->setChecked(s.autoChange);
    m_pPresetDuration->setEnabled(s.autoChange);
    for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
        m_knobAspects[knob]->setCurrentIndex(qMax(0, m_knobAspects[knob]->findData(s.knobAspects[knob])));
    }
    m_pLookStrength->setValue(qRound(s.lookStrength * 100));
    m_pOpenOnStartup->setChecked(s.openOnStartup);
    m_pPresetPath->setText(QDir::toNativeSeparators(s.presetPath));
    m_pTexturePath->setText(QDir::toNativeSeparators(s.texturePath));
    m_pShuffle->setChecked(s.shuffle);
    m_pLockPreset->setChecked(locked);
    m_pPresetDuration->setValue(s.presetDuration);
    m_pSoftCut->setValue(s.softCutDuration);
    m_pHardCut->setChecked(s.hardCutOnBeats);
    m_pHardCutSensitivity->setValue(s.hardCutSensitivity);
    m_pSource->setCurrentIndex(qMax(0, m_pSource->findData(s.source)));
    m_pArtDecks->setCurrentIndex(qMax(0, m_pArtDecks->findData(s.artDecks)));
    m_pArtStyle->setCurrentIndex(s.artStyle);
    m_pArtCycleStyles->setChecked(!s.artCycleStyles);
    m_pArtSmoothBlend->setChecked(s.artSmoothBlend);
    for (int event = 0; event < kVisualizerEventCount; ++event) {
        m_eventReactions[event]->setCurrentIndex(qMax(0, m_eventReactions[event]->findData(s.eventReactions[event])));
    }
    m_pArtBands->setCurrentIndex(s.artParams.fineBands ? 1 : 0);
    for (int i = 0; i < albumart::kParamCount; ++i) {
        const auto param = static_cast<albumart::Param>(i);
        const albumart::ParamInfo& info = albumart::paramInfo(param);
        m_artParams[i]->setValue(qRound((s.artParams.get(param) - info.min) / (info.max - info.min) * 100));
        emit m_artParams[i]->valueChanged(m_artParams[i]->value());
    }
    m_pReactivitySlider->setValue(qRound(reactivity * 100));
    m_pReactivityLabel->setText(QStringLiteral("%1%").arg(qRound(reactivity * 100)));
    const int fpsIndex = m_pFps->findData(s.fps);
    m_pFps->setCurrentIndex(fpsIndex >= 0 ? fpsIndex : 1);
    m_pQuality->setCurrentIndex(s.meshQuality);
    const int scaleIndex = m_pRenderScale->findData(s.renderScale);
    m_pRenderScale->setCurrentIndex(scaleIndex >= 0 ? scaleIndex : 0);
    m_pAutoResolution->setChecked(s.autoResolution);
    m_pOnTrackLoad->setChecked(s.changeOnTrackLoad);
    m_pOnVolumeMax->setChecked(s.changeOnVolumeMax);
    m_pOnEqLow->setChecked(s.changeOnEqLow);
    m_pOnEqMid->setChecked(s.changeOnEqMid);
    m_pOnEqHigh->setChecked(s.changeOnEqHigh);
    m_pOnFader->setChecked(s.changeOnFader);
    m_pFaderScope->setCurrentIndex(m_pFaderScope->findData(static_cast<int>(s.faderScope)));
    m_pCooldown->setValue(s.triggerCooldown);
    m_pOnPlayingDecks->setChecked(s.changeOnPlayingDecks);
    for (int i = 0; i < 4; ++i) {
        m_playingDeckFolders[i]->setText(QDir::toNativeSeparators(s.playingDeckFolders[i]));
    }
    updatePresetCount();
}

void DlgPrefVisualizer::slotUpdate() {
    showSettings(VisualizerSettings::load(m_pConfig),
            m_pReactivity->valid() ? m_pReactivity->get() : 1.0,
            m_pLock->valid() && m_pLock->toBool(),
            m_pPlacement->valid() ? static_cast<int>(m_pPlacement->get()) : 0);
}

void DlgPrefVisualizer::slotResetToDefaults() {
    VisualizerSettings defaults;
    defaults.presetPath = VisualizerSettings::defaultPresetPath();
    defaults.texturePath = VisualizerSettings::defaultTexturePath();
    showSettings(defaults, 1.0, false, 0);
}

void DlgPrefVisualizer::slotApply() {
    VisualizerSettings s;
    s.openOnStartup = m_pOpenOnStartup->isChecked();
    s.presetPath = QDir::fromNativeSeparators(m_pPresetPath->text().trimmed());
    if (s.presetPath.isEmpty()) {
        s.presetPath = VisualizerSettings::defaultPresetPath();
    }
    s.texturePath = QDir::fromNativeSeparators(m_pTexturePath->text().trimmed());
    s.shuffle = m_pShuffle->isChecked();
    s.autoChange = m_pAutoChange->isChecked();
    s.alsoWindow = m_pAlsoWindow->isChecked();
    s.outputScreen = m_pOutputScreen->currentData().toString();
    s.outputShowPresetName = m_pOutputShowPresetName->isChecked();
    s.defaultPlacement = m_pPlacementBox->currentData().toInt();
    s.showPresetName = m_pShowPresetName->isChecked();
    for (int aspect = 1; aspect < kVisualizerPictureAspectCount; ++aspect) {
        s.aspectStrength[aspect] = m_aspectStrengths[aspect]->value() / 100.0;
    }
    s.embedHeightPerDeck = m_pEmbedHeight->value();
    s.backgroundBrightness = m_pBackgroundBrightness->value() / 100.0;
    for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
        s.knobAspects[knob] = m_knobAspects[knob]->currentData().toInt();
    }
    s.lookStrength = m_pLookStrength->value() / 100.0;
    s.presetDuration = m_pPresetDuration->value();
    s.softCutDuration = m_pSoftCut->value();
    s.hardCutOnBeats = m_pHardCut->isChecked();
    s.hardCutSensitivity = m_pHardCutSensitivity->value();
    s.source = m_pSource->currentData().toInt();
    s.artDecks = m_pArtDecks->currentData().toInt();
    s.artStyle = m_pArtStyle->currentIndex();
    s.artCycleStyles = !m_pArtCycleStyles->isChecked();
    s.artSmoothBlend = m_pArtSmoothBlend->isChecked();
    for (int event = 0; event < kVisualizerEventCount; ++event) {
        s.eventReactions[event] = m_eventReactions[event]->currentData().toInt();
    }
    s.artParams.fineBands = m_pArtBands->currentIndex() == 1;
    for (int i = 0; i < albumart::kParamCount; ++i) {
        const auto param = static_cast<albumart::Param>(i);
        const albumart::ParamInfo& info = albumart::paramInfo(param);
        s.artParams.set(param, static_cast<float>(info.min + (info.max - info.min) * m_artParams[i]->value() / 100.0));
    }
    s.fps = m_pFps->currentData().toInt();
    s.meshQuality = m_pQuality->currentIndex();
    s.renderScale = m_pRenderScale->currentData().toInt();
    s.autoResolution = m_pAutoResolution->isChecked();
    s.changeOnTrackLoad = m_pOnTrackLoad->isChecked();
    s.changeOnVolumeMax = m_pOnVolumeMax->isChecked();
    s.changeOnEqLow = m_pOnEqLow->isChecked();
    s.changeOnEqMid = m_pOnEqMid->isChecked();
    s.changeOnEqHigh = m_pOnEqHigh->isChecked();
    s.changeOnFader = m_pOnFader->isChecked();
    s.faderScope = static_cast<VisualizerFaderScope>(m_pFaderScope->currentData().toInt());
    s.triggerCooldown = m_pCooldown->value();
    s.changeOnPlayingDecks = m_pOnPlayingDecks->isChecked();
    for (int i = 0; i < 4; ++i) {
        s.playingDeckFolders[i] = QDir::fromNativeSeparators(m_playingDeckFolders[i]->text().trimmed());
    }
    s.save(m_pConfig);

    if (m_pReactivity->valid()) {
        m_pReactivity->set(m_pReactivitySlider->value() / 100.0);
    }
    if (m_pLock->valid()) {
        m_pLock->set(m_pLockPreset->isChecked() ? 1.0 : 0.0);
    }
    if (m_pPlacement->valid()) {
        m_pPlacement->set(m_pPlacementBox->currentData().toInt());
    }
    if (VisualizerManager* pManager = VisualizerManager::instance()) {
        pManager->reloadSettings();
    }
}
