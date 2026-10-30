#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSize>
#include <QString>
#include <QStringList>
#include <array>
#include <memory>
#include <vector>

#include "visualizer/visualizerlook.h"
#include "visualizer/visualizersettings.h"

class QOffscreenSurface;
class QOpenGLContext;
class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;
class QOpenGLTexture;
struct projectm;

/// Runs projectM off screen and produces one picture (an OpenGL texture
/// shared with all of Mixxx's OpenGL contexts) that the visualizer window,
/// the skin's visualizer panels and the waveform backgrounds all draw.
class VisualizerRenderer : public QObject {
    Q_OBJECT
  public:
    VisualizerRenderer();
    ~VisualizerRenderer() override;

    /// Creates the OpenGL context and projectM. Returns false (and an error
    /// message) if the graphics driver cannot run projectM.
    bool start(QString* pError);
    bool isRunning() const {
        return m_pProjectM != nullptr;
    }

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
    void setHostValues(const std::array<float, 4>& values) {
        m_hostValues = values;
    }

    /// Renders one frame (call once per display refresh). Skips frames to stay
    /// at the frame rate from the settings; returns whether it rendered.
    bool renderFrame();

    /// GPU fence after the latest picture (nullptr if none). Views wait on it
    /// on the GPU (glWaitSync) before drawing the picture, so rendering never
    /// has to stall the main thread with glFinish.
    static void* pictureFence() {
        return s_pPictureFence;
    }

    /// The finished picture; valid in any context sharing with Mixxx's.
    unsigned int texture() const;
    QSize size() const {
        return m_size;
    }

    /// Preset name label for the top-right corner of every view (0 = hidden).
    float presetNameOpacity() const;
    unsigned int presetNameTexture() const;
    QSize presetNameSize() const;

  signals:
    void frameRendered();
    /// projectM wants a new preset (preset timer ran out or a hard cut).
    void presetSwitchRequested(bool hardCut);
    void presetFailed(const QString& path, const QString& message);

  private:
    void applySettingsToProjectM();
    void recreateFramebuffers();
    void feedAudio();
    void drawEffects();
    void updatePresetName();

    std::unique_ptr<QOpenGLContext> m_pContext;
    std::unique_ptr<QOffscreenSurface> m_pSurface;
    std::unique_ptr<QOpenGLFramebufferObject> m_pScene;  // projectM draws here
    std::unique_ptr<QOpenGLFramebufferObject> m_pOutput; // scene + knob effects
    std::unique_ptr<QOpenGLShaderProgram> m_pEffects;
    std::unique_ptr<QOpenGLTexture> m_pNameTexture;
    QString m_presetName;     // shown in the top-right corner after a preset change
    bool m_presetNameChanged; // texture needs redrawing
    QElapsedTimer m_presetNameClock;
    projectm* m_pProjectM;

    VisualizerSettings m_settings;
    VisualizerLook m_look;
    double m_reactivity;
    bool m_locked;
    bool m_settingsDirty;
    QSize m_size;
    QSize m_requestedSize;
    QString m_pendingPreset;
    QByteArray m_pendingPresetData; // preset text to load instead of a file
    QString m_pendingPresetName;
    bool m_pendingSmooth;
    QString m_artFolder;
    QStringList m_texturePaths; // last given to projectM
    std::array<float, 4> m_hostValues{};
    QElapsedTimer m_frameClock; // since the last rendered frame
    bool m_useFences;           // the context can do GL sync objects (GL 3.2+)
    static void* s_pPictureFence;
    QElapsedTimer m_clock;
    std::vector<float> m_audio;
};
