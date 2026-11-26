#pragma once

#include <array>
#include <vector>

class Waveform;

#include "rendergraph/geometrynode.h"
#include "util/class.h"
#include "waveform/renderers/allshader/waveformrenderersignalbase.h"

namespace allshader {
class WaveformRendererFiltered;
} // namespace allshader

class allshader::WaveformRendererFiltered final
        : public allshader::WaveformRendererSignalBase,
          public rendergraph::GeometryNode {
  public:
    explicit WaveformRendererFiltered(WaveformWidgetRenderer* waveformWidget,
            bool rgbStacked);

    // Pure virtual from WaveformRendererSignalBase, not used
    void onSetup(const QDomNode& node) override;

    // Virtuals for rendergraph::Node
    void preprocess() override;

  private:
    const bool m_bRgbStacked;
    // 3-band look: the track's levels are scaled so its loud parts fill the lane.
    const Waveform* m_pLevelWaveform; // the waveform m_levelScale was measured on
    int m_levelCompletion;
    float m_levelScale;
    // 3-band look: each band's height per pixel, smoothed before drawing.
    std::array<std::vector<float>, 3> m_levels;
    std::vector<float> m_smoothed;
    bool preprocessInner();

    DISALLOW_COPY_AND_ASSIGN(WaveformRendererFiltered);
};
