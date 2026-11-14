#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QStringList>
#include <QVector>
#include <array>
#include <memory>

#include "preferences/usersettings.h"
#include "track/track_decl.h"
#include "visualizer/albumartpreset.h"
#include "visualizer/visualizerlook.h"
#include "visualizer/visualizersettings.h"

class ControlObject;
class ControlProxy;
class CoverInfo;
class QPixmap;
class ControlPushButton;
class ControlPotmeter;
class PlayerManager;
class PollingControlProxy;
class QWidget;
class VisualizerRenderer;
class QScreen;
class VisualizerWindow;

/// Owns the projectM visualizer and its [Visualizer] controls:
///   enabled        toggle   visualizer on/off (the VISUALIZER skin button)
///   placement      0..4     current view (reset to the default view when turned on):
///                           0 = own window, 1 = above waveforms,
///                           2 = below waveforms, 3 = behind waveforms,
///                           4 = above the library
///   next_view      button   switch to the next view (right-click on the skin button);
///                           turns the visualizer on (in the default view) when it is off
///   fullscreen     toggle   own window fullscreen
///   video_output   toggle   the video output screen (preferences) shows the picture
///   next_preset    button   next preset (random when shuffle is on)
///   prev_preset    button   previous preset
///   random_preset  button   random preset
///   lock           toggle   keep the current preset; triggers and the timer are ignored
///   reactivity     0..3     how strongly the picture reacts to the music (1 = normal)
///   preset_count   read-only number of presets in the active list
///   source         0..2     0 = MilkDrop presets, 1 = album art of the loaded tracks,
///                           2 = both, taking turns (see VisualizerSource)
///   art_style      0..4     album art style: 0 = cover, 1 = melt, 2 = kaleidoscope, 3 = tunnel,
///                           4 = living photo
///   art_style_lock toggle   keep the album art style when the preset changes;
///                           the covers still follow and blend the decks
///   next_source    button   step through the sources (for controller buttons)
///   next_art_style button   step through the album art styles (for controller buttons)
///   show_above, show_below, show_above_library, show_waveform_area
///                  read-only, used by the skin to show its panels
/// These can be mapped to any MIDI/HID controller like any other Mixxx control.
class VisualizerManager : public QObject {
    Q_OBJECT
  public:
    VisualizerManager(UserSettingsPointer pConfig,
            std::shared_ptr<PlayerManager> pPlayerManager,
            QObject* pParent = nullptr);
    ~VisualizerManager() override;

    static VisualizerManager* instance() {
        return s_pInstance;
    }

    /// Re-reads the [Visualizer] settings (after the preferences are applied).
    void reloadSettings();
    int presetCountIn(const QString& folder);

    VisualizerRenderer* renderer() const {
        return m_pRenderer.get();
    }
    /// Height of the skin's visualizer panels, following the playing decks.
    int embeddedHeight() const;
    /// [Skin],show_library is off: the "above the library" panel fills the library's space.
    bool libraryHidden() const;

    /// Skin panels showing the picture (used to size the picture).
    void registerView(QWidget* pView);
    void unregisterView(QWidget* pView);
    /// Opens the separate window fullscreen, or leaves fullscreen.
    void toggleFullscreenWindow();
    /// Called by the main window when Mixxx is closing: closes the separate window and
    /// the video output, which would otherwise outlive the main window.
    void prepareForExit();
    /// Called by the main window after (re)loading the skin.
    void onSkinLoaded();

    /// For the waveform background: whether `pWaveform` should draw the
    /// visualizer, and which part of the picture covers it.
    static bool waveformBackground(QWidget* pWaveform,
            unsigned int* pTexture,
            QRectF* pSource,
            float* pBrightness);

    /// For the waveform background: the preset name label, if part of it falls
    /// on `pWaveform` (`pTopRight` relative to the widget, in widget units).
    static bool waveformBackgroundLabel(QWidget* pWaveform,
            unsigned int* pTexture,
            QSize* pSize,
            QPointF* pTopRight,
            float* pOpacity);

  signals:
    void embeddedHeightChanged(int height);

  private slots:
    void slotTick();
    void slotEnabledChanged(double value);
    void slotPlacementChanged(double value);
    void slotFullscreenChanged(double value);
    void slotLockChanged(double value);
    void slotReactivityChanged(double value);
    void slotPresetSwitchRequested(bool hardCut);
    void slotPresetFailed(const QString& path, const QString& message);
    void slotWindowKey(int key);
    void slotWindowClosed();
    void slotNumberOfDecksChanged(int decks);
    void slotCoverFound(const QObject* pRequester, const CoverInfo& coverInfo, const QPixmap& pixmap);

  private:
    enum class Step {
        Next,
        Previous,
        Random,
    };

    void setEnabled(bool enabled);
    void startRenderer();
    void stopRenderer();
    void updateWindowAndPanels();
    void openWindow();
    QScreen* outputScreen() const;
    void updateOutput();
    void closeWindow();
    void connectDeck(int deckIndex);

    const QStringList& presetsIn(const QString& folder);
    void setActiveFolder(const QString& folder);
    void changePreset(Step step, bool smooth = true);
    void loadPreset(const QString& path, bool smooth);

    void trigger(const char* pReason, Step step = Step::Next);
    void updatePlayingDecks();
    bool anyViewVisible() const;

    // Mixer / controller events and their reactions (VisualizerEvent)
    void watchEvent(const QString& group, const QString& item, VisualizerEvent event, bool anyChange = false);
    void fireEvent(VisualizerEvent event);
    void updateEvents();
    void updateArtBlend();
    double deckLoudness(int deckIndex) const;

    // Album art presets
    void setSource(int source);
    void requestCover(int deckIndex, const TrackPointer& pTrack);
    bool stepArtStyle(Step step);
    std::vector<albumart::Layer> artLayers(QStringList* pTitles);
    bool showArt(bool smooth, bool force);
    void updateArt();
    VisualizerLook computeLook();
    QRect backgroundArea() const;
    QSize wantedRenderSize() const;
    VisualizerPlacement placement() const;

    UserSettingsPointer m_pConfig;
    std::shared_ptr<PlayerManager> m_pPlayerManager;
    VisualizerSettings m_settings;

    std::unique_ptr<ControlPushButton> m_pEnabled;
    std::unique_ptr<ControlObject> m_pPlacement;
    std::unique_ptr<ControlPushButton> m_pNextView;
    std::unique_ptr<ControlPushButton> m_pFullscreen;
    std::unique_ptr<ControlPushButton> m_pVideoOutput;
    std::unique_ptr<ControlPushButton> m_pNext;
    std::unique_ptr<ControlPushButton> m_pPrevious;
    std::unique_ptr<ControlPushButton> m_pRandom;
    std::unique_ptr<ControlPushButton> m_pLock;
    std::unique_ptr<ControlPotmeter> m_pReactivity;
    std::unique_ptr<ControlObject> m_pPresetCount;
    std::unique_ptr<ControlObject> m_pSource;
    std::unique_ptr<ControlObject> m_pArtStyle;
    std::unique_ptr<ControlPushButton> m_pArtStyleLock;
    std::unique_ptr<ControlPushButton> m_pNextSource;
    std::unique_ptr<ControlPushButton> m_pNextArtStyle;
    std::unique_ptr<ControlObject> m_pShowAbove;
    std::unique_ptr<ControlObject> m_pShowBelow;
    std::unique_ptr<ControlObject> m_pShowAboveLibrary;
    std::unique_ptr<ControlObject> m_pShowWaveformArea;
    ControlProxy* m_pShowWaveforms;
    ControlProxy* m_pShowLibrary;

    std::unique_ptr<VisualizerRenderer> m_pRenderer;
    QPointer<VisualizerWindow> m_pWindow;
    QRect m_outputRect; // screen area the video output covers (empty = off)
    bool m_exiting;
    QList<QPointer<QWidget>> m_views;
    QList<QPointer<QWidget>> m_backgroundWaveforms;
    bool m_tickConnected;

    QHash<QString, QStringList> m_presetCache;
    QString m_activeFolder;
    QString m_currentPreset;
    QStringList m_history;
    int m_position;

    struct DeckWatch {
        ControlProxy* pPlay = nullptr;
        ControlProxy* pVolume = nullptr;
        double lastVolume = 0.0;
        std::unique_ptr<PollingControlProxy> pEq[3];
        std::unique_ptr<PollingControlProxy> pFilter;
        std::unique_ptr<PollingControlProxy> pFilterEnabled;
        std::unique_ptr<PollingControlProxy> pRate;
        std::unique_ptr<PollingControlProxy> pOrientation;
        std::unique_ptr<PollingControlProxy> pScratching; // scratch2_enable
        std::unique_ptr<PollingControlProxy> pScratch;    // scratch2 (speed)
        // Album art of the loaded track
        QObject* pCoverRequester = nullptr; // tells the cover replies of the decks apart
        QString trackLocation;
        QString title;
        std::string artTexture; // empty = no cover
        albumart::Palette palette;
    };
    std::vector<std::unique_ptr<DeckWatch>> m_decks;
    struct FxUnitWatch {
        std::unique_ptr<PollingControlProxy> pEnabled;
        std::unique_ptr<PollingControlProxy> pMix;
        std::unique_ptr<PollingControlProxy> pAssigned[4];
        std::unique_ptr<PollingControlProxy> pEffectEnabled[3];
        std::unique_ptr<PollingControlProxy> pEffectMeta[3];
    };
    std::vector<std::unique_ptr<FxUnitWatch>> m_fxUnits;
    VisualizerLook m_look;
    std::unique_ptr<PollingControlProxy> m_pCrossfader;

    QString m_artFolder;      // the covers, saved for projectM to load
    bool m_showingArt;        // the current preset is an album art preset
    bool m_artFailed;         // projectM refused one; use presets until something changes
    bool m_artTurn;           // VisualizerSource::Both: the next change shows album art
    QString m_artKey;         // what the current album art preset shows
    int m_lastArtDeck;        // deck whose cover was shown last
    QElapsedTimer m_sinceArtChange;
    QElapsedTimer m_sinceArtCheck;
    std::array<float, 4> m_blendWeights{}; // smooth blend: share of each deck's cover

    // Event kicks (VisualizerReaction::Flash .. KaleidoscopeKick), fading out
    std::array<float, 6> m_kicks{};
    std::array<double, 2> m_jogSpin{}; // left / right jog wheels, -1 .. 1, fading out
    unsigned int m_lastControllerInputs = 0;

    int m_playingDecks;
    QElapsedTimer m_sinceTrigger;

    static VisualizerManager* s_pInstance;
};
