#pragma once

#include <QColor>
#include <memory>

#include "rendergraph/openglnode.h"
#include "util/class.h"
#include "waveform/renderers/allshader/waveformrenderer.h"

class VisualizerTextureDrawer;

namespace allshader {
class WaveformRenderBackground;
} // namespace allshader

class allshader::WaveformRenderBackground final
        : public allshader::WaveformRenderer,
          public rendergraph::OpenGLNode {
  public:
    explicit WaveformRenderBackground(WaveformWidgetRenderer* waveformWidgetRenderer);
    ~WaveformRenderBackground() override;

    void setup(const QDomNode& node, const SkinContext& skinContext) override;
    void paintGL() override;

  private:
    QColor m_backgroundColor;
    /// Draws the visualizer picture when it is shown behind the waveforms.
    std::unique_ptr<VisualizerTextureDrawer> m_pVisualizerDrawer;

    DISALLOW_COPY_AND_ASSIGN(WaveformRenderBackground);
};
