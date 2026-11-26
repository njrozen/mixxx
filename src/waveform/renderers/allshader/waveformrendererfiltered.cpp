#include "waveform/renderers/allshader/waveformrendererfiltered.h"

#include <algorithm>
#include <array>

#include "track/track.h"
#include "util/math.h"
#include "waveform/renderers/allshader/matrixforwidgetgeometry.h"
#include "waveform/renderers/waveformsignalcolors.h"
#include "waveform/renderers/waveformwidgetrenderer.h"
#include "waveform/waveform.h"
#include "waveform/waveformwidgetfactory.h"

namespace {

// 3-band look: the level the loud parts of a track reach, as the given share
// of all steps (the loudest band of each), so a few peaks do not count.
constexpr float kLoudShare = 0.98f;
// The loud parts are drawn at this share of the lane's half height.
constexpr float kLoudLevel = 0.9f;
constexpr float kMaxLevelScale = 8.f;
// The outline is smoothed over a few pixels into the rounded shapes of
// RBXPORT and CDJs (weights of the neighbours, centre first).
constexpr std::array<float, 3> kSmoothing = {3.f, 2.f, 1.f};

void smooth(const std::vector<float>& levels, std::vector<float>* pSmoothed) {
    const int size = static_cast<int>(levels.size());
    pSmoothed->resize(size);
    for (int pos = 0; pos < size; ++pos) {
        float sum = kSmoothing[0] * levels[pos];
        float weight = kSmoothing[0];
        for (int offset = 1; offset < static_cast<int>(kSmoothing.size()); ++offset) {
            if (pos - offset >= 0) {
                sum += kSmoothing[offset] * levels[pos - offset];
                weight += kSmoothing[offset];
            }
            if (pos + offset < size) {
                sum += kSmoothing[offset] * levels[pos + offset];
                weight += kSmoothing[offset];
            }
        }
        (*pSmoothed)[pos] = sum / weight;
    }
}


float measureLevelScale(const WaveformData* pData, int dataSize, float maxValue) {
    std::array<int, 256> histogram{};
    int count = 0;
    // Every second step is plenty to measure (both channels are in each pair).
    for (int i = 0; i + 1 < dataSize; i += 4) {
        const WaveformData& left = pData[i];
        const WaveformData& right = pData[i + 1];
        const int level = std::max({left.filtered.low,
                left.filtered.mid,
                left.filtered.high,
                right.filtered.low,
                right.filtered.mid,
                right.filtered.high});
        if (level > 0) {
            ++histogram[level];
            ++count;
        }
    }
    if (count == 0) {
        return 1.f;
    }
    const int wanted = static_cast<int>(count * kLoudShare);
    int seen = 0;
    int loud = 255;
    for (int level = 0; level < 256; ++level) {
        seen += histogram[level];
        if (seen >= wanted) {
            loud = std::max(level, 1);
            break;
        }
    }
    return std::clamp(kLoudLevel * maxValue / loud, 1.f, kMaxLevelScale);
}

} // namespace

namespace allshader {

WaveformRendererFiltered::WaveformRendererFiltered(
        WaveformWidgetRenderer* waveformWidget, bool bRgbStacked)
        : WaveformRendererSignalBase(waveformWidget),
          m_bRgbStacked(bRgbStacked),
          m_pLevelWaveform(nullptr),
          m_levelCompletion(-1),
          m_levelScale(1.f) {
}

void WaveformRendererFiltered::onSetup(const QDomNode& node) {
    Q_UNUSED(node);
}

void WaveformRendererFiltered::initializeGL() {
    WaveformRendererSignalBase::initializeGL();
    m_shader.init();
}

void WaveformRendererFiltered::paintGL() {
    TrackPointer pTrack = m_waveformRenderer->getTrackInfo();
    if (!pTrack) {
        return;
    }

    ConstWaveformPointer waveform = pTrack->getWaveform();
    if (waveform.isNull()) {
        return;
    }

    const int dataSize = waveform->getDataSize();
    if (dataSize <= 1) {
        return;
    }

    const WaveformData* data = waveform->data();
    if (data == nullptr) {
        return;
    }

    const bool threeBand = !m_bRgbStacked && WaveformSignalColors::threeBandColors();
    if (threeBand &&
            (waveform.data() != m_pLevelWaveform ||
                    waveform->getCompletion() != m_levelCompletion)) {
        // A new track, or more of it analyzed.
        m_pLevelWaveform = waveform.data();
        m_levelCompletion = waveform->getCompletion();
        m_levelScale = measureLevelScale(data, dataSize, m_maxValue);
    }

    const float devicePixelRatio = m_waveformRenderer->getDevicePixelRatio();
    const int length = static_cast<int>(m_waveformRenderer->getLength() * devicePixelRatio);

    // See waveformrenderersimple.cpp for a detailed explanation of the frame and index calculation
    const int visualFramesSize = dataSize / 2;
    const double firstVisualFrame =
            m_waveformRenderer->getFirstDisplayedPosition() * visualFramesSize;
    const double lastVisualFrame =
            m_waveformRenderer->getLastDisplayedPosition() * visualFramesSize;

    // Represents the # of visual frames per horizontal pixel.
    const double visualIncrementPerPixel =
            (lastVisualFrame - firstVisualFrame) / static_cast<double>(length);

    // Per-band gain from the EQ knobs.
    float allGain{1.0};
    float bandGain[3] = {1.0, 1.0, 1.0};
    getGains(&allGain, true, &bandGain[0], &bandGain[1], &bandGain[2]);
    if (threeBand) {
        // RBXPORT look: the waveform does not shrink with the deck's gain or ReplayGain
        // (loud masters would be drawn thin); the track's own level scale sizes it.
        allGain = static_cast<float>(
                WaveformWidgetFactory::instance()->getVisualGain(WaveformWidgetFactory::All));
    }
    if (!m_bRgbStacked) {
        bandGain[1] *= WaveformSignalColors::midScale();
        bandGain[2] *= WaveformSignalColors::highScale();
    }

    const float breadth = static_cast<float>(m_waveformRenderer->getBreadth()) * devicePixelRatio;
    const float halfBreadth = breadth / 2.0f;

    const float heightFactor = allGain * halfBreadth / m_maxValue;

    // Effective visual frame for x
    double xVisualFrame = qRound(firstVisualFrame / visualIncrementPerPixel) *
            visualIncrementPerPixel;

    const int numVerticesPerLine = 6; // 2 triangles

    int reserved[4];
    // low, mid, high
    for (int bandIndex = 0; bandIndex < 3; bandIndex++) {
        m_vertices[bandIndex].clear();
        reserved[bandIndex] = numVerticesPerLine * length;
        m_vertices[bandIndex].reserve(reserved[bandIndex]);
    }

    // the horizontal line
    reserved[3] = numVerticesPerLine;
    m_vertices[3].clear();
    m_vertices[3].reserve(reserved[3]);

    m_vertices[3].addRectangle(
            0.f,
            halfBreadth - 0.5f * devicePixelRatio,
            static_cast<float>(length),
            halfBreadth + 0.5f * devicePixelRatio);

    const double maxSamplingRange = visualIncrementPerPixel / 2.0;
    if (threeBand) {
        for (auto& levels : m_levels) {
            levels.assign(length, 0.f);
        }
    }

    for (int pos = 0; pos < length; ++pos) {
        const int visualFrameStart = std::lround(xVisualFrame - maxSamplingRange);
        const int visualFrameStop = std::lround(xVisualFrame + maxSamplingRange);

        const int visualIndexStart = std::max(visualFrameStart * 2, 0);
        const int visualIndexStop =
                std::min(std::max(visualFrameStop, visualFrameStart + 1) * 2, dataSize - 1);

        const float fpos = static_cast<float>(pos);

        // 3 bands, 2 channels
        float max[3][2]{};

        for (int i = visualIndexStart; i < visualIndexStop; i += 2) {
            for (int chn = 0; chn < 2; chn++) {
                const WaveformData& waveformData = data[i + chn];
                const float filteredLow = static_cast<float>(waveformData.filtered.low);
                const float filteredMid = static_cast<float>(waveformData.filtered.mid);
                const float filteredHigh = static_cast<float>(waveformData.filtered.high);

                max[0][chn] = math_max(max[0][chn], filteredLow);
                max[1][chn] = math_max(max[1][chn], filteredMid);
                max[2][chn] = math_max(max[2][chn], filteredHigh);
            }
        }

        for (int bandIndex = 0; bandIndex < 3; bandIndex++) {
            max[bandIndex][0] *= bandGain[bandIndex];
            max[bandIndex][1] *= bandGain[bandIndex];
            if (threeBand) {
                // RBXPORT look: the louder channel on both sides of the line, scaled to
                // the track and fuller.
                const float level = WaveformSignalColors::shapeValue(
                        math_min(m_levelScale * math_max(max[bandIndex][0], max[bandIndex][1]),
                                m_maxValue),
                        m_maxValue);
                m_levels[bandIndex][pos] = level;
                continue; // drawn below, smoothed
            }

            // lines are thin rectangles
            m_vertices[bandIndex].addRectangle(
                    fpos - 0.5f,
                    halfBreadth - heightFactor * max[bandIndex][0],
                    fpos + 0.5f,
                    halfBreadth + heightFactor * max[bandIndex][1]);
        }

        xVisualFrame += visualIncrementPerPixel;
    }

    if (threeBand) {
        // Same height above and below the line.
        for (int bandIndex = 0; bandIndex < 3; bandIndex++) {
            smooth(m_levels[bandIndex], &m_smoothed);
            for (int pos = 0; pos < length; ++pos) {
                const float fpos = static_cast<float>(pos);
                const float height = heightFactor * m_smoothed[pos];
                m_vertices[bandIndex].addRectangle(
                        fpos - 0.5f, halfBreadth - height, fpos + 0.5f, halfBreadth + height);
            }
        }
    }

    const QMatrix4x4 matrix = matrixForWidgetGeometry(m_waveformRenderer, true);

    const int matrixLocation = m_shader.matrixLocation();
    const int colorLocation = m_shader.colorLocation();
    const int positionLocation = m_shader.positionLocation();

    m_shader.bind();
    m_shader.enableAttributeArray(positionLocation);

    m_shader.setUniformValue(matrixLocation, matrix);

    QColor colors[4];
    if (m_bRgbStacked) {
        colors[0].setRgbF(static_cast<float>(m_rgbLowColor_r),
                static_cast<float>(m_rgbLowColor_g),
                static_cast<float>(m_rgbLowColor_b));
        colors[1].setRgbF(static_cast<float>(m_rgbMidColor_r),
                static_cast<float>(m_rgbMidColor_g),
                static_cast<float>(m_rgbMidColor_b));
        colors[2].setRgbF(static_cast<float>(m_rgbHighColor_r),
                static_cast<float>(m_rgbHighColor_g),
                static_cast<float>(m_rgbHighColor_b));
    } else {
        colors[0].setRgbF(static_cast<float>(m_lowColor_r),
                static_cast<float>(m_lowColor_g),
                static_cast<float>(m_lowColor_b));
        colors[1].setRgbF(static_cast<float>(m_midColor_r),
                static_cast<float>(m_midColor_g),
                static_cast<float>(m_midColor_b));
        colors[2].setRgbF(static_cast<float>(m_highColor_r),
                static_cast<float>(m_highColor_g),
                static_cast<float>(m_highColor_b));
    }
    colors[3].setRgbF(static_cast<float>(m_axesColor_r),
            static_cast<float>(m_axesColor_g),
            static_cast<float>(m_axesColor_b),
            static_cast<float>(m_axesColor_a));

    // 3 bands + 1 extra for the horizontal line

    for (int i = 0; i < 4; i++) {
        DEBUG_ASSERT(reserved[i] == m_vertices[i].size());
        m_shader.setUniformValue(colorLocation, colors[i]);
        m_shader.setAttributeArray(
                positionLocation, GL_FLOAT, m_vertices[i].constData(), 2);

        glDrawArrays(GL_TRIANGLES, 0, m_vertices[i].size());
    }

    m_shader.disableAttributeArray(positionLocation);
    m_shader.release();
}

} // namespace allshader
