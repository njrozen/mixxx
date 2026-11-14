#pragma once

#include <QElapsedTimer>
#include <QMutex>
#include <QObject>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QWaitCondition>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

#include "visualizer/visualizerlook.h"
#include "visualizer/visualizersettings.h"

class QOffscreenSurface;
class QOpenGLContext;
class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;
class QOpenGLTexture;
class QThread;
class VisualizerOutput;
class VisualizerTextureDrawer;
struct projectm;

/// Runs projectM off screen on its own thread and produces one picture (an
/// OpenGL texture shared with all of Mixxx's OpenGL contexts) that the
/// visualizer window, the skin's visualizer panels and the waveform
/// backgrounds all draw.
///
/// The render thread also owns and draws the video output (VisualizerOutput,
/// the picture alone on a projector or second screen), which therefore keeps
/// running smoothly while the main thread is busy with the library, a search
/// or the skin.
class VisualizerRenderer : public QObject {
    Q_OBJECT
  public:
    VisualizerRenderer();
    ~VisualizerRenderer() override;

    /// Creates the OpenGL context and projectM and starts the render thread.
    /// Returns false (and an error message) if the graphics driver cannot run projectM.
    bool start(QString* pError);
    bool isRunning() const {
        return m_running;
    }

    // Main thread: what to draw. Taken over by the render thread at its next frame.
    void applySettings(const VisualizerSettings& settings);
    void setReactivity(double reactivity);
    void setLocked(bool locked);
    void setLook(const VisualizerLook& look);
    /// Pixel size of the picture; changes take effect on the next frame.
    void setSize(QSize size);
    /// Loads a preset on the next frame.
    void requestPreset(const QString& path, bool smoothTransition);
    /// Loads preset text (an album art preset) on the next frame; `name` is shown as its name.
    void requestPresetData(const QString& name, const QByteArray& data, bool smoothTransition);
    /// Folder with the album covers, searched for textures after the preset textures.
    void setArtFolder(const QString& folder);
    /// Live values for the preset (album art blend weights, see albumart::Layer::hostSlot).
    void setHostValues(const std::array<float, 4>& values);

    /// Asks for a frame (call once per display refresh of the main window).
    /// Skipped to stay at the frame rate from the settings. While the video
    /// output is on, the render thread keeps its own pace and this is not needed.
    void requestFrame();

    /// Video output: the screen area (in physical desktop pixels) the render
    /// thread covers with the picture; an empty rectangle turns it off.
    void setOutput(const QRect& rect, bool showPresetName);

    /// The latest finished picture; valid in any context sharing with Mixxx's.
    unsigned int texture() const;
    QSize size() const;
    /// GPU fence after the given picture (nullptr if none). Views wait on it
    /// on the GPU (glWaitSync) before drawing it, so nobody stalls on glFinish.
    static void* fenceFor(unsigned int texture);

    /// Preset name label for the top-right corner of every view (0 = hidden).
    float presetNameOpacity() const;
    unsigned int presetNameTexture() const;
    QSize presetNameSize() const;

  signals:
    /// A new picture is ready (for views that draw on the main thread).
    void frameRendered();
    /// projectM wants a new preset (preset timer ran out or a hard cut).
    void presetSwitchRequested(bool hardCut);
    void presetFailed(const QString& path, const QString& message);

  private:
    /// Everything the main thread hands over, copied once per frame.
    struct Input {
        VisualizerSettings settings;
        VisualizerLook look;
        double reactivity = 1.0;
        bool locked = false;
        bool settingsDirty = true;
        QSize size{1280, 720};
        QString preset;
        QByteArray presetData; // preset text to load instead of a file
        QString presetName;
        bool smooth = true;
        QString artFolder;
        std::array<float, 4> hostValues{};
        QRect outputRect;
        bool outputShowsName = false;
    };

    // Finished pictures. The render thread draws into one that is neither the
    // latest nor recently handed to a view, so views never see a half-drawn one.
    static constexpr int kSlotCount = 4;
    struct Slot {
        std::unique_ptr<QOpenGLFramebufferObject> pFbo;
        unsigned int texture = 0;
        void* fence = nullptr;
        QSize size;
        qint64 handedOutMs = -1000;
    };

    // Render thread
    void run();
    bool prepareContext(QString* pError);
    void renderFrame(Input& input);
    void presentToOutput(int slot, const Input& input);
    void applySettingsToProjectM(const Input& input);
    void recreateFramebuffers(QSize size);
    int pickSlot();
    void feedAudio(double gain);
    void drawEffects(QOpenGLFramebufferObject* pTarget, const VisualizerLook& look);
    void updatePresetName(const VisualizerSettings& settings);
    void releaseGl();
    QSize adaptedSize(const Input& input);
    float nameOpacity() const;

    std::unique_ptr<QOpenGLContext> m_pContext;
    std::unique_ptr<QOffscreenSurface> m_pSurface;
    std::unique_ptr<QThread> m_pThread;
    bool m_running;

    // Main thread input, guarded by m_inputMutex.
    mutable QMutex m_inputMutex;
    QWaitCondition m_wake;
    Input m_input;
    bool m_frameRequested;
    bool m_stop;
    VisualizerSettings m_settings; // main thread's own copy

    std::atomic<bool> m_outputOn;

    // Published pictures, guarded by s_slotMutex.
    static QMutex s_slotMutex;
    static std::array<Slot, kSlotCount>* s_pSlots;
    mutable std::array<Slot, kSlotCount> m_slots;
    int m_latest;

    // Preset name label (written by the render thread, read by views).
    std::atomic<unsigned int> m_nameTexture;
    std::atomic<int> m_nameWidth;
    std::atomic<int> m_nameHeight;
    std::atomic<qint64> m_nameShownMs; // on m_clock; < 0 = never

    // Render thread only
    std::unique_ptr<QOpenGLFramebufferObject> m_pScene; // projectM draws here
    std::unique_ptr<QOpenGLShaderProgram> m_pEffects;
    std::unique_ptr<QOpenGLTexture> m_pNameTexture;
    std::unique_ptr<QOpenGLTexture> m_pOldNameTexture; // views may still draw it this frame
    std::unique_ptr<VisualizerOutput> m_pOutput;
    std::unique_ptr<VisualizerTextureDrawer> m_pOutputDrawer;
    QString m_presetName;
    bool m_presetNameChanged;
    projectm* m_pProjectM;
    QSize m_size;
    QStringList m_texturePaths; // last given to projectM
    float m_appliedReactivity;
    bool m_useFences; // the context can do GL sync objects (GL 3.2+)
    QElapsedTimer m_frameClock; // since the last rendered frame
    QElapsedTimer m_statsClock; // frame rate in the log, every few seconds
    int m_statsFrames;
    qint64 m_statsWorkNs; // time spent drawing (without waiting for the display)
    // Automatic resolution: share of the wanted size the picture is drawn at.
    double m_autoScale;
    QElapsedTimer m_autoClock; // current measuring window
    int m_autoFrames;
    qint64 m_autoWorkNs;
    qint64 m_autoRaisedMs;    // on m_clock: when the resolution last went up
    qint64 m_autoLoweredMs;    // on m_clock: when it last went down
    qint64 m_autoNoRaiseUntil; // on m_clock
    double m_autoFpsBeforeLower; // > 0: just went down, check that it helped
    bool m_autoNoLower;          // fewer pixels do not help this preset
    QElapsedTimer m_clock;
    std::vector<float> m_audio;
};
