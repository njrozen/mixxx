#include "waveform/renderers/allshader/waveformrenderbackground.h"

#include <QWidget>

#include "visualizer/visualizermanager.h"
#include "visualizer/visualizertexturedrawer.h"
#include "waveform/renderers/waveformwidgetrenderer.h"

namespace allshader {

WaveformRenderBackground::WaveformRenderBackground(
        WaveformWidgetRenderer* waveformWidgetRenderer)
        : WaveformRenderer(waveformWidgetRenderer),
          m_backgroundColor(0, 0, 0) {
}

WaveformRenderBackground::~WaveformRenderBackground() = default;

void WaveformRenderBackground::setup(const QDomNode& node,
        const SkinContext& skinContext) {
    m_backgroundColor = m_waveformRenderer->getWaveformSignalColors()->getBgColor();

    QString backgroundPixmapPath = skinContext.selectString(node, "BgPixmap");
    if (!backgroundPixmapPath.isEmpty()) {
        qWarning() << "WaveformView BgPixmap is not supported by "
                      "allshader::WaveformRenderBackground";
    }
}

void WaveformRenderBackground::paintGL() {
    // Visualizer as a live background: each waveform draws its slice of the picture.
    auto* pWidget = dynamic_cast<QWidget*>(m_waveformRenderer);
    unsigned int texture = 0;
    QRectF source;
    float brightness = 1.f;
    if (pWidget &&
            VisualizerManager::waveformBackground(pWidget, &texture, &source, &brightness)) {
        if (!m_pVisualizerDrawer) {
            m_pVisualizerDrawer = std::make_unique<VisualizerTextureDrawer>();
            m_pVisualizerDrawer->initialize();
        }
        const bool blend = glIsEnabled(GL_BLEND);
        m_pVisualizerDrawer->draw(texture, source, brightness);
        unsigned int labelTexture = 0;
        QSize labelSize;
        QPointF labelTopRight;
        float labelOpacity = 0.f;
        if (VisualizerManager::waveformBackgroundLabel(
                    pWidget, &labelTexture, &labelSize, &labelTopRight, &labelOpacity)) {
            // In widget units: the GL surface is stretched over the whole widget.
            m_pVisualizerDrawer->drawLabel(labelTexture,
                    QSizeF(labelSize) / pWidget->devicePixelRatioF(),
                    QSizeF(pWidget->size()),
                    labelTopRight,
                    labelOpacity);
        }
        if (blend) {
            glEnable(GL_BLEND);
        }
        return;
    }
    glClearColor(static_cast<float>(m_backgroundColor.redF()),
            static_cast<float>(m_backgroundColor.greenF()),
            static_cast<float>(m_backgroundColor.blueF()),
            1.f);
    glClear(GL_COLOR_BUFFER_BIT);
}

} // namespace allshader
