#include "visualizer/visualizerrenderer.h"

#include <projectM-4/projectM.h>

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QSurfaceFormat>
#include <QtDebug>
#include <array>

#include "moc_visualizerrenderer.cpp"
#include "visualizer/visualizeraudiotap.h"
#include "visualizer/visualizerglew.h"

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

void* VisualizerRenderer::s_pPictureFence = nullptr;

VisualizerRenderer::VisualizerRenderer()
        : m_pProjectM(nullptr),
          m_reactivity(1.0),
          m_locked(false),
          m_settingsDirty(true),
          m_size(1280, 720),
          m_requestedSize(1280, 720),
          m_pendingSmooth(true),
          m_presetNameChanged(false),
          m_useFences(false) {
    m_audio.resize(kMaxAudioSamplesPerFrame);
}

VisualizerRenderer::~VisualizerRenderer() {
    VisualizerAudioTap::setActive(false);
    if (m_pContext && m_pContext->makeCurrent(m_pSurface.get())) {
        if (s_pPictureFence) {
            m_pContext->extraFunctions()->glDeleteSync(static_cast<GLsync>(s_pPictureFence));
            s_pPictureFence = nullptr;
        }
        if (m_pProjectM) {
            projectm_destroy(m_pProjectM);
            m_pProjectM = nullptr;
        }
        m_pEffects.reset();
        m_pNameTexture.reset();
        m_pScene.reset();
        m_pOutput.reset();
        m_pContext->doneCurrent();
    }
}

bool VisualizerRenderer::start(QString* pError) {
    if (m_pProjectM) {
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

    const QSurfaceFormat format = m_pContext->format();
    const char* pGlewError = nullptr;
    if (!visualizerInitGlew(&pGlewError)) {
        *pError = tr("Could not load OpenGL functions: %1")
                          .arg(QString::fromUtf8(pGlewError ? pGlewError : "unknown"));
        m_pContext->doneCurrent();
        return false;
    }
    m_pProjectM = projectm_create();
    if (!m_pProjectM) {
        *pError = tr("projectM could not start. The graphics driver must support "
                     "OpenGL 3.3 (got %1.%2).")
                          .arg(format.majorVersion())
                          .arg(format.minorVersion());
        m_pContext->doneCurrent();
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
    m_settingsDirty = true;
    m_pContext->doneCurrent();
    m_clock.start();
    VisualizerAudioTap::setActive(true);
    return true;
}

void VisualizerRenderer::applySettings(const VisualizerSettings& settings) {
    m_settings = settings;
    m_settingsDirty = true;
}

void VisualizerRenderer::setReactivity(double reactivity) {
    m_reactivity = reactivity;
    m_settingsDirty = true;
}

void VisualizerRenderer::setLocked(bool locked) {
    m_locked = locked;
    m_settingsDirty = true;
}

void VisualizerRenderer::setLook(const VisualizerLook& look) {
    // A mixer control set to "Reactivity" also changes the beat sensitivity.
    if (qAbs(look.reactivity - m_look.reactivity) > 0.02f) {
        m_settingsDirty = true;
    }
    m_look = look;
}

void VisualizerRenderer::setSize(QSize size) {
    // Round to a multiple of 16 so small window drags don't recreate buffers every frame.
    const int w = qBound(160, (size.width() + 15) / 16 * 16, 3840);
    const int h = qBound(90, (size.height() + 15) / 16 * 16, 2160);
    m_requestedSize = QSize(w, h);
}

void VisualizerRenderer::requestPreset(const QString& path, bool smoothTransition) {
    m_pendingPreset = path;
    m_pendingPresetData.clear();
    m_pendingSmooth = smoothTransition;
}

void VisualizerRenderer::requestPresetData(const QString& name, const QByteArray& data, bool smoothTransition) {
    m_pendingPreset.clear();
    m_pendingPresetData = data;
    m_pendingPresetName = name;
    m_pendingSmooth = smoothTransition;
}

void VisualizerRenderer::setArtFolder(const QString& folder) {
    if (folder != m_artFolder) {
        m_artFolder = folder;
        m_settingsDirty = true;
    }
}

unsigned int VisualizerRenderer::texture() const {
    return m_pOutput ? m_pOutput->texture() : 0;
}

void VisualizerRenderer::applySettingsToProjectM() {
    const VisualizerSettings& s = m_settings;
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
    projectm_set_beat_sensitivity(m_pProjectM, static_cast<float>(m_reactivity * m_look.reactivity));
    projectm_set_preset_locked(m_pProjectM, m_locked);
    projectm_set_aspect_correction(m_pProjectM, true);

    // Setting the paths reloads every texture, so only do it when they change.
    QStringList texturePaths = {s.texturePath, s.presetPath};
    if (!m_artFolder.isEmpty()) {
        texturePaths.append(m_artFolder);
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

void VisualizerRenderer::recreateFramebuffers() {
    m_size = m_requestedSize;
    QOpenGLFramebufferObjectFormat format;
    format.setAttachment(QOpenGLFramebufferObject::NoAttachment);
    format.setInternalTextureFormat(GL_RGBA8);
    m_pScene = std::make_unique<QOpenGLFramebufferObject>(m_size, format);
    m_pOutput = std::make_unique<QOpenGLFramebufferObject>(m_size, format);

    QOpenGLFunctions* pGl = m_pContext->functions();
    for (const auto* pFbo : {m_pScene.get(), m_pOutput.get()}) {
        pGl->glBindTexture(GL_TEXTURE_2D, pFbo->texture());
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        // Mirroring hides the edges when the picture is zoomed out or swirled.
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_MIRRORED_REPEAT);
        pGl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_MIRRORED_REPEAT);
    }
    pGl->glBindTexture(GL_TEXTURE_2D, 0);
    projectm_set_window_size(m_pProjectM,
            static_cast<size_t>(m_size.width()),
            static_cast<size_t>(m_size.height()));
}

void VisualizerRenderer::feedAudio() {
    const int samples = VisualizerAudioTap::read(m_audio.data(), kMaxAudioSamplesPerFrame);
    if (samples <= 0) {
        return;
    }
    // Reactivity also scales the signal, so quiet mixes still move the picture.
    const float gain = static_cast<float>(qBound(0.1, m_reactivity * m_look.reactivity, 4.0));
    if (gain != 1.f) {
        for (int i = 0; i < samples; ++i) {
            m_audio[i] *= gain;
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

void VisualizerRenderer::drawEffects() {
    QOpenGLFunctions* pGl = m_pContext->functions();
    m_pOutput->bind();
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
        m_pEffects->setUniformValue("hue", m_look.hue);
        m_pEffects->setUniformValue("saturation", m_look.saturation);
        m_pEffects->setUniformValue("brightness", m_look.brightness);
        m_pEffects->setUniformValue("zoom", m_look.zoom);
        m_pEffects->setUniformValue("rotation", m_look.rotation);
        m_pEffects->setUniformValue("swirl", m_look.swirl);
        m_pEffects->setUniformValue("ripple", m_look.ripple);
        m_pEffects->setUniformValue("kaleidoscope", m_look.kaleidoscope);
        m_pEffects->setUniformValue("time", static_cast<float>(m_clock.elapsed() / 1000.0));
        m_pEffects->setUniformValue("aspect",
                static_cast<float>(m_size.width()) / static_cast<float>(m_size.height()));
        m_pEffects->enableAttributeArray(positionLocation);
        m_pEffects->setAttributeArray(positionLocation, GL_FLOAT, positions.data(), 2);
        pGl->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        m_pEffects->disableAttributeArray(positionLocation);
        m_pEffects->release();
    } else {
        QOpenGLFramebufferObject::blitFramebuffer(m_pOutput.get(), m_pScene.get());
    }
    pGl->glBindTexture(GL_TEXTURE_2D, 0);
    m_pOutput->release();
}

float VisualizerRenderer::presetNameOpacity() const {
    if (!m_settings.showPresetName || !m_pNameTexture || !m_presetNameClock.isValid()) {
        return 0.f;
    }
    const qint64 elapsed = m_presetNameClock.elapsed();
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

unsigned int VisualizerRenderer::presetNameTexture() const {
    return m_pNameTexture ? m_pNameTexture->textureId() : 0;
}

QSize VisualizerRenderer::presetNameSize() const {
    return m_pNameTexture ? QSize(m_pNameTexture->width(), m_pNameTexture->height()) : QSize();
}

void VisualizerRenderer::updatePresetName() {
    if (!m_settings.showPresetName || m_presetName.isEmpty()) {
        return;
    }
    if (m_presetNameChanged || !m_pNameTexture) {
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
        m_pNameTexture = std::make_unique<QOpenGLTexture>(
                image.convertToFormat(QImage::Format_RGBA8888), QOpenGLTexture::DontGenerateMipMaps);
        m_pNameTexture->setMinMagFilters(QOpenGLTexture::Linear, QOpenGLTexture::Linear);
    }

}

bool VisualizerRenderer::renderFrame() {
    if (!m_pProjectM) {
        return false;
    }
    // Only as often as the frame rate setting asks for (the display may tick faster).
    if (m_frameClock.isValid() && m_settings.fps > 0 &&
            m_frameClock.elapsed() < 1000 / m_settings.fps - 2) {
        return false;
    }
    m_frameClock.start();
    // Leave whatever context Mixxx had current untouched afterwards.
    QOpenGLContext* pPreviousContext = QOpenGLContext::currentContext();
    QSurface* pPreviousSurface = pPreviousContext ? pPreviousContext->surface() : nullptr;
    if (!m_pContext->makeCurrent(m_pSurface.get())) {
        return false;
    }

    if (m_requestedSize != m_size || !m_pScene) {
        recreateFramebuffers();
    }
    if (m_settingsDirty) {
        m_settingsDirty = false;
        applySettingsToProjectM();
    }
    if (!m_pendingPreset.isEmpty()) {
        const QByteArray path = m_pendingPreset.toUtf8();
        const QString presetPath = m_pendingPreset;
        m_pendingPreset.clear();
        projectm_load_preset_file(m_pProjectM, path.constData(), m_pendingSmooth);
        m_presetName = QFileInfo(presetPath).completeBaseName();
        m_presetNameChanged = true;
        m_presetNameClock.start();
        qInfo() << "Visualizer: preset" << m_presetName;
    } else if (!m_pendingPresetData.isEmpty()) {
        const QByteArray data = m_pendingPresetData;
        m_pendingPresetData.clear();
        projectm_load_preset_data(m_pProjectM, data.constData(), m_pendingSmooth);
        m_presetName = m_pendingPresetName;
        m_presetNameChanged = true;
        m_presetNameClock.start();
        qInfo() << "Visualizer: preset" << m_presetName;
    }
    feedAudio();
    projectm_set_host_values(m_pProjectM, m_hostValues.data(), static_cast<unsigned int>(m_hostValues.size()));
    projectm_opengl_render_frame_fbo(m_pProjectM, m_pScene->handle());
    drawEffects();
    updatePresetName();
    // The picture is read by other contexts right after this. With sync
    // objects they wait for it on the GPU (VisualizerTextureDrawer), so the
    // main thread does not stall until the GPU has finished.
    if (m_useFences) {
        QOpenGLExtraFunctions* pGl = m_pContext->extraFunctions();
        if (s_pPictureFence) {
            pGl->glDeleteSync(static_cast<GLsync>(s_pPictureFence));
        }
        s_pPictureFence = pGl->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        pGl->glFlush();
    } else {
        m_pContext->functions()->glFinish();
    }

    m_pContext->doneCurrent();
    if (pPreviousContext && pPreviousSurface) {
        pPreviousContext->makeCurrent(pPreviousSurface);
    }
    emit frameRendered();
    return true;
}
