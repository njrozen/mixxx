#pragma once

#include <array>
#include <vector>

class Waveform;

#include "shaders/unicolorshader.h"
#include "util/class.h"
#include "waveform/renderers/allshader/vertexdata.h"
#include "waveform/renderers/allshader/waveformrenderersignalbase.h"

namespace allshader {
class WaveformRendererFiltered;
}

class allshader::WaveformRendererFiltered final : public allshader::WaveformRendererSignalBase {
  public:
    explicit WaveformRendererFiltered(WaveformWidgetRenderer* waveformWidget, bool rgbStacked);

    // override ::WaveformRendererSignalBase
    void onSetup(const QDomNode& node) override;

    void initializeGL() override;
    void paintGL() override;

  private:
    const bool m_bRgbStacked;
    // 3-band look: the track's levels are scaled so its loud parts fill the lane.
    const Waveform* m_pLevelWaveform; // the waveform m_levelScale was measured on
    int m_levelCompletion;
    float m_levelScale;
    // 3-band look: each band's height per pixel, smoothed before drawing.
    std::array<std::vector<float>, 3> m_levels;
    std::vector<float> m_smoothed;
    mixxx::UnicolorShader m_shader;
    VertexData m_vertices[4];

    DISALLOW_COPY_AND_ASSIGN(WaveformRendererFiltered);
};
