#include "visualizer/visualizermanager.h"

#include <QApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QMessageBox>
#include <QPixmap>
#include <QRandomGenerator>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QWidget>
#include <QtDebug>
#include <array>
#include <cmath>

#include "control/controlobject.h"
#include "control/controlpotmeter.h"
#include "control/controlproxy.h"
#include "control/controlpushbutton.h"
#include "control/pollingcontrolproxy.h"
#include "library/coverartcache.h"
#include "mixer/deck.h"
#include "mixer/playermanager.h"
#include "track/track.h"
#include "util/math.h"
#include "moc_visualizermanager.cpp"
#include "visualizer/visualizeroutput.h"
#include "visualizer/visualizerrenderer.h"
#include "visualizer/visualizertexturedrawer.h"
#include "visualizer/visualizerwindow.h"
#include "waveform/waveformwidgetfactory.h"

namespace {

const QString kGroup = QStringLiteral("[Visualizer]");
const ConfigKey kGeometryKey(kGroup, QStringLiteral("WindowGeometry"));
const ConfigKey kFullscreenKey(kGroup, QStringLiteral("WindowFullscreen"));
const ConfigKey kLastPresetKey(kGroup, QStringLiteral("LastPreset"));

constexpr int kMaxHistory = 100;
constexpr double kVolumeMaxThreshold = 0.99;
constexpr int kWatchedDecks = 4;
constexpr int kEffectUnits = 2;
constexpr double kPi = 3.14159265358979323846;
constexpr float kLookSmoothing = 0.15f; // per frame, so knob moves glide
constexpr int kArtSize = 512;           // pixels, square
constexpr qint64 kArtCheckMs = 250;     // how often the decks are checked for other covers
constexpr qint64 kArtMinChangeMs = 1500; // between album art presets following the decks
constexpr float kKickDecay = 0.88f;      // per frame: event kicks and jog spin fade out
constexpr float kBlendGlide = 0.25f;     // per frame: smooth cover blend follows the faders

bool isLeftDeck(int deckIndex) {
    return deckIndex % 2 == 0; // [Channel1], [Channel3]
}

/// EQ gain 0..4 (1 = flat) as -1 (kill) .. 0 (flat) .. +1 (full boost).
double eqDeviation(double gain) {
    return gain < 1.0 ? gain - 1.0 : (gain - 1.0) / 3.0;
}

float glide(float current, float target) {
    return current + (target - current) * kLookSmoothing;
}

std::unique_ptr<PollingControlProxy> poll(const QString& group, const QString& item) {
    return std::make_unique<PollingControlProxy>(group, item, ControlFlag::AllowMissingOrInvalid);
}

} // namespace

VisualizerManager* VisualizerManager::s_pInstance = nullptr;

VisualizerManager::VisualizerManager(UserSettingsPointer pConfig,
        std::shared_ptr<PlayerManager> pPlayerManager,
        QObject* pParent)
        : QObject(pParent),
          m_pConfig(pConfig),
          m_pPlayerManager(pPlayerManager),
          m_settings(VisualizerSettings::load(pConfig)),
          m_pShowWaveforms(nullptr),
          m_pShowLibrary(nullptr),
          m_exiting(false),
          m_tickConnected(false),
          m_position(-1),
          m_showingArt(false),
          m_artFailed(false),
          m_artTurn(true),
          m_lastArtDeck(-1),
          m_playingDecks(0) {
    s_pInstance = this;

    m_pEnabled = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "enabled"));
    m_pEnabled->setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_pPlacement = std::make_unique<ControlObject>(ConfigKey(kGroup, "placement"), true, false, true, 0.0);
    m_pNextView = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "next_view"));
    m_pFullscreen = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "fullscreen"));
    m_pFullscreen->setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_pNext = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "next_preset"));
    m_pPrevious = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "prev_preset"));
    m_pVideoOutput = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "video_output"), true, 1.0);
    m_pVideoOutput->setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_pRandom = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "random_preset"));
    m_pLock = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "lock"), true);
    m_pLock->setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_pReactivity = std::make_unique<ControlPotmeter>(
            ConfigKey(kGroup, "reactivity"), 0.0, 3.0, false, true, false, true, 1.0);
    m_pPresetCount = std::make_unique<ControlObject>(ConfigKey(kGroup, "preset_count"));
    m_pPresetCount->setReadOnly();
    m_pSource = std::make_unique<ControlObject>(ConfigKey(kGroup, "source"));
    m_pSource->set(m_settings.source);
    m_pArtStyle = std::make_unique<ControlObject>(ConfigKey(kGroup, "art_style"));
    m_pArtStyle->set(m_settings.artStyle);
    m_pArtStyleLock = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "art_style_lock"));
    m_pArtStyleLock->setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_pArtStyleLock->set(m_settings.artCycleStyles ? 0.0 : 1.0);
    m_pNextSource = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "next_source"));
    m_pNextArtStyle = std::make_unique<ControlPushButton>(ConfigKey(kGroup, "next_art_style"));
    m_pShowAbove = std::make_unique<ControlObject>(ConfigKey(kGroup, "show_above"));
    m_pShowAbove->setReadOnly();
    m_pShowBelow = std::make_unique<ControlObject>(ConfigKey(kGroup, "show_below"));
    m_pShowBelow->setReadOnly();
    m_pShowAboveLibrary = std::make_unique<ControlObject>(ConfigKey(kGroup, "show_above_library"));
    m_pShowAboveLibrary->setReadOnly();
    m_pShowWaveformArea = std::make_unique<ControlObject>(ConfigKey(kGroup, "show_waveform_area"));
    m_pShowWaveformArea->setReadOnly();
    m_pShowWaveformArea->forceSet(1.0);

    connect(m_pEnabled.get(), &ControlObject::valueChanged, this, &VisualizerManager::slotEnabledChanged);
    connect(m_pPlacement.get(), &ControlObject::valueChanged, this, &VisualizerManager::slotPlacementChanged);
    connect(m_pFullscreen.get(), &ControlObject::valueChanged, this, &VisualizerManager::slotFullscreenChanged);
    connect(m_pVideoOutput.get(), &ControlObject::valueChanged, this, [this](double) { updateWindowAndPanels(); });
    // A projector or screen plugged in or pulled out: move the video output there or close it.
    auto screensChanged = [this]() {
        QTimer::singleShot(1000, this, [this]() { updateWindowAndPanels(); });
    };
    connect(qGuiApp, &QGuiApplication::screenAdded, this, screensChanged);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, screensChanged);
    connect(m_pLock.get(), &ControlObject::valueChanged, this, &VisualizerManager::slotLockChanged);
    connect(m_pReactivity.get(), &ControlObject::valueChanged, this, &VisualizerManager::slotReactivityChanged);
    connect(m_pNextView.get(), &ControlObject::valueChanged, this, [this](double v) {
        if (v <= 0) {
            return;
        }
        if (!m_pRenderer) {
            setEnabled(true);
            return;
        }
        m_pPlacement->set((static_cast<int>(placement()) + 1) % 5);
        updateWindowAndPanels();
    });
    connect(m_pNext.get(), &ControlObject::valueChanged, this, [this](double v) {
        if (v > 0) {
            changePreset(Step::Next);
        }
    });
    connect(m_pPrevious.get(), &ControlObject::valueChanged, this, [this](double v) {
        if (v > 0) {
            changePreset(Step::Previous);
        }
    });
    connect(m_pRandom.get(), &ControlObject::valueChanged, this, [this](double v) {
        if (v > 0) {
            changePreset(Step::Random);
        }
    });
    connect(m_pSource.get(), &ControlObject::valueChanged, this, [this](double v) {
        setSource(static_cast<int>(v));
    });
    connect(m_pArtStyle.get(), &ControlObject::valueChanged, this, [this](double) {
        if (m_showingArt) {
            showArt(true, true);
        }
    });
    // Album art style lock: preset changes keep the style, while the covers
    // still follow (and blend) the decks. Same setting as "steps through the
    // styles" in the preferences, the other way round.
    connect(m_pArtStyleLock.get(), &ControlObject::valueChanged, this, [this](double v) {
        m_settings.artCycleStyles = v <= 0;
        m_pConfig->setValue(ConfigKey(kGroup, QStringLiteral("ArtCycleStyles")), m_settings.artCycleStyles);
    });
    // Buttons that step through the source and the album art styles (a
    // controller button cannot set the numbers above).
    connect(m_pNextSource.get(), &ControlObject::valueChanged, this, [this](double v) {
        if (v > 0) {
            setSource((m_settings.source + 1) % 3);
        }
    });
    connect(m_pNextArtStyle.get(), &ControlObject::valueChanged, this, [this](double v) {
        if (v <= 0) {
            return;
        }
        const int style = qBound(0, static_cast<int>(m_pArtStyle->get()), albumart::kStyleCount - 1);
        m_pArtStyle->set((style + 1) % albumart::kStyleCount);
        if (m_showingArt) {
            showArt(true, true);
        }
    });

    // Covers are saved here for projectM; clear out the last session's.
    m_artFolder = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
            QStringLiteral("/visualizer-art");
    QDir artDir(m_artFolder);
    artDir.mkpath(QStringLiteral("."));
    for (const QString& file : artDir.entryList({QStringLiteral("albumart_*")}, QDir::Files)) {
        artDir.remove(file);
    }
    if (CoverArtCache* pCache = CoverArtCache::instance()) {
        connect(pCache, &CoverArtCache::coverFound, this, &VisualizerManager::slotCoverFound);
    }
    m_pCrossfader = poll(QStringLiteral("[Master]"), QStringLiteral("crossfader"));
    m_sinceArtChange.start();

    m_currentPreset = m_pConfig->getValueString(kLastPresetKey);
    m_activeFolder = m_settings.presetPath;

    for (int unit = 1; unit <= kEffectUnits; ++unit) {
        auto pUnit = std::make_unique<FxUnitWatch>();
        const QString group = QStringLiteral("[EffectRack1_EffectUnit%1]").arg(unit);
        pUnit->pEnabled = poll(group, QStringLiteral("enabled"));
        pUnit->pMix = poll(group, QStringLiteral("mix"));
        for (int deck = 0; deck < kWatchedDecks; ++deck) {
            pUnit->pAssigned[deck] = poll(group,
                    QStringLiteral("group_%1_enable").arg(PlayerManager::groupForDeck(deck)));
        }
        for (int effect = 0; effect < 3; ++effect) {
            const QString effectGroup =
                    QStringLiteral("[EffectRack1_EffectUnit%1_Effect%2]").arg(unit).arg(effect + 1);
            pUnit->pEffectEnabled[effect] = poll(effectGroup, QStringLiteral("enabled"));
            pUnit->pEffectMeta[effect] = poll(effectGroup, QStringLiteral("meta"));
        }
        m_fxUnits.push_back(std::move(pUnit));
    }
    // "Effect switched on": any effect or unit of the four effect units (pad FX included).
    for (int unit = 1; unit <= 4; ++unit) {
        const QString group = QStringLiteral("[EffectRack1_EffectUnit%1]").arg(unit);
        watchEvent(group, QStringLiteral("enabled"), VisualizerEvent::EffectOn);
        for (int effect = 1; effect <= 3; ++effect) {
            watchEvent(QStringLiteral("[EffectRack1_EffectUnit%1_Effect%2]").arg(unit).arg(effect),
                    QStringLiteral("enabled"),
                    VisualizerEvent::EffectOn);
        }
    }

    if (m_pPlayerManager) {
        connect(m_pPlayerManager.get(),
                &PlayerManagerInterface::numberOfDecksChanged,
                this,
                &VisualizerManager::slotNumberOfDecksChanged);
        slotNumberOfDecksChanged(m_pPlayerManager->numberOfDecks());
    }
    m_sinceTrigger.start();

    if (m_settings.openOnStartup) {
        // Give the main window and skin a moment to appear first.
        QTimer::singleShot(4000, this, [this]() { setEnabled(true); });
    }
}

VisualizerManager::~VisualizerManager() {
    closeWindow();
    stopRenderer();
    if (s_pInstance == this) {
        s_pInstance = nullptr;
    }
}

VisualizerPlacement VisualizerManager::placement() const {
    return static_cast<VisualizerPlacement>(qBound(0, static_cast<int>(m_pPlacement->get()), 4));
}

// ---- On/off, renderer and where the picture appears ----

void VisualizerManager::setEnabled(bool enabled) {
    // A control does not notify its owner about its own set(), so act directly.
    m_pEnabled->set(enabled ? 1.0 : 0.0);
    slotEnabledChanged(enabled ? 1.0 : 0.0);
}

void VisualizerManager::slotEnabledChanged(double value) {
    if (value > 0) {
        // Every time it is turned on, start in the default view.
        m_pPlacement->set(m_settings.defaultPlacement);
        startRenderer();
    } else {
        closeWindow();
        stopRenderer();
    }
    updateWindowAndPanels();
}

void VisualizerManager::slotPlacementChanged(double value) {
    Q_UNUSED(value);
    updateWindowAndPanels();
}

void VisualizerManager::startRenderer() {
    if (m_pRenderer) {
        return;
    }
    m_pRenderer = std::make_unique<VisualizerRenderer>();
    QString error;
    if (!m_pRenderer->start(&error)) {
        m_pRenderer.reset();
        m_pEnabled->set(0.0);
        QMessageBox::warning(nullptr, tr("Visualizer"), error);
        return;
    }
    connect(m_pRenderer.get(), &VisualizerRenderer::presetSwitchRequested, this, &VisualizerManager::slotPresetSwitchRequested);
    connect(m_pRenderer.get(), &VisualizerRenderer::presetFailed, this, &VisualizerManager::slotPresetFailed);
    m_pRenderer->setArtFolder(m_artFolder);
    m_pRenderer->applySettings(m_settings);
    m_pRenderer->setReactivity(m_pReactivity->get());
    m_pRenderer->setLocked(m_pLock->toBool());
    m_look = VisualizerLook();
    m_showingArt = false;
    m_artKey.clear();

    // Draw in step with the waveforms and spinnies.
    if (!m_tickConnected && WaveformWidgetFactory::instance()) {
        connect(WaveformWidgetFactory::instance(),
                &WaveformWidgetFactory::waveformUpdateTick,
                this,
                &VisualizerManager::slotTick);
        m_tickConnected = true;
    }

    setActiveFolder(m_settings.presetPath);
    if (static_cast<VisualizerSource>(m_settings.source) == VisualizerSource::AlbumArt &&
            showArt(false, true)) {
        // Album art of the loaded tracks; presets only while there is none.
    } else if (!m_currentPreset.isEmpty() && QFile::exists(m_currentPreset)) {
        loadPreset(m_currentPreset, false);
    } else {
        changePreset(Step::Random, false);
    }
}

void VisualizerManager::stopRenderer() {
    if (m_pRenderer) {
        m_pConfig->setValue(kLastPresetKey, m_currentPreset);
    }
    m_pRenderer.reset();
}

void VisualizerManager::updateWindowAndPanels() {
    const bool on = m_pRenderer && m_pRenderer->isRunning() && !m_exiting;
    const VisualizerPlacement where = placement();
    // With the library hidden, a panel view moves into the library's space and
    // grows to fill it (WVisualizer), instead of a thin strip.
    const bool panel = where == VisualizerPlacement::AboveWaveforms ||
            where == VisualizerPlacement::BelowWaveforms || where == VisualizerPlacement::AboveLibrary;
    const bool intoLibrarySpace = panel && libraryHidden();
    m_pShowAbove->forceSet(on && !intoLibrarySpace && where == VisualizerPlacement::AboveWaveforms ? 1.0 : 0.0);
    m_pShowBelow->forceSet(on && !intoLibrarySpace && where == VisualizerPlacement::BelowWaveforms ? 1.0 : 0.0);
    m_pShowAboveLibrary->forceSet(
            on && (where == VisualizerPlacement::AboveLibrary || intoLibrarySpace) ? 1.0 : 0.0);
    // The skin hides the whole waveform area only when neither the waveforms nor a panel in it is shown.
    const bool waveforms = !m_pShowWaveforms || !m_pShowWaveforms->valid() || m_pShowWaveforms->toBool();
    m_pShowWaveformArea->forceSet(waveforms || m_pShowAbove->toBool() || m_pShowBelow->toBool() ? 1.0 : 0.0);
    // The video output screen shows only the picture; it takes the place of the separate window.
    updateOutput();
    const bool wantWindow = on && m_outputRect.isEmpty() &&
            (where == VisualizerPlacement::Window || m_settings.alsoWindow);
    if (wantWindow) {
        openWindow();
    } else {
        closeWindow();
    }
}

void VisualizerManager::prepareForExit() {
    m_exiting = true;
    updateWindowAndPanels();
}

void VisualizerManager::onSkinLoaded() {
    // [Skin],show_waveforms is created by the skin, so connect to it now.
    delete m_pShowWaveforms;
    m_pShowWaveforms = new ControlProxy(QStringLiteral("[Skin]"),
            QStringLiteral("show_waveforms"),
            this,
            ControlFlag::NoAssertIfMissing);
    m_pShowWaveforms->connectValueChanged(this, [this](double) { updateWindowAndPanels(); });
    // [Skin],show_library (LIBRARY button): the panel takes the library's space.
    delete m_pShowLibrary;
    m_pShowLibrary = new ControlProxy(QStringLiteral("[Skin]"),
            QStringLiteral("show_library"),
            this,
            ControlFlag::NoAssertIfMissing);
    m_pShowLibrary->connectValueChanged(this, [this](double) {
        updateWindowAndPanels();
        emit embeddedHeightChanged(embeddedHeight());
    });
    updateWindowAndPanels();
}

bool VisualizerManager::libraryHidden() const {
    return m_pShowLibrary && m_pShowLibrary->valid() && !m_pShowLibrary->toBool();
}

void VisualizerManager::slotTick() {
    // Nothing is drawn any more once Mixxx is closing and its views are being taken apart.
    if (!m_pRenderer || m_exiting) {
        return;
    }
    updateArt();
    updateEvents();
    // Nothing shows the picture (all views hidden): don't spend the GPU on it.
    if (!anyViewVisible()) {
        return;
    }
    m_pRenderer->setLook(computeLook());
    m_pRenderer->setSize(wantedRenderSize());
    updateArtBlend();
    m_pRenderer->requestFrame();
}

bool VisualizerManager::anyViewVisible() const {
    if (!m_outputRect.isEmpty() || (m_pWindow && m_pWindow->isVisible())) {
        return true;
    }
    for (const QPointer<QWidget>& pView : m_views) {
        if (pView && pView->isVisible()) {
            return true;
        }
    }
    if (placement() == VisualizerPlacement::BehindWaveforms) {
        for (const QPointer<QWidget>& pWaveform : m_backgroundWaveforms) {
            if (pWaveform && pWaveform->isVisible()) {
                return true;
            }
        }
        // The waveforms register themselves when they first draw.
        return m_backgroundWaveforms.isEmpty();
    }
    return false;
}

void VisualizerManager::registerView(QWidget* pView) {
    if (!m_views.contains(pView)) {
        m_views.append(pView);
    }
}

void VisualizerManager::unregisterView(QWidget* pView) {
    m_views.removeAll(pView);
}

int VisualizerManager::embeddedHeight() const {
    return m_settings.embedHeightPerDeck * qBound(2, m_playingDecks, 4);
}

QRect VisualizerManager::backgroundArea() const {
    QRect area;
    for (const QPointer<QWidget>& pWaveform : m_backgroundWaveforms) {
        if (pWaveform && pWaveform->isVisible()) {
            area = area.united(QRect(pWaveform->mapTo(pWaveform->window(), QPoint(0, 0)),
                    pWaveform->size()));
        }
    }
    return area;
}

QSize VisualizerManager::wantedRenderSize() const {
    QSize size(640, 360);
    auto grow = [&size](QSize s, qreal ratio) {
        size = size.expandedTo(QSize(qRound(s.width() * ratio), qRound(s.height() * ratio)));
    };
    if (m_pWindow && m_pWindow->isVisible()) {
        grow(m_pWindow->size(), m_pWindow->devicePixelRatio());
    }
    grow(m_outputRect.size(), 1.0);
    for (const QPointer<QWidget>& pView : m_views) {
        if (pView && pView->isVisible()) {
            grow(pView->size(), pView->devicePixelRatioF());
        }
    }
    if (placement() == VisualizerPlacement::BehindWaveforms && !m_backgroundWaveforms.isEmpty()) {
        const QPointer<QWidget>& pFirst = m_backgroundWaveforms.first();
        grow(backgroundArea().size(), pFirst ? pFirst->devicePixelRatioF() : 1.0);
    }
    // Render resolution (preferences): fewer pixels, much less GPU work.
    const double scale = m_settings.renderScale / 100.0;
    return QSize(qRound(size.width() * scale), qRound(size.height() * scale));
}

bool VisualizerManager::waveformBackground(QWidget* pWaveform,
        unsigned int* pTexture,
        QRectF* pSource,
        float* pBrightness) {
    VisualizerManager* pManager = s_pInstance;
    if (!pManager || !pManager->m_pRenderer || !pManager->m_pRenderer->isRunning() ||
            pManager->placement() != VisualizerPlacement::BehindWaveforms) {
        return false;
    }
    if (!pManager->m_backgroundWaveforms.contains(pWaveform)) {
        pManager->m_backgroundWaveforms.removeAll(nullptr);
        pManager->m_backgroundWaveforms.append(pWaveform);
    }
    // All waveforms together show one picture; find this waveform's slice of it.
    const QRect area = pManager->backgroundArea();
    if (area.isEmpty()) {
        return false;
    }
    const QRectF cover = VisualizerTextureDrawer::coverRect(
            pManager->m_pRenderer->size(), QSizeF(area.size()));
    const QRect own(pWaveform->mapTo(pWaveform->window(), QPoint(0, 0)), pWaveform->size());
    const double x = (own.left() - area.left()) / static_cast<double>(area.width());
    const double y = (own.top() - area.top()) / static_cast<double>(area.height());
    const double w = own.width() / static_cast<double>(area.width());
    const double h = own.height() / static_cast<double>(area.height());
    *pSource = QRectF(cover.left() + x * cover.width(),
            cover.top() + y * cover.height(),
            w * cover.width(),
            h * cover.height());
    *pTexture = pManager->m_pRenderer->texture();
    *pBrightness = static_cast<float>(pManager->m_settings.backgroundBrightness);
    return *pTexture != 0;
}

bool VisualizerManager::waveformBackgroundLabel(QWidget* pWaveform,
        unsigned int* pTexture,
        QSize* pSize,
        QPointF* pTopRight,
        float* pOpacity) {
    VisualizerManager* pManager = s_pInstance;
    if (!pManager || !pManager->m_pRenderer || !pManager->m_pRenderer->isRunning() ||
            pManager->placement() != VisualizerPlacement::BehindWaveforms) {
        return false;
    }
    *pOpacity = pManager->m_pRenderer->presetNameOpacity();
    *pTexture = pManager->m_pRenderer->presetNameTexture();
    if (*pOpacity <= 0.f || *pTexture == 0) {
        return false;
    }
    // Top-right corner of the whole waveform area, relative to this waveform
    // (in widget units; the caller converts to its drawing pixels).
    const QRect area = pManager->backgroundArea();
    const QPoint own = pWaveform->mapTo(pWaveform->window(), QPoint(0, 0));
    constexpr double kMargin = 12.0;
    *pTopRight = QPointF(area.left() + area.width() - own.x() - kMargin,
            area.top() - own.y() + kMargin);
    *pSize = pManager->m_pRenderer->presetNameSize();
    return true;
}

// ---- Separate window ----

QScreen* VisualizerManager::outputScreen() const {
    const QString wanted = m_settings.outputScreen;
    if (wanted.isEmpty() || !m_pVideoOutput->toBool()) {
        return nullptr;
    }
    const QList<QScreen*> screens = QGuiApplication::screens();
    if (wanted == QStringLiteral("*")) {
        // Any screen other than the one Mixxx itself is on.
        QScreen* pOwnScreen = QGuiApplication::primaryScreen();
        const QWidgetList topLevels = QApplication::topLevelWidgets();
        for (QWidget* pWidget : topLevels) {
            if (pWidget->inherits("MixxxMainWindow") && pWidget->screen()) {
                pOwnScreen = pWidget->screen();
                break;
            }
        }
        for (QScreen* pScreen : screens) {
            if (pScreen != pOwnScreen) {
                return pScreen;
            }
        }
        return nullptr;
    }
    for (QScreen* pScreen : screens) {
        if (pScreen->name() == wanted) {
            return pScreen;
        }
    }
    return nullptr;
}

void VisualizerManager::updateOutput() {
    QRect rect;
    QScreen* pScreen = m_pRenderer && m_pRenderer->isRunning() && !m_exiting && VisualizerOutput::isSupported()
            ? outputScreen()
            : nullptr;
    if (pScreen) {
        // In the desktop's physical pixels: the position is not scaled, the size is.
        const QRect geometry = pScreen->geometry();
        rect = QRect(geometry.topLeft(), geometry.size() * pScreen->devicePixelRatio());
    }
    m_outputRect = rect;
    if (m_pRenderer) {
        m_pRenderer->setOutput(rect, m_settings.outputShowPresetName);
    }
}

void VisualizerManager::openWindow() {
    if (m_pWindow || !m_pRenderer) {
        return;
    }
    m_pWindow = new VisualizerWindow(m_pRenderer.get());
    connect(m_pWindow, &VisualizerWindow::keyCommand, this, &VisualizerManager::slotWindowKey);
    connect(m_pWindow, &VisualizerWindow::closed, this, &VisualizerManager::slotWindowClosed);

    // Restore where the window was, as long as that spot is still on a screen.
    const QStringList geometry = m_pConfig->getValueString(kGeometryKey).split(',');
    if (geometry.size() == 4) {
        const QRect rect(geometry[0].toInt(), geometry[1].toInt(), geometry[2].toInt(), geometry[3].toInt());
        for (const QScreen* pScreen : QGuiApplication::screens()) {
            if (pScreen->availableGeometry().intersects(rect) && rect.width() > 100 && rect.height() > 100) {
                m_pWindow->setGeometry(rect);
                break;
            }
        }
    }
    if (m_pConfig->getValue(kFullscreenKey, false)) {
        m_pWindow->showFullScreen();
    } else {
        m_pWindow->show();
    }
    m_pFullscreen->set(m_pWindow->visibility() == QWindow::FullScreen ? 1.0 : 0.0);
    // Make sure it does not open hidden behind the main window.
    m_pWindow->raise();
    m_pWindow->requestActivate();
    QTimer::singleShot(500, m_pWindow, [pWindow = m_pWindow]() {
        if (pWindow) {
            pWindow->raise();
        }
    });
}

void VisualizerManager::closeWindow() {
    if (!m_pWindow) {
        return;
    }
    const bool fullscreen = m_pWindow->visibility() == QWindow::FullScreen;
    m_pConfig->setValue(kFullscreenKey, fullscreen);
    if (!fullscreen) {
        const QRect rect = m_pWindow->geometry();
        m_pConfig->setValue(kGeometryKey,
                QStringLiteral("%1,%2,%3,%4").arg(rect.x()).arg(rect.y()).arg(rect.width()).arg(rect.height()));
    }
    VisualizerWindow* pWindow = m_pWindow;
    m_pWindow.clear();
    pWindow->disconnect(this);
    pWindow->hide();
    pWindow->deleteLater();
    m_pFullscreen->set(0.0);
}

void VisualizerManager::slotWindowClosed() {
    closeWindow();
    if (placement() == VisualizerPlacement::Window) {
        // Closing the only view switches the visualizer off.
        setEnabled(false);
    }
}

void VisualizerManager::toggleFullscreenWindow() {
    if (!m_pRenderer) {
        return;
    }
    if (m_pWindow && m_pWindow->visibility() == QWindow::FullScreen) {
        m_pWindow->showNormal();
        if (placement() != VisualizerPlacement::Window && !m_settings.alsoWindow) {
            closeWindow();
        }
        return;
    }
    openWindow();
    if (m_pWindow) {
        m_pWindow->showFullScreen();
        m_pFullscreen->set(1.0);
    }
}

void VisualizerManager::slotFullscreenChanged(double value) {
    if ((value > 0) != (m_pWindow && m_pWindow->visibility() == QWindow::FullScreen)) {
        toggleFullscreenWindow();
    }
}

void VisualizerManager::slotWindowKey(int key) {
    switch (key) {
    case Qt::Key_N:
    case Qt::Key_Right:
        changePreset(Step::Next);
        break;
    case Qt::Key_P:
    case Qt::Key_Left:
        changePreset(Step::Previous);
        break;
    case Qt::Key_R:
        changePreset(Step::Random);
        break;
    case Qt::Key_L:
        m_pLock->set(m_pLock->toBool() ? 0.0 : 1.0);
        slotLockChanged(m_pLock->get());
        break;
    default:
        break;
    }
}

void VisualizerManager::slotLockChanged(double value) {
    if (m_pRenderer) {
        m_pRenderer->setLocked(value > 0);
    }
}

void VisualizerManager::slotReactivityChanged(double value) {
    if (m_pRenderer) {
        m_pRenderer->setReactivity(value);
    }
}

void VisualizerManager::reloadSettings() {
    const QString oldPath = m_settings.presetPath;
    const int oldHeight = embeddedHeight();
    m_settings = VisualizerSettings::load(m_pConfig);
    if (m_settings.presetPath != oldPath) {
        m_presetCache.clear();
        setActiveFolder(m_settings.presetPath);
    }
    if (m_pRenderer) {
        m_pRenderer->applySettings(m_settings);
    }
    // Album art: the source and style chosen in the preferences, and the
    // tweaks applied straight away.
    m_artFailed = false;
    m_pArtStyle->set(m_settings.artStyle);
    m_pArtStyleLock->set(m_settings.artCycleStyles ? 0.0 : 1.0);
    if (static_cast<int>(m_pSource->get()) != m_settings.source) {
        m_pSource->set(m_settings.source);
        m_artTurn = true;
        if (m_pRenderer) {
            changePreset(Step::Next);
        }
    } else if (m_showingArt) {
        showArt(true, true);
    }
    if (embeddedHeight() != oldHeight) {
        emit embeddedHeightChanged(embeddedHeight());
    }
    updateWindowAndPanels();
}

// ---- Presets ----

const QStringList& VisualizerManager::presetsIn(const QString& folder) {
    auto it = m_presetCache.find(folder);
    if (it != m_presetCache.end()) {
        return it.value();
    }
    QStringList presets;
    QDirIterator files(folder,
            {QStringLiteral("*.milk"), QStringLiteral("*.prjm")},
            QDir::Files,
            QDirIterator::Subdirectories);
    while (files.hasNext()) {
        presets.append(files.next());
    }
    presets.sort(Qt::CaseInsensitive);
    qInfo() << "Visualizer: found" << presets.size() << "presets in" << folder;
    return m_presetCache.insert(folder, presets).value();
}

int VisualizerManager::presetCountIn(const QString& folder) {
    return presetsIn(folder).size();
}

void VisualizerManager::setActiveFolder(const QString& folder) {
    m_activeFolder = folder.isEmpty() ? m_settings.presetPath : folder;
    const QStringList& presets = presetsIn(m_activeFolder);
    m_position = presets.indexOf(m_currentPreset);
    m_pPresetCount->forceSet(presets.size());
}

void VisualizerManager::changePreset(Step step, bool smooth) {
    const auto source = static_cast<VisualizerSource>(m_settings.source);
    const bool wantArt = source == VisualizerSource::AlbumArt ||
            (source == VisualizerSource::Both && m_artTurn);
    if (source == VisualizerSource::Both) {
        m_artTurn = !m_artTurn;
    }
    if (wantArt && !m_artFailed) {
        // Already showing album art: the change steps through the styles
        // (if they are not to change, the preset stays as it is).
        const bool force = !m_showingArt || stepArtStyle(step);
        if (showArt(smooth, force)) {
            return;
        }
        // No covers yet: a preset until one arrives.
    }
    const QStringList& presets = presetsIn(m_activeFolder);
    if (step == Step::Previous) {
        if (!m_history.isEmpty()) {
            const QString previous = m_history.takeLast();
            m_position = presets.indexOf(previous);
            m_currentPreset = previous;
            m_showingArt = false;
            if (m_pRenderer) {
                m_pRenderer->requestPreset(previous, smooth);
            }
            return;
        }
        if (presets.isEmpty()) {
            return;
        }
        m_position = m_position <= 0 ? presets.size() - 1 : m_position - 1;
        loadPreset(presets[m_position], smooth);
        return;
    }
    if (presets.isEmpty()) {
        qWarning() << "Visualizer: no presets in" << m_activeFolder;
        return;
    }
    if (step == Step::Random || m_settings.shuffle) {
        int next = QRandomGenerator::global()->bounded(presets.size());
        if (presets.size() > 1 && next == m_position) {
            next = (next + 1) % presets.size();
        }
        m_position = next;
    } else {
        m_position = (m_position + 1) % presets.size();
    }
    loadPreset(presets[m_position], smooth);
}

void VisualizerManager::loadPreset(const QString& path, bool smooth) {
    if (!m_currentPreset.isEmpty() && m_currentPreset != path) {
        m_history.append(m_currentPreset);
        if (m_history.size() > kMaxHistory) {
            m_history.removeFirst();
        }
    }
    m_currentPreset = path;
    m_showingArt = false;
    if (m_pRenderer) {
        m_pRenderer->requestPreset(path, smooth);
    }
}

void VisualizerManager::slotPresetSwitchRequested(bool hardCut) {
    // projectM's own timer (only when timed changes are on) or a hard cut on a big beat.
    if (m_pLock->toBool() || (!hardCut && !m_settings.autoChange)) {
        return;
    }
    changePreset(Step::Next, !hardCut);
}

void VisualizerManager::slotPresetFailed(const QString& path, const QString& message) {
    qWarning() << "Visualizer: preset failed" << path << message;
    if (path.isEmpty()) {
        // An album art preset (loaded as text): presets until the covers or settings change.
        m_artFailed = true;
        m_showingArt = false;
        m_artKey.clear();
        changePreset(Step::Random, false);
        return;
    }
    auto it = m_presetCache.find(m_activeFolder);
    if (it != m_presetCache.end()) {
        it.value().removeAll(path);
        m_pPresetCount->forceSet(it.value().size());
    }
    if (m_currentPreset == path) {
        m_currentPreset.clear();
    }
    changePreset(Step::Random, false);
}

// ---- Mixer: preset triggers and knob-driven picture changes ----

void VisualizerManager::trigger(const char* pReason, Step step) {
    if (!m_pRenderer || m_pLock->toBool()) {
        return;
    }
    if (m_sinceTrigger.elapsed() < static_cast<qint64>(m_settings.triggerCooldown * 1000)) {
        return;
    }
    m_sinceTrigger.restart();
    qDebug() << "Visualizer: preset change on" << pReason;
    changePreset(step);
}

// ---- Events from the mixer and controllers ----

void VisualizerManager::watchEvent(const QString& group, const QString& item, VisualizerEvent event, bool anyChange) {
    auto* pProxy = new ControlProxy(group, item, this, ControlFlag::NoAssertIfMissing);
    pProxy->connectValueChanged(this, [this, event, anyChange](double value) {
        if (anyChange || value > 0) {
            fireEvent(event);
        }
    });
}

void VisualizerManager::fireEvent(VisualizerEvent event) {
    const auto reaction = static_cast<VisualizerReaction>(
            m_settings.eventReactions[static_cast<int>(event)]);
    switch (reaction) {
    case VisualizerReaction::Nothing:
        return;
    case VisualizerReaction::NextPreset:
        trigger(qPrintable(visualizerEventInfo(static_cast<int>(event)).configId));
        return;
    case VisualizerReaction::RandomPreset:
        trigger(qPrintable(visualizerEventInfo(static_cast<int>(event)).configId), Step::Random);
        return;
    default:
        // Kicks: Flash .. KaleidoscopeKick in that order.
        m_kicks[static_cast<int>(reaction) - static_cast<int>(VisualizerReaction::Flash)] = 1.f;
        return;
    }
}

void VisualizerManager::updateEvents() {
    // Any controller message since the last frame.
    const unsigned int inputs = visualizer::controllerInputCount.load(std::memory_order_relaxed);
    if (inputs != m_lastControllerInputs) {
        m_lastControllerInputs = inputs;
        fireEvent(VisualizerEvent::ControllerButton);
    }
    for (float& kick : m_kicks) {
        kick *= kKickDecay;
    }
    for (double& spin : m_jogSpin) {
        spin *= kKickDecay;
    }
    // Scratching moves the track by itself (no jog messages): use its speed.
    for (int deck = 0; deck < static_cast<int>(m_decks.size()); ++deck) {
        const DeckWatch& watch = *m_decks[deck];
        if (watch.pScratching->toBool()) {
            const double speed = qBound(-1.0, watch.pScratch->get() / 3.0, 1.0);
            double& spin = m_jogSpin[deck % 2];
            if (qAbs(speed) > qAbs(spin)) {
                spin = speed;
            }
        }
    }
}

void VisualizerManager::slotNumberOfDecksChanged(int decks) {
    for (int i = static_cast<int>(m_decks.size()); i < qMin(decks, kWatchedDecks); ++i) {
        connectDeck(i);
    }
}

void VisualizerManager::connectDeck(int deckIndex) {
    const QString group = PlayerManager::groupForDeck(deckIndex);
    auto pWatch = std::make_unique<DeckWatch>();
    pWatch->pPlay = new ControlProxy(group, QStringLiteral("play"), this, ControlFlag::NoAssertIfMissing);
    pWatch->pVolume = new ControlProxy(group, QStringLiteral("volume"), this, ControlFlag::NoAssertIfMissing);
    pWatch->lastVolume = pWatch->pVolume->get();
    const QString eqGroup = QStringLiteral("[EqualizerRack1_%1_Effect1]").arg(group);
    for (int band = 0; band < 3; ++band) {
        pWatch->pEq[band] = poll(eqGroup, QStringLiteral("parameter%1").arg(band + 1));
    }
    const QString filterGroup = QStringLiteral("[QuickEffectRack1_%1]").arg(group);
    pWatch->pFilter = poll(filterGroup, QStringLiteral("super1"));
    pWatch->pFilterEnabled = poll(filterGroup, QStringLiteral("enabled"));
    pWatch->pRate = poll(group, QStringLiteral("rate"));
    pWatch->pOrientation = poll(group, QStringLiteral("orientation"));
    pWatch->pScratching = poll(group, QStringLiteral("scratch2_enable"));
    pWatch->pScratch = poll(group, QStringLiteral("scratch2"));
    pWatch->pCoverRequester = new QObject(this);
    ControlProxy* pPlay = pWatch->pPlay;
    ControlProxy* pVolume = pWatch->pVolume;
    m_decks.push_back(std::move(pWatch));

    // Jog wheel turns (pitch bend / browsing the track): each message adds to the spin.
    auto* pJog = new ControlProxy(group, QStringLiteral("jog"), this, ControlFlag::NoAssertIfMissing);
    pJog->connectValueChanged(this, [this, deckIndex](double value) {
        double& spin = m_jogSpin[deckIndex % 2];
        spin = qBound(-1.5, spin + qBound(-10.0, value, 10.0) * 0.06, 1.5);
    });

    // Events for the visualizer's reactions (preferences).
    watchEvent(QStringLiteral("[QuickEffectRack1_%1]").arg(group), QStringLiteral("enabled"), VisualizerEvent::FilterOn);
    watchEvent(group, QStringLiteral("loop_enabled"), VisualizerEvent::LoopOn);
    watchEvent(group, QStringLiteral("play"), VisualizerEvent::Play, true);
    watchEvent(group, QStringLiteral("sync_enabled"), VisualizerEvent::Sync);
    for (int hotcue = 1; hotcue <= 8; ++hotcue) {
        watchEvent(group, QStringLiteral("hotcue_%1_activate").arg(hotcue), VisualizerEvent::HotCue);
    }

    pPlay->connectValueChanged(this, [this](double) { updatePlayingDecks(); });
    pVolume->connectValueChanged(this, [this, deckIndex](double volume) {
        DeckWatch& deck = *m_decks[deckIndex];
        const double previous = deck.lastVolume;
        deck.lastVolume = volume;
        updatePlayingDecks();
        if (m_settings.changeOnVolumeMax && previous < kVolumeMaxThreshold &&
                volume >= kVolumeMaxThreshold) {
            trigger("channel volume at max");
            return;
        }
        if (m_settings.changeOnFader) {
            const VisualizerFaderScope scope = m_settings.faderScope;
            if (scope == VisualizerFaderScope::AllDecks ||
                    (scope == VisualizerFaderScope::LeftDecks && isLeftDeck(deckIndex)) ||
                    (scope == VisualizerFaderScope::RightDecks && !isLeftDeck(deckIndex))) {
                trigger("channel fader");
            }
        }
    });

    // EQ knobs as preset triggers (picture changes are polled in computeLook()).
    const QString eqGroupForTrigger = QStringLiteral("[EqualizerRack1_%1_Effect1]").arg(group);
    for (int band = 1; band <= 3; ++band) {
        auto* pEq = new ControlProxy(eqGroupForTrigger,
                QStringLiteral("parameter%1").arg(band),
                this,
                ControlFlag::NoAssertIfMissing);
        pEq->connectValueChanged(this, [this, band](double) {
            const bool enabled = (band == 1 && m_settings.changeOnEqLow) ||
                    (band == 2 && m_settings.changeOnEqMid) ||
                    (band == 3 && m_settings.changeOnEqHigh);
            if (enabled) {
                trigger(band == 1 ? "EQ low" : band == 2 ? "EQ mid" : "EQ high");
            }
        });
    }

    if (m_pPlayerManager) {
        Deck* pDeck = m_pPlayerManager->getDeck(deckIndex);
        if (pDeck) {
            connect(pDeck, &BaseTrackPlayer::newTrackLoaded, this, [this, deckIndex](TrackPointer pTrack) {
                requestCover(deckIndex, pTrack);
                if (m_settings.changeOnTrackLoad) {
                    trigger("track loaded");
                }
            });
            connect(pDeck, &BaseTrackPlayer::playerEmpty, this, [this, deckIndex]() {
                requestCover(deckIndex, TrackPointer());
            });
            requestCover(deckIndex, pDeck->getLoadedTrack());
        }
    }
}

void VisualizerManager::updatePlayingDecks() {
    int playing = 0;
    for (const auto& pDeck : m_decks) {
        if (pDeck->pPlay->get() > 0 && pDeck->pVolume->get() > 0) {
            ++playing;
        }
    }
    if (playing == m_playingDecks) {
        return;
    }
    const int oldHeight = embeddedHeight();
    m_playingDecks = playing;
    if (embeddedHeight() != oldHeight) {
        emit embeddedHeightChanged(embeddedHeight());
    }
    if (!m_settings.changeOnPlayingDecks || playing == 0 || !m_pRenderer || m_pLock->toBool()) {
        return;
    }
    // Each number of playing decks can have its own preset folder (a style).
    const QString folder = m_settings.playingDeckFolders[qMin(playing, 4) - 1];
    setActiveFolder(folder);
    m_sinceTrigger.restart();
    qDebug() << "Visualizer:" << playing << "decks playing, using" << m_activeFolder;
    changePreset(Step::Random);
}

VisualizerLook VisualizerManager::computeLook() {
    // 1. Current value of every assignable control, 0 when it is not active.
    //    EQ, filter and tempo are bipolar (-1..+1, 0 = centre), effect knobs
    //    and dry/wet run 0..1.
    std::array<double, kVisualizerKnobCount> value{};
    auto audible = [this](int deck) {
        const DeckWatch& watch = *m_decks[deck];
        return watch.pPlay->get() > 0 ? watch.pVolume->get() : 0.0;
    };
    const int decks = static_cast<int>(m_decks.size());

    // EQs: average over the decks you can hear, weighted by their volume.
    double eqWeight = 0;
    double eq[3] = {0, 0, 0};
    for (int deck = 0; deck < decks; ++deck) {
        const double weight = audible(deck);
        if (weight <= 0) {
            continue;
        }
        eqWeight += weight;
        for (int band = 0; band < 3; ++band) {
            eq[band] += weight * eqDeviation(m_decks[deck]->pEq[band]->get());
        }
    }
    for (int band = 0; band < 3; ++band) {
        value[static_cast<int>(VisualizerKnob::EqLow) + band] = eqWeight > 0 ? eq[band] / eqWeight : 0;
    }

    // Filter knob and tempo slider of each side (left = decks 1/3, right = 2/4).
    for (int side = 0; side < 2; ++side) {
        double filterSum = 0;
        double filterWeight = 0;
        double tempoSum = 0;
        double tempoWeight = 0;
        for (int deck = side; deck < decks; deck += 2) {
            const double weight = audible(deck);
            if (weight <= 0) {
                continue;
            }
            const DeckWatch& watch = *m_decks[deck];
            if (watch.pFilterEnabled->toBool()) { // only while the filter is on
                filterSum += weight * (watch.pFilter->get() - 0.5) * 2.0;
                filterWeight += weight;
            }
            tempoSum += weight * watch.pRate->get();
            tempoWeight += weight;
        }
        value[static_cast<int>(side == 0 ? VisualizerKnob::FilterLeft : VisualizerKnob::FilterRight)] =
                filterWeight > 0 ? filterSum / filterWeight : 0;
        value[static_cast<int>(side == 0 ? VisualizerKnob::TempoLeft : VisualizerKnob::TempoRight)] =
                tempoWeight > 0 ? tempoSum / tempoWeight : 0;
    }

    // Effect units: only while the unit is on and applied to a deck you can hear.
    for (int unit = 0; unit < static_cast<int>(m_fxUnits.size()) && unit < 2; ++unit) {
        const FxUnitWatch& fx = *m_fxUnits[unit];
        bool applied = false;
        for (int deck = 0; deck < decks && deck < kWatchedDecks; ++deck) {
            if (fx.pAssigned[deck]->toBool() && audible(deck) > 0) {
                applied = true;
            }
        }
        applied = applied && fx.pEnabled->toBool();
        bool anyEffectOn = false;
        for (int effect = 0; effect < 3; ++effect) {
            const bool on = applied && fx.pEffectEnabled[effect]->toBool();
            anyEffectOn = anyEffectOn || on;
            const int knob = static_cast<int>(unit == 0 ? VisualizerKnob::Fx1Knob1 : VisualizerKnob::Fx2Knob1) + effect;
            value[knob] = on ? fx.pEffectMeta[effect]->get() : 0;
        }
        value[static_cast<int>(unit == 0 ? VisualizerKnob::Fx1DryWet : VisualizerKnob::Fx2DryWet)] =
                anyEffectOn ? fx.pMix->get() : 0;
    }

    // Jog wheel spin (fading out after each turn) and the crossfader.
    value[static_cast<int>(VisualizerKnob::JogLeft)] = qBound(-1.0, m_jogSpin[0], 1.0);
    value[static_cast<int>(VisualizerKnob::JogRight)] = qBound(-1.0, m_jogSpin[1], 1.0);
    value[static_cast<int>(VisualizerKnob::Crossfader)] = m_pCrossfader->get();

    // 2. Strength controls: they scale how strongly the other controls act.
    //    At rest a strength is x1; a knob turned fully up makes it x3, a
    //    centred control turned fully down (EQ, tempo) makes it x0.
    auto strengthFrom = [this, &value](VisualizerAspect aspect) {
        double total = 0;
        for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
            if (m_settings.knobAspects[knob] == static_cast<int>(aspect)) {
                total += value[knob];
            }
        }
        return qBound(0.0, 1.0 + 2.0 * total, 4.0);
    };
    const double overall = strengthFrom(VisualizerAspect::OverallStrength);
    const double fx1 = strengthFrom(VisualizerAspect::Fx1Strength);
    const double fx2 = strengthFrom(VisualizerAspect::Fx2Strength);

    // 3. Add up the picture controls per aspect (several may drive the same one),
    //    scaled by the master Strength slider, the aspect's own strength and the
    //    strength controls above.
    std::array<double, kVisualizerAspectCount> amount{};
    for (int knob = 0; knob < kVisualizerKnobCount; ++knob) {
        const int aspect = m_settings.knobAspects[knob];
        if (aspect <= 0 || aspect >= kVisualizerPictureAspectCount) {
            continue;
        }
        double scale = m_settings.lookStrength * m_settings.aspectStrength[aspect] * overall;
        if (knob >= static_cast<int>(VisualizerKnob::Fx1Knob1) &&
                knob <= static_cast<int>(VisualizerKnob::Fx1Knob3)) {
            scale *= fx1;
        } else if (knob >= static_cast<int>(VisualizerKnob::Fx2Knob1) &&
                knob <= static_cast<int>(VisualizerKnob::Fx2Knob3)) {
            scale *= fx2;
        }
        amount[aspect] += value[knob] * scale;
    }
    auto sum = [&amount](VisualizerAspect aspect) {
        return amount[static_cast<int>(aspect)];
    };

    // 4. Turn the amounts into picture settings (1.0 = a knob turned all the way).
    VisualizerLook target;
    target.zoom = static_cast<float>(std::pow(2.0, qBound(-2.0, 0.6 * sum(VisualizerAspect::Zoom), 2.0)));
    target.rotation = static_cast<float>(kPi * sum(VisualizerAspect::Rotation));
    target.swirl = static_cast<float>(qBound(-12.0, 5.0 * sum(VisualizerAspect::Swirl), 12.0));
    target.ripple = static_cast<float>(qMin(3.0, std::abs(sum(VisualizerAspect::Ripple))));
    target.kaleidoscope = static_cast<float>(qMin(16.0, 10.0 * std::abs(sum(VisualizerAspect::Kaleidoscope))));
    target.hue = static_cast<float>(kPi * sum(VisualizerAspect::ColorShift));
    target.saturation = static_cast<float>(qBound(0.0, 1.0 + sum(VisualizerAspect::ColorStrength), 3.0));
    target.brightness = static_cast<float>(qBound(0.1, 1.0 + 0.8 * sum(VisualizerAspect::Brightness), 2.5));
    target.reactivity = static_cast<float>(qBound(0.1, 1.0 + sum(VisualizerAspect::Reactivity), 3.0));

    m_look.zoom = glide(m_look.zoom, target.zoom);
    m_look.rotation = glide(m_look.rotation, target.rotation);
    m_look.swirl = glide(m_look.swirl, target.swirl);
    m_look.ripple = glide(m_look.ripple, target.ripple);
    m_look.kaleidoscope = glide(m_look.kaleidoscope, target.kaleidoscope);
    m_look.hue = glide(m_look.hue, target.hue);
    m_look.saturation = glide(m_look.saturation, target.saturation);
    m_look.brightness = glide(m_look.brightness, target.brightness);
    m_look.reactivity = glide(m_look.reactivity, target.reactivity);

    // Event kicks hit at once and fade out by themselves (no gliding in).
    VisualizerLook look = m_look;
    const auto kick = [this](VisualizerReaction reaction) {
        return m_kicks[static_cast<int>(reaction) - static_cast<int>(VisualizerReaction::Flash)];
    };
    look.brightness *= 1.f + 0.8f * kick(VisualizerReaction::Flash);
    look.zoom *= std::pow(2.f, 0.4f * kick(VisualizerReaction::ZoomKick));
    look.rotation += 0.6f * kick(VisualizerReaction::SpinKick);
    look.hue += 1.5f * kick(VisualizerReaction::ColorKick);
    look.ripple += 1.2f * kick(VisualizerReaction::RippleKick);
    if (kick(VisualizerReaction::KaleidoscopeKick) > 0.05f) {
        look.kaleidoscope = qMax(look.kaleidoscope, 2.f + 6.f * kick(VisualizerReaction::KaleidoscopeKick));
    }
    return look;
}

// ---- Album art presets ----

void VisualizerManager::setSource(int source) {
    m_settings.source = qBound(0, source, 2);
    m_pSource->set(m_settings.source);
    m_pConfig->setValue(ConfigKey(kGroup, QStringLiteral("Source")), m_settings.source);
    m_artFailed = false;
    m_artTurn = true;
    if (m_pRenderer) {
        changePreset(Step::Next);
    }
}

double VisualizerManager::deckLoudness(int deckIndex) const {
    const DeckWatch& watch = *m_decks[deckIndex];
    if (watch.pPlay->get() <= 0) {
        return 0.0;
    }
    double gain = watch.pVolume->get();
    // Roughly what the crossfader lets through (orientation 0 = left, 2 = right).
    const int orientation = static_cast<int>(watch.pOrientation->get());
    const double crossfader = m_pCrossfader->get();
    if (orientation == 0) {
        gain *= qBound(0.0, 1.0 - crossfader, 1.0);
    } else if (orientation == 2) {
        gain *= qBound(0.0, 1.0 + crossfader, 1.0);
    }
    return gain;
}

void VisualizerManager::requestCover(int deckIndex, const TrackPointer& pTrack) {
    DeckWatch& deck = *m_decks[deckIndex];
    deck.artTexture.clear();
    deck.trackLocation.clear();
    deck.title.clear();
    if (!pTrack) {
        return;
    }
    deck.trackLocation = pTrack->getLocation();
    const QString artist = pTrack->getArtist();
    const QString title = pTrack->getTitle();
    deck.title = artist.isEmpty() ? title : title.isEmpty() ? artist : artist + QStringLiteral(" - ") + title;
    if (deck.title.isEmpty()) {
        deck.title = pTrack->getFileInfo().baseName();
    }
    if (CoverArtCache::instance()) {
        CoverArtCache::requestUncachedCover(deck.pCoverRequester, pTrack, kArtSize);
    }
}

void VisualizerManager::slotCoverFound(
        const QObject* pRequester, const CoverInfo& coverInfo, const QPixmap& pixmap) {
    for (const auto& pDeck : m_decks) {
        DeckWatch& deck = *pDeck;
        if (deck.pCoverRequester != pRequester) {
            continue;
        }
        if (coverInfo.trackLocation != deck.trackLocation || pixmap.isNull()) {
            return; // a reply for the track loaded before, or no cover
        }
        // Square and centre-cropped, as the presets show it.
        QImage image = pixmap.toImage().scaled(
                kArtSize, kArtSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        image = image.copy((image.width() - kArtSize) / 2,
                             (image.height() - kArtSize) / 2,
                             kArtSize,
                             kArtSize)
                        .convertToFormat(QImage::Format_RGBA8888);
        const std::string name = albumart::textureName(image.constBits(), image.sizeInBytes());
        const QString path = QDir(m_artFolder).filePath(QString::fromStdString(name) + QStringLiteral(".jpg"));
        if (!QFile::exists(path) && !image.convertToFormat(QImage::Format_RGB888).save(path, "JPG", 92)) {
            qWarning() << "Visualizer: could not save the cover to" << path;
            return;
        }
        deck.palette = albumart::extractPalette(
                image.constBits(), image.width(), image.height(), image.bytesPerLine());
        deck.artTexture = name;
        m_artFailed = false;

        // Covers no deck has any more are not needed: projectM keeps the
        // loaded ones in memory, and new presets only use the decks' covers.
        QStringList keep;
        for (const auto& pOther : m_decks) {
            if (!pOther->artTexture.empty()) {
                keep.append(QString::fromStdString(pOther->artTexture) + QStringLiteral(".jpg"));
            }
        }
        QDir artDir(m_artFolder);
        for (const QString& file : artDir.entryList({QStringLiteral("albumart_*")}, QDir::Files)) {
            if (!keep.contains(file)) {
                artDir.remove(file);
            }
        }
        return;
    }
}

bool VisualizerManager::stepArtStyle(Step step) {
    if (!m_settings.artCycleStyles) {
        return false;
    }
    const int current = qBound(0, static_cast<int>(m_pArtStyle->get()), albumart::kStyleCount - 1);
    int next = current;
    if (step == Step::Previous) {
        next = (current + albumart::kStyleCount - 1) % albumart::kStyleCount;
    } else if (step == Step::Random || m_settings.shuffle) {
        next = (current + 1 + QRandomGenerator::global()->bounded(albumart::kStyleCount - 1)) %
                albumart::kStyleCount;
    } else {
        next = (current + 1) % albumart::kStyleCount;
    }
    m_pArtStyle->set(next);
    return true;
}

std::vector<albumart::Layer> VisualizerManager::artLayers(QStringList* pTitles) {
    std::vector<albumart::Layer> layers;
    const int decks = static_cast<int>(m_decks.size());
    auto hasArt = [this](int deck) {
        return !m_decks[deck]->artTexture.empty();
    };
    auto add = [this, &layers, pTitles](int deck, float weight) {
        albumart::Layer layer;
        layer.texture = m_decks[deck]->artTexture;
        layer.palette = m_decks[deck]->palette;
        layer.weight = weight;
        layers.push_back(layer);
        pTitles->append(m_decks[deck]->title);
    };

    const int choice = m_settings.artDecks;
    if (choice >= static_cast<int>(VisualizerArtDecks::Deck1)) {
        const int deck = choice - static_cast<int>(VisualizerArtDecks::Deck1);
        if (deck < decks && hasArt(deck)) {
            add(deck, 1.f);
        }
        return layers;
    }

    // Smooth blend: every cover is in the preset; how much of each shows comes
    // from the faders and crossfader every frame (updateArtBlend), so moving
    // them never needs a new preset.
    if (choice == static_cast<int>(VisualizerArtDecks::Blend) && m_settings.artSmoothBlend) {
        std::vector<int> withArt;
        for (int deck = 0; deck < decks && deck < 4; ++deck) {
            if (hasArt(deck)) {
                withArt.push_back(deck);
            }
        }
        if (withArt.size() >= 2) {
            float shown = 0.f;
            for (const int deck : withArt) {
                add(deck, 1.f);
                layers.back().hostSlot = deck;
                shown += m_blendWeights[deck];
            }
            if (shown <= 0.f) {
                // Nothing blended yet: start with equal shares.
                for (const int deck : withArt) {
                    m_blendWeights[deck] = 1.f / withArt.size();
                }
                m_pRenderer->setHostValues(m_blendWeights);
            }
            return layers;
        }
    }

    double loudest = 0.0;
    int loudestDeck = -1;
    for (int deck = 0; deck < decks; ++deck) {
        const double loudness = hasArt(deck) ? deckLoudness(deck) : 0.0;
        if (loudness > loudest) {
            loudest = loudness;
            loudestDeck = deck;
        }
    }
    if (loudestDeck < 0) {
        // Nothing to hear: keep the cover shown last, or else the first one there is.
        int deck = m_lastArtDeck >= 0 && m_lastArtDeck < decks && hasArt(m_lastArtDeck) ? m_lastArtDeck : -1;
        for (int i = 0; i < decks && deck < 0; ++i) {
            if (hasArt(i)) {
                deck = i;
            }
        }
        if (deck >= 0) {
            add(deck, 1.f);
        }
        return layers;
    }
    m_lastArtDeck = loudestDeck;
    add(loudestDeck, 1.f);
    if (choice == static_cast<int>(VisualizerArtDecks::Loudest)) {
        return layers;
    }
    // Blend: every deck you can hear, in quarters of the loudest one, so
    // small fader moves don't start a new preset.
    for (int deck = 0; deck < decks; ++deck) {
        if (deck == loudestDeck || !hasArt(deck)) {
            continue;
        }
        const float weight = static_cast<float>(std::round(4.0 * deckLoudness(deck) / loudest) / 4.0);
        if (weight > 0.f) {
            add(deck, weight);
        }
    }
    return layers;
}

void VisualizerManager::updateArtBlend() {
    if (!m_showingArt || !m_settings.artSmoothBlend ||
            m_settings.artDecks != static_cast<int>(VisualizerArtDecks::Blend)) {
        return;
    }
    std::array<float, 4> target{};
    float total = 0.f;
    for (int deck = 0; deck < static_cast<int>(m_decks.size()) && deck < 4; ++deck) {
        if (!m_decks[deck]->artTexture.empty()) {
            target[deck] = static_cast<float>(deckLoudness(deck));
            total += target[deck];
        }
    }
    if (total <= 0.f) {
        return; // nothing to hear: keep the last blend
    }
    for (int i = 0; i < 4; ++i) {
        m_blendWeights[i] += (target[i] / total - m_blendWeights[i]) * kBlendGlide;
    }
    m_pRenderer->setHostValues(m_blendWeights);
}

bool VisualizerManager::showArt(bool smooth, bool force) {
    if (!m_pRenderer) {
        return false;
    }
    QStringList titles;
    const std::vector<albumart::Layer> layers = artLayers(&titles);
    if (layers.empty()) {
        return false;
    }
    albumart::Params params = m_settings.artParams;
    params.style = static_cast<albumart::Style>(
            qBound(0, static_cast<int>(m_pArtStyle->get()), albumart::kStyleCount - 1));
    QString key = QString::number(static_cast<int>(params.style));
    for (const albumart::Layer& layer : layers) {
        key += QStringLiteral("|%1:%2").arg(QString::fromStdString(layer.texture)).arg(layer.weight);
    }
    if (!force && m_showingArt && key == m_artKey) {
        return true;
    }
    m_artKey = key;
    m_showingArt = true;
    m_sinceArtChange.restart();
    const std::string preset = albumart::buildPreset(layers, params);
    m_pRenderer->requestPresetData(tr("Album art (%1): %2")
                                           .arg(QString::fromLatin1(albumart::styleName(params.style)),
                                                   titles.join(QStringLiteral(" + "))),
            QByteArray::fromStdString(preset),
            smooth);
    return true;
}

void VisualizerManager::updateArt() {
    if (m_artFailed || m_pLock->toBool() ||
            (m_sinceArtCheck.isValid() && m_sinceArtCheck.elapsed() < kArtCheckMs)) {
        return;
    }
    m_sinceArtCheck.restart();
    if (m_showingArt) {
        // Follow the decks (another cover, other volumes), but not too often:
        // every change blends into a new preset.
        if (m_sinceArtChange.elapsed() >= kArtMinChangeMs) {
            showArt(true, false);
        }
    } else if (static_cast<VisualizerSource>(m_settings.source) == VisualizerSource::AlbumArt) {
        // Showing a preset while waiting for a cover.
        showArt(true, false);
    }
}
