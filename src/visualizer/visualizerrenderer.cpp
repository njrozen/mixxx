#include "visualizer/visualizerrenderer.h"

#include <projectM-4/projectM.h>

#include <QCoreApplication>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QPainter>
#include <QPainterPath>
#include <QSurfaceFormat>
#include <QThread>
#include <QtDebug>
#include <array>
#include <limits>

#include "moc_visualizerrenderer.cpp"
#include "visualizer/visualizeraudiotap.h"
#include "visualizer/visualizerglew.h"
#include "visualizer/visualizeroutput.h"
#include "visualizer/visualizertexturedrawer.h"


namespace {

// Interleaved stereo samples pulled from the engine per frame at most.
constexpr int kMaxAudioSamplesPerFrame = 32768;

const char* kEffectsVertexShader = R"--(
attribute highp vec2 position;
varying highp vec2 uv;
void main()
{
    uv = position * 0.5 + 0.5;
    gl_Position = vec4(position, 0.0, 1.0);
}
)--";

// Mixer-driven picture adjustments on top of the projectM image.
const char* kEffectsFragmentShader = R"--(
uniform sampler2D scene;
uniform highp float hue;
uniform highp float saturation;
uniform highp float brightness;
uniform highp float zoom;
uniform highp float rotation;
uniform highp float swirl;
uniform highp float ripple;
uniform highp float kaleidoscope;
uniform highp float time;
uniform highp float aspect;
varying highp vec2 uv;

highp vec3 rotateHue(highp vec3 c, highp float a)
{
    const highp vec3 k = vec3(0.57735);
    highp float cosA = cos(a);
    return c * cosA + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - cosA);
}

highp vec2 rotate(highp vec2 p, highp float a)
{
    highp float s = sin(a);
    highp float c = cos(a);
    return vec2(c * p.x - s * p.y, s * p.x + c * p.y);
}

void main()
{
    highp vec2 p = uv - 0.5;
    p.x *= aspect;
    p /= zoom;
    p = rotate(p, rotation);
    highp float r = length(p);
    // Kaleidoscope: fold the angle into mirrored slices.
    if (kaleidoscope >= 2.0) {
        highp float slice = 6.2831853 / floor(kaleidoscope + 0.5);
        highp float a = mod(atan(p.y, p.x), slice);
        a = min(a, slice - a);
        p = r * vec2(cos(a), sin(a));
    }
    // Swirl: twist more towards the centre; the sign sets the direction.
    p = rotate(p, swirl * max(0.0, 0.8 - r));
    // Ripple: water-like wobble.
    p += ripple * 0.03 * vec2(sin(time * 2.7 + p.y * 18.0), cos(time * 2.1 + p.x * 18.0));
    p.x /= aspect;
    highp vec3 color = texture2D(scene, p + 0.5).rgb;
    color = rotateHue(color, hue);
    highp float grey = dot(color, vec3(0.299, 0.587, 0.114));
    color = mix(vec3(grey), color, saturation);
    gl_FragColor = vec4(clamp(color * brightness, 0.0, 1.0), 1.0);
}
)--";

constexpr qint64 kPresetNameFadeInMs = 300;
constexpr qint64 kPresetNameHoldMs = 4000;
constexpr qint64 kPresetNameFadeOutMs = 1000;

void onPresetSwitchRequested(bool isHardCut, void* pUserData) {
    emit static_cast<VisualizerRenderer*>(pUserData)->presetSwitchRequested(isHardCut);
}

void onPresetSwitchFailed(const char* pFilename, const char* pMessage, void* pUserData) {
    emit static_cast<VisualizerRenderer*>(pUserData)->presetFailed(
            QString::fromUtf8(pFilename), QString::fromUtf8(pMessage));
}

} // namespace

// A picture handed to a view this recently is not drawn over, since the view
// may still be drawing it.
constexpr qint64 kHandedOutGuardMs = 100;
constexpr qint64 kStatsIntervalMs = 10000;

// Automatic resolution
constexpr qint64 kAutoWindowMs = 2000;      // measured over this long
constexpr double kAutoMinScale = 0.4;
constexpr double kAutoLowerStep = 0.8;
constexpr double kAutoRaiseStep = 1.15;
constexpr qint64 kAutoRaiseAfterMs = 8000;   // smooth for this long: try going up again
constexpr qint64 kAutoRaiseFailedMs = 6000; // a drop this soon after going up: it was too much
constexpr qint64 kAutoRaiseHoldMs = 60000;  // ... so stay down for this long

QMutex VisualizerRenderer::s_slotMutex;
std::array<VisualizerRenderer::Slot, VisualizerRenderer::kSlotCount>* VisualizerRenderer::s_pSlots = nullptr;

VisualizerRenderer::VisualizerRenderer()
        : m_running(false),
          m_frameRequested(false),
          m_stop(false),
          m_outputOn(false),
          m_latest(-1),
          m_nameTexture(0),
          m_nameWidth(0),
          m_nameHeight(0),
          m_nameShownMs(-1),
          m_presetNameChanged(false),
          m_pProjectM(nullptr),
          m_statsFrames(0),
          m_statsWorkNs(0),
          m_autoScale(1.0),
          m_autoFrames(0),
          m_autoWorkNs(0),
          m_autoRaisedMs(-kAutoRaiseHoldMs),
          m_autoLoweredMs(0),
          m_autoNoRaiseUntil(0),
          m_autoFpsBeforeLower(0.0),
          m_autoNoLower(false),
          m_appliedReactivity(-1.f),
          m_useFences(false) {
    m_audio.resize(kMaxAudioSamplesPerFrame);
}

VisualizerRenderer::~VisualizerRenderer() {
    if (m_pThread) {
        {
            QMutexLocker lock(&m_inputMutex);
            m_stop = true;
            m_wake.wakeAll();
        }
        // The thread releases its OpenGL objects and hands the context back.
        m_pThread->wait();
        m_pThread.reset();
    } else if (m_pContext && m_pContext->makeCurrent(m_pSurface.get())) {
        // Started only halfway.
        releaseGl();
        m_pContext->doneCurrent();
    }
    VisualizerAudioTap::setActive(false);
    QMutexLocker lock(&s_slotMutex);
    if (s_pSlots == &m_slots) {
        s_pSlots = nullptr;
    }
}

bool VisualizerRenderer::start(QString* pError) {
    if (m_running) {
        return true;
    }
    // Same format as Mixxx's other OpenGL views and shared with them, so the
    // finished picture can be drawn by the skin and the waveforms.
    m_pContext = std::make_unique<QOpenGLContext>();
    m_pContext->setFormat(QSurfaceFormat::defaultFormat());
    m_pContext->setShareContext(QOpenGLContext::globalShareContext());
    if (!m_pContext->create()) {
        *pError = tr("Could not create an OpenGL context.");
        return false;
    }
    m_pSurface = std::make_unique<QOffscreenSurface>();
    m_pSurface->setFormat(m_pContext->format());
    m_pSurface->create();
    if (!m_pContext->makeCurrent(m_pSurface.get())) {
        *pError = tr("Could not activate the OpenGL context.");
        return false;
    }
    const bool prepared = prepareContext(pError);
    m_pContext->doneCurrent();
    if (!prepared) {
        return false;
    }
    if (!QOpenGLContext::supportsThreadedOpenGL()) {
        qWarning() << "Visualizer: the graphics driver may not support OpenGL on a second thread";
    }

    m_clock.start();
    {
        QMutexLocker lock(&s_slotMutex);
        s_pSlots = &m_slots;
    }
    m_pThread.reset(QThread::create([this]() { run(); }));
    m_pThread->setObjectName(QStringLiteral("VisualizerRender"));
    m_pContext->moveToThread(m_pThread.get());
    // Above the main thread, so a busy library or skin does not slow the picture
    // down (the audio engine still runs far above both).
    m_pThread->start(QThread::HighPriority);
    m_running = true;
    VisualizerAudioTap::setActive(true);
    return true;
}

bool VisualizerRenderer::prepareContext(QString* pError) {
    const QSurfaceFormat format = m_pContext->format();
    const char* pGlewError = nullptr;
    if (!visualizerInitGlew(&pGlewError)) {
        *pError = tr("Could not load OpenGL functions: %1")
                          .arg(QString::fromUtf8(pGlewError ? pGlewError : "unknown"));
        return false;
    }
    m_pProjectM = projectm_create();
    if (!m_pProjectM) {
        *pError = tr("projectM could not start. The graphics driver must support "
                     "OpenGL 3.3 (got %1.%2).")
                          .arg(format.majorVersion())
                          .arg(format.minorVersion());
        return false;
    }
    // Sync objects need OpenGL 3.2 (or GLES 3).
    m_useFences = format.version() >= qMakePair(3, 2) || m_pContext->isOpenGLES();
    qInfo() << "Visualizer: projectM" << projectm_get_version_string() << "on OpenGL"
            << format.majorVersion() << "." << format.minorVersion()
            << (format.profile() == QSurfaceFormat::CoreProfile ? "core" : "compatibility");
    projectm_set_preset_switch_requested_event_callback(m_pProjectM, &onPresetSwitchRequested, this);
    projectm_set_preset_switch_failed_event_callback(m_pProjectM, &onPresetSwitchFailed, this);

    m_pEffects = std::make_unique<QOpenGLShaderProgram>();
    m_pEffects->addShaderFromSourceCode(QOpenGLShader::Vertex, kEffectsVertexShader);
    m_pEffects->addShaderFromSourceCode(QOpenGLShader::Fragment, kEffectsFragmentShader);
    if (!m_pEffects->link()) {
        qWarning() << "Visualizer: effect shader failed:" << m_pEffects->log();
        m_pEffects.reset();
    }
    m_size = QSize();
    return true;
}

void VisualizerRenderer::releaseGl() {
    {
        QMutexLocker lock(&s_slotMutex);
        m_latest = -1;
        for (Slot& slot : m_slots) {
            if (slot.fence) {
                m_pContext->extraFunctions()->glDeleteSync(static_cast<GLsync>(slot.fence));
            }
            slot = Slot();
        }
    }
    m_nameTexture = 0;
    if (m_pProjectM) {
        projectm_destroy(m_pProjectM);
        m_pProjectM = nullptr;
    }
    m_pOutput.reset();
    m_pOutputDrawer.reset();
    m_pEffects.reset();
    m_pNameTexture.reset();
    m_pOldNameTexture.reset();
    m_pScene.reset();
}

// ---- Main thread: input ----

void VisualizerRenderer::applySettings(const VisualizerSettings& settings) {
    m_settings = settings;
    QMutexLocker lock(&m_inputMutex);
    m_input.settings = settings;
    m_input.settingsDirty = true;
}

void VisualizerRenderer::setReactivity(double reactivity) {
    QMutexLocker lock(&m_inputMutex);
    m_input.reactivity = reactivity;
}

void VisualizerRenderer::setLocked(bool locked) {
    QMutexLocker lock(&m_inputMutex);
    m_input.locked = locked;
    m_input.settingsDirty = true;
}

void VisualizerRenderer::setLook(const VisualizerLook& look) {
    QMutexLocker lock(&m_inputMutex);
    m_input.look = look;
}

void VisualizerRenderer::setSize(QSize size) {
    // Round to a multiple of 16 so small window drags don't recreate buffers every frame.
    const int w = qBound(160, (size.width() + 15) / 16 * 16, 3840);
    const int h = qBound(90, (size.height() + 15) / 16 * 16, 2160);
    QMutexLocker lock(&m_inputMutex);
    m_input.size = QSize(w, h);
}

void VisualizerRenderer::requestPreset(const QString& path, bool smoothTransition) {
    QMutexLocker lock(&m_inputMutex);
    m_input.preset = path;
    m_input.presetData.clear();
    m_input.smooth = smoothTransition;
}

void VisualizerRenderer::requestPresetData(const QString& name, const QByteArray& data, bool smoothTransition) {
    QMutexLocker lock(&m_inputMutex);
    m_input.preset.clear();
    m_input.presetData = data;
    m_input.presetName = name;
    m_input.smooth = smoothTransition;
}

void VisualizerRenderer::setArtFolder(const QString& folder) {
    QMutexLocker lock(&m_inputMutex);
    if (folder != m_input.artFolder) {
        m_input.artFolder = folder;
        m_input.settingsDirty = true;
    }
}

void VisualizerRenderer::setHostValues(const std::array<float, 4>& values) {
    QMutexLocker lock(&m_inputMutex);
    m_input.hostValues = values;
}

void VisualizerRenderer::requestFrame() {
    QMutexLocker lock(&m_inputMutex);
    m_frameRequested = true;
    m_wake.wakeAll();
}

void VisualizerRenderer::setOutput(const QRect& rect, bool showPresetName) {
    QMutexLocker lock(&m_inputMutex);
    m_input.outputRect = rect.isEmpty() ? QRect() : rect;
    m_input.outputShowsName = showPresetName;
    m_outputOn = !rect.isEmpty();
    m_wake.wakeAll();
}

// ---- Views: the finished picture ----

unsigned int VisualizerRenderer::texture() const {
    QMutexLocker lock(&s_slotMutex);
    if (m_latest < 0) {
        return 0;
    }
    Slot& slot = m_slots[m_latest];
    slot.handedOutMs = m_clock.elapsed();
    return slot.texture;
}

QSize VisualizerRenderer::size() const {
    QMutexLocker lock(&s_slotMutex);
    return m_latest < 0 ? QSize() : m_slots[m_latest].size;
}

void* VisualizerRenderer::fenceFor(unsigned int texture) {
    QMutexLocker lock(&s_slotMutex);
    if (!s_pSlots || texture == 0) {
        return nullptr;
    }
    for (const Slot& slot : *s_pSlots) {
        if (slot.texture == texture) {
            return slot.fence;
        }
    }
    return nullptr;
}

float VisualizerRenderer::nameOpacity() const {
    const qint64 shown = m_nameShownMs;
    if (shown < 0 || m_nameTexture == 0) {
        return 0.f;
    }
    const qint64 elapsed = m_clock.elapsed() - shown;
    const qint64 total = kPresetNameFadeInMs + kPresetNameHoldMs + kPresetNameFadeOutMs;
    if (elapsed >= total) {
        return 0.f;
    }
    if (elapsed < kPresetNameFadeInMs) {
        return static_cast<float>(elapsed) / kPresetNameFadeInMs;
    }
    if (elapsed > kPresetNameFadeInMs + kPresetNameHoldMs) {
        return static_cast<float>(total - elapsed) / kPresetNameFadeOutMs;
    }
    return 1.f;
}

float VisualizerRenderer::presetNameOpacity() const {
    return m_settings.showPresetName ? nameOpacity() : 0.f;
}

unsigned int VisualizerRenderer::presetNameTexture() const {
    return m_nameTexture;
}

QSize VisualizerRenderer::presetNameSize() const {
    return QSize(m_nameWidth, m_nameHeight);
}

// ---- Render thread ----

void VisualizerRenderer::run() {
    m_pContext->makeCurrent(m_pSurface.get());
    m_pOutput = std::make_unique<VisualizerOutput>();
    m_pOutputDrawer = std::make_unique<VisualizerTextureDrawer>();
    m_pOutputDrawer->initialize();
    Input input;
    while (true) {
        {
            QMutexLocker lock(&m_inputMutex);
            while (!m_stop) {
                const int fps = m_input.settings.fps;
                const qint64 interval = fps > 0 ? 1000 / fps : 0;
                const qint64 since = m_frameClock.isValid()
                        ? m_frameClock.elapsed()
                        : std::numeric_limits<qint64>::max() / 2;
                if (m_outputOn) {
                    // Own pace: the output's buffer swap waits for the display.
                    const qint64 wait = interval - since - 1;
                    if (wait <= 0) {
                        break;
                    }
                    m_wake.wait(&m_inputMutex, static_cast<unsigned long>(wait));
                } else if (m_frameRequested) {
                    m_frameRequested = false;
                    // Only as often as the frame rate setting asks for (the display may tick faster).
                    if (since >= interval - 2) {
                        break;
                    }
                } else {
                    m_wake.wait(&m_inputMutex);
                }
            }
            if (m_stop) {
                break;
            }
            if (m_input.settingsDirty) {
                m_input.settingsDirty = false;
                input.settings = m_input.settings;
                input.artFolder = m_input.artFolder;
                input.locked = m_input.locked;
                input.settingsDirty = true;
            }
            input.look = m_input.look;
            input.reactivity = m_input.reactivity;
            input.size = m_input.size;
            input.hostValues = m_input.hostValues;
            input.outputRect = m_input.outputRect;
            input.outputShowsName = m_input.outputShowsName;
            if (!m_input.preset.isEmpty() || !m_input.presetData.isEmpty()) {
                input.preset = std::move(m_input.preset);
                input.presetData = std::move(m_input.presetData);
                input.presetName = m_input.presetName;
                input.smooth = m_input.smooth;
                m_input.preset.clear();
                m_input.presetData.clear();
            }
        }
        renderFrame(input);
    }
    releaseGl();
    m_pContext->doneCurrent();
    // Back to the main thread, which deletes it.
    m_pContext->moveToThread(QCoreApplication::instance()->thread());
}

void VisualizerRenderer::renderFrame(Input& input) {
    m_frameClock.start();
    if (!m_pProjectM) {
        return;
    }
    // Never draw without the context (e.g. the off-screen surface is gone while Mixxx closes).
    if (!m_pContext->makeCurrent(m_pSurface.get())) {
        return;
    }
    const QSize size = adaptedSize(input);
    if (size != m_size || !m_pScene) {
        recreateFramebuffers(size);
    }
    if (input.settingsDirty) {
        input.settingsDirty = false;
        applySettingsToProjectM(input);
    }
    // A mixer control set to "Reactivity" also changes the beat sensitivity.
    const float reactivity = static_cast<float>(input.reactivity * input.look.reactivity);
    if (qAbs(reactivity - m_appliedReactivity) > 0.02f) {
        m_appliedReactivity = reactivity;
        projectm_set_beat_sensitivity(m_pProjectM, reactivity);
    }
    if (!input.preset.isEmpty() || !input.presetData.isEmpty()) {
        // Another preset may be lighter or heavier: let the resolution find out again.
        m_autoNoRaiseUntil = 0;
        m_autoNoLower = false;
        m_autoFpsBeforeLower = 0.0;
    }
    if (!input.preset.isEmpty()) {
        const QByteArray path = input.preset.toUtf8();
        projectm_load_preset_file(m_pProjectM, path.constData(), input.smooth);
        m_presetName = QFileInfo(input.preset).completeBaseName();
        input.preset.clear();
        m_presetNameChanged = true;
        qInfo() << "Visualizer: preset" << m_presetName;
    } else if (!input.presetData.isEmpty()) {
        projectm_load_preset_data(m_pProjectM, input.presetData.constData(), input.smooth);
        m_presetName = input.presetName;
        input.presetData.clear();
        m_presetNameChanged = true;
        qInfo() << "Visualizer: preset" << m_presetName;
    }
    // Reactivity also scales the signal, so quiet mixes still move the picture.
    feedAudio(qBound(0.1, static_cast<double>(reactivity), 4.0));
    projectm_set_host_values(m_pProjectM,
            input.hostValues.data(),
            static_cast<unsigned int>(input.hostValues.size()));
    projectm_opengl_render_frame_fbo(m_pProjectM, m_pScene->handle());

    const int slotIndex = pickSlot();
    Slot& slot = m_slots[slotIndex];
    void* pOldFence = nullptr;
    {
        QMutexLocker lock(&s_slotMutex);
        pOldFence = slot.fence;
        slot.fence = nullptr;
    }
    QOpenGLExtraFunctions* pGl = m_pContext->extraFunctions();
    if (pOldFence) {
        pGl->glDeleteSync(static_cast<GLsync>(pOldFence));
    }
    drawEffects(slot.pFbo.get(), input.look);
    updatePresetName(input.settings);
    // The picture is read by other contexts right after this. With sync
    // objects they wait for it on the GPU (VisualizerTextureDrawer), so
    // nobody has to stall until the GPU has finished.
    void* pFence = nullptr;
    if (m_useFences) {
        pFence = pGl->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        pGl->glFlush();
    } else {
        pGl->glFinish();
    }
    {
        QMutexLocker lock(&s_slotMutex);
        slot.fence = pFence;
        slot.size = m_size;
        m_latest = slotIndex;
    }
    const qint64 workNs = m_frameClock.nsecsElapsed();
    m_statsWorkNs += workNs;
    ++m_statsFrames;
    m_autoWorkNs += workNs;
    ++m_autoFrames;
    presentToOutput(slotIndex, input);
    emit frameRendered();
    if (!m_statsClock.isValid()) {
        m_statsClock.start();
    } else if (m_statsClock.elapsed() >= kStatsIntervalMs) {
        qDebug().nospace() << "Visualizer: " << qRound(m_statsFrames * 1000.0 / m_statsClock.elapsed())
                           << " fps at " << m_size.width() << "x" << m_size.height() << ", "
                           << qRound(m_statsWorkNs / 1e4 / m_statsFrames) / 100.0 << " ms per frame"
                           << (m_pOutput->isOpen() ? ", video output on" : "");
        m_statsClock.start();
        m_statsFrames = 0;
        m_statsWorkNs = 0;
    }
}

QSize VisualizerRenderer::adaptedSize(const Input& input) {
    const int fps = input.settings.fps;
    if (!input.settings.autoResolution || fps <= 0) {
        m_autoScale = 1.0;
        m_autoClock.invalidate();
        return input.size;
    }
    if (!m_autoClock.isValid()) {
        m_autoClock.start();
        m_autoFrames = 0;
        m_autoWorkNs = 0;
    } else if (m_autoClock.elapsed() >= kAutoWindowMs && m_autoFrames > 0) {
        const double frameMs = 1000.0 / fps;
        const double reachedFps = m_autoFrames * 1000.0 / m_autoClock.elapsed();
        const double workMs = m_autoWorkNs / 1e6 / m_autoFrames;
        const qint64 now = m_clock.elapsed();
        // Too slow because drawing takes too long (and not because the display
        // or the main window asks for fewer frames): fewer pixels.
        if (m_autoFpsBeforeLower > 0.0 && reachedFps < 1.1 * m_autoFpsBeforeLower) {
            // Fewer pixels made no difference: this preset is heavy on the
            // processor instead. Back to the sharper picture.
            m_autoScale = qMin(1.0, m_autoScale / kAutoLowerStep);
            m_autoNoLower = true;
            m_autoFpsBeforeLower = 0.0;
        } else if (reachedFps < 0.85 * fps && workMs > 0.6 * frameMs &&
                m_autoScale > kAutoMinScale && !m_autoNoLower) {
            m_autoFpsBeforeLower = reachedFps;
            m_autoLoweredMs = now;
            m_autoScale = qMax(kAutoMinScale, m_autoScale * kAutoLowerStep);
            if (now - m_autoRaisedMs < kAutoRaiseFailedMs) {
                m_autoNoRaiseUntil = now + kAutoRaiseHoldMs;
            }
        } else if (m_autoFpsBeforeLower > 0.0) {
            m_autoFpsBeforeLower = 0.0; // it helped
        } else if (reachedFps >= 0.95 * fps && m_autoScale < 1.0 && now >= m_autoNoRaiseUntil &&
                now - m_autoLoweredMs >= kAutoRaiseAfterMs) {
            // Holding the frame rate for a while: try a sharper picture again.
            m_autoScale = qMin(1.0, m_autoScale * kAutoRaiseStep);
            m_autoRaisedMs = now;
        }
        m_autoClock.start();
        m_autoFrames = 0;
        m_autoWorkNs = 0;
    }
    if (m_autoScale >= 1.0) {
        return input.size;
    }
    // Multiples of 16, like the wanted size.
    return QSize(qMax(160, qRound(input.size.width() * m_autoScale / 16) * 16),
            qMax(96, qRound(input.size.height() * m_autoScale / 16) * 16));
}

int VisualizerRenderer::pickSlot() {
    const qint64 now = m_clock.elapsed();
    QMutexLocker lock(&s_slotMutex);
    int oldest = -1;
    for (int i = 0; i < kSlotCount; ++i) {
        if (i == m_latest) {
            continue;
        }
        if (now - m_slots[i].handedOutMs >= kHandedOutGuardMs) {
            return i;
        }
        if (oldest < 0 || m_slots[i].handedOutMs < m_slots[oldest].handedOutMs) {
            oldest = i;
        }
    }
    return oldest;
}

void VisualizerRenderer::presentToOutput(int slotIndex, const Input& input) {
    if (input.outputRect != m_pOutput->rect()) {
        // Turned on or off, or moved to another screen.
        m_pOutput->close();
        if (!input.outputRect.isEmpty()) {
            if (m_pOutput->open(input.outputRect)) {
                qInfo() << "Visualizer: video output on" << input.outputRect;
            } else {
                qWarning() << "Visualizer: could not open the video output on" << input.outputRect;
            }
        }
    }
    if (!m_pOutput->isOpen()) {
        return;
    }
    if (m_pOutput->beginFrame()) {
        const QSize pixels = m_pOutput->pixelSize();
        QOpenGLFunctions* pGl = m_pContext->functions();
        pGl->glBindFramebuffer(GL_FRAMEBUFFER, 0);
        pGl->glViewport(0, 0, pixels.width(), pixels.height());
        pGl->glClearColor(0.f, 0.f, 0.f, 1.f);
        pGl->glClear(GL_COLOR_BUFFER_BIT);
        m_pOutputDrawer->draw(m_slots[slotIndex].texture,
                VisualizerTextureDrawer::coverRect(m_size, QSizeF(pixels)));
        if (input.outputShowsName && input.settings.showPresetName) {
            // Preset name in the top-right corner after a preset change.
            const double margin = pixels.height() / 60.0;
            m_pOutputDrawer->drawLabel(m_nameTexture,
                    QSizeF(m_nameWidth, m_nameHeight),
                    QSizeF(pixels),
                    QPointF(pixels.width() - margin, margin),
                    nameOpacity());
        }
        m_pOutput->endFrame();
    }
    // Back to the off-screen surface for the next picture.
    m_pContext->makeCurrent(m_pSurface.get());
}

void VisualizerRenderer::applySettingsToProjectM(const Input& input) {
    const VisualizerSettings& s = input.settings;
    projectm_set_fps(m_pProjectM, s.fps);
    projectm_set_mesh_size(m_pProjectM,
            VisualizerSettings::kMeshSizes[s.meshQuality][0],
            VisualizerSettings::kMeshSizes[s.meshQuality][1]);
    // With timed changes off, projectM's own timer never runs out; presets
    // then only change through triggers, hard cuts or manual control.
    projectm_set_preset_duration(m_pProjectM, s.autoChange ? s.presetDuration : 1e7);
    projectm_set_soft_cut_duration(m_pProjectM, s.softCutDuration);
    projectm_set_hard_cut_enabled(m_pProjectM, s.hardCutOnBeats);
    projectm_set_hard_cut_sensitivity(m_pProjectM, static_cast<float>(s.hardCutSensitivity));
    projectm_set_preset_locked(m_pProjectM, input.locked);
    projectm_set_aspect_correction(m_pProjectM, true);

    // Setting the paths reloads every texture, so only do it when they change.
    QStringList texturePaths = {s.texturePath, s.presetPath};
    if (!input.artFolder.isEmpty()) {
        texturePaths.append(input.artFolder);
    }
    if (texturePaths != m_texturePaths) {
        m_texturePaths = texturePaths;
        std::vector<QByteArray> utf8;
        std::vector<const char*> paths;
        for (const QString& path : texturePaths) {
            utf8.push_back(path.toUtf8());
        }
        for (const QByteArray& path : utf8) {
            paths.push_back(path.constData());
        }
        projectm_set_texture_search_paths(m_pProjectM, paths.data(), paths.size());
    }
}

void VisualizerRenderer::recreateFramebuffers(QSize size) {
    m_size = size;
    QOpenGLFramebufferObjectFormat format;
    format.setAttachment(QOpenGLFramebufferObject::NoAttachment);
    format.setInternalTextureFormat(GL_RGBA8);
    m_pScene = std::make_unique<QOpenGLFramebufferObject>(m_size, format);
    std::array<std::unique_ptr<QOpenGLFramebufferObject>, kSlotCount> outputs;
    for (auto& pOutput : outputs) {
        pOutput = std::make_unique<QOpenGLFramebufferObject>(m_size, format);
    }

    QOpenGLFunctions* pGl = m_pContext->functions();
    auto setUp = [pGl](GLuint texture) {
        pGl->glBindTexture(GL_TEXTURE_2D, texture);
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        // Mirroring hides the edges when the picture is zoomed out or swirled.
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
    };
    setUp(m_pScene->texture());
    for (const auto& pOutput : outputs) {
        setUp(pOutput->texture());
    }
    pGl->glBindTexture(GL_TEXTURE_2D, 0);

    std::array<void*, kSlotCount> oldFences{};
    std::array<std::unique_ptr<QOpenGLFramebufferObject>, kSlotCount> oldOutputs;
    {
        QMutexLocker lock(&s_slotMutex);
        m_latest = -1;
        for (int i = 0; i < kSlotCount; ++i) {
            oldFences[i] = m_slots[i].fence;
            oldOutputs[i] = std::move(m_slots[i].pFbo);
            m_slots[i].pFbo = std::move(outputs[i]);
            m_slots[i].texture = m_slots[i].pFbo->texture();
            m_slots[i].fence = nullptr;
            m_slots[i].size = m_size;
        }
    }
    for (void* pFence : oldFences) {
        if (pFence) {
            m_pContext->extraFunctions()->glDeleteSync(static_cast<GLsync>(pFence));
        }
    }
    projectm_set_window_size(m_pProjectM,
            static_cast<size_t>(m_size.width()),
            static_cast<size_t>(m_size.height()));
}

void VisualizerRenderer::feedAudio(double gain) {
    const int samples = VisualizerAudioTap::read(m_audio.data(), kMaxAudioSamplesPerFrame);
    if (samples <= 0) {
        return;
    }
    if (gain != 1.0) {
        const float factor = static_cast<float>(gain);
        for (int i = 0; i < samples; ++i) {
            m_audio[i] *= factor;
        }
    }
    const unsigned int maxFrames = projectm_pcm_get_max_samples();
    unsigned int frames = static_cast<unsigned int>(samples / 2);
    const float* pData = m_audio.data();
    while (frames > 0) {
        const unsigned int chunk = qMin(frames, maxFrames);
        projectm_pcm_add_float(m_pProjectM, pData, chunk, PROJECTM_STEREO);
        pData += chunk * 2;
        frames -= chunk;
    }
}

void VisualizerRenderer::drawEffects(QOpenGLFramebufferObject* pTarget, const VisualizerLook& look) {
    QOpenGLFunctions* pGl = m_pContext->functions();
    pTarget->bind();
    pGl->glViewport(0, 0, m_size.width(), m_size.height());
    pGl->glDisable(GL_BLEND);
    pGl->glDisable(GL_DEPTH_TEST);
    pGl->glActiveTexture(GL_TEXTURE0);
    pGl->glBindTexture(GL_TEXTURE_2D, m_pScene->texture());

    if (m_pEffects) {
        const std::array<float, 8> positions = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f};
        m_pEffects->bind();
        const int positionLocation = m_pEffects->attributeLocation("position");
        m_pEffects->setUniformValue("scene", 0);
        m_pEffects->setUniformValue("hue", look.hue);
        m_pEffects->setUniformValue("saturation", look.saturation);
        m_pEffects->setUniformValue("brightness", look.brightness);
        m_pEffects->setUniformValue("zoom", look.zoom);
        m_pEffects->setUniformValue("rotation", look.rotation);
        m_pEffects->setUniformValue("swirl", look.swirl);
        m_pEffects->setUniformValue("ripple", look.ripple);
        m_pEffects->setUniformValue("kaleidoscope", look.kaleidoscope);
        m_pEffects->setUniformValue("time", static_cast<float>(m_clock.elapsed() / 1000.0));
        m_pEffects->setUniformValue("aspect",
                static_cast<float>(m_size.width()) / static_cast<float>(m_size.height()));
        m_pEffects->enableAttributeArray(positionLocation);
        m_pEffects->setAttributeArray(positionLocation, GL_FLOAT, positions.data(), 2);
        pGl->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        m_pEffects->disableAttributeArray(positionLocation);
        m_pEffects->release();
    } else {
        QOpenGLFramebufferObject::blitFramebuffer(pTarget, m_pScene.get());
    }
    pGl->glBindTexture(GL_TEXTURE_2D, 0);
    pTarget->release();
}

void VisualizerRenderer::updatePresetName(const VisualizerSettings& settings) {
    if (!m_presetNameChanged || !settings.showPresetName || m_presetName.isEmpty()) {
        return;
    }
    m_presetNameChanged = false;
    // Text with a soft dark box behind it so it reads on any picture.
    QFont font;
    font.setPixelSize(18);
    font.setBold(true);
    const QFontMetrics metrics(font);
    const int padding = font.pixelSize() / 2;
    const QString text = metrics.elidedText(m_presetName, Qt::ElideMiddle, 700);
    QImage image(metrics.horizontalAdvance(text) + 2 * padding,
            metrics.height() + padding,
            QImage::Format_RGBA8888_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath box;
    box.addRoundedRect(QRectF(image.rect()), padding / 2.0, padding / 2.0);
    painter.fillPath(box, QColor(0, 0, 0, 150));
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(image.rect(), Qt::AlignCenter, text);
    painter.end();
    // Views on the main thread may still draw the previous label this frame.
    m_pOldNameTexture = std::move(m_pNameTexture);
    m_pNameTexture = std::make_unique<QOpenGLTexture>(
            image.convertToFormat(QImage::Format_RGBA8888), QOpenGLTexture::DontGenerateMipMaps);
    m_pNameTexture->setMinMagFilters(QOpenGLTexture::Linear, QOpenGLTexture::Linear);
    m_nameWidth = m_pNameTexture->width();
    m_nameHeight = m_pNameTexture->height();
    m_nameTexture = m_pNameTexture->textureId();
    m_nameShownMs = m_clock.elapsed();
}
