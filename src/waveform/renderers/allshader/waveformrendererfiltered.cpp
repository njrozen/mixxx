#include "waveform/renderers/allshader/waveformrendererfiltered.h"

#include "rendergraph/material/rgbmaterial.h"
#include "rendergraph/vertexupdaters/rgbvertexupdater.h"
#include <algorithm>
#include <array>

#include "track/track.h"
#include "util/math.h"
#include "waveform/renderers/waveformsignalcolors.h"
#include "waveform/renderers/waveformwidgetrenderer.h"
#include "waveform/waveform.h"
#include "waveform/waveformwidgetfactory.h"

using namespace rendergraph;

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
        WaveformWidgetRenderer* waveformWidget,
        bool bRgbStacked)
        : WaveformRendererSignalBase(waveformWidget),
          m_bRgbStacked(bRgbStacked),
          m_pLevelWaveform(nullptr),
          m_levelCompletion(-1),
          m_levelScale(1.f) {
    initForRectangles<RGBMaterial>(0);
    setUsePreprocess(true);
}

void WaveformRendererFiltered::onSetup(const QDomNode&) {
}

void WaveformRendererFiltered::preprocess() {
    if (!preprocessInner()) {
        if (geometry().vertexCount() != 0) {
            geometry().allocate(0);
            markDirtyGeometry();
        }
    }
}

bool WaveformRendererFiltered::preprocessInner() {
    TrackPointer pTrack = m_waveformRenderer->getTrackInfo();

    if (!pTrack) {
        return false;
    }

    ConstWaveformPointer waveform = pTrack->getWaveform();
    if (waveform.isNull()) {
        return false;
    }

    const int dataSize = waveform->getDataSize();
    if (dataSize <= 1) {
        return false;
    }

    const WaveformData* data = waveform->data();
    if (data == nullptr) {
        return false;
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
#ifdef __STEM__
    auto stemInfo = pTrack->getStemInfo();
    // If this track is a stem track, skip the rendering
    if (!stemInfo.isEmpty() && waveform->hasStem()) {
        return false;
    }
#endif

    const float devicePixelRatio = m_waveformRenderer->getDevicePixelRatio();
    const int length = static_cast<int>(m_waveformRenderer->getLength());
    const int pixelLength = static_cast<int>(m_waveformRenderer->getLength() * devicePixelRatio);
    const float invDevicePixelRatio = 1.f / devicePixelRatio;
    const float halfPixelSize = 0.5f / devicePixelRatio;

    // See waveformrenderersimple.cpp for a detailed explanation of the frame and index calculation
    const int visualFramesSize = dataSize / 2;
    const double firstVisualFrame =
            m_waveformRenderer->getFirstDisplayedPosition() * visualFramesSize;
    const double lastVisualFrame =
            m_waveformRenderer->getLastDisplayedPosition() * visualFramesSize;

    // Represents the # of visual frames per horizontal pixel.
    const double visualIncrementPerPixel =
            (lastVisualFrame - firstVisualFrame) / static_cast<double>(pixelLength);
    if (visualIncrementPerPixel == 0.0) {
        return false;
    }

    // Per-band gain from the EQ knobs.
    float allGain(1.0);
    float bandGain[3] = {1.0, 1.0, 1.0};
    getGains(&allGain, &bandGain[0], &bandGain[1], &bandGain[2]);
    if (threeBand) {
        // RBXPORT look: the waveform does not shrink with the deck's gain or ReplayGain
        // (loud masters would be drawn thin); the track's own level scale sizes it.
        allGain = static_cast<float>(
                WaveformWidgetFactory::instance()->getVisualGain(BandIndex::AllBand));
    }
    if (!m_bRgbStacked) {
        bandGain[1] *= WaveformSignalColors::midScale();
        bandGain[2] *= WaveformSignalColors::highScale();
    }

    const float breadth = static_cast<float>(m_waveformRenderer->getBreadth());
    const float halfBreadth = breadth / 2.0f;

    const float heightFactor = allGain * halfBreadth / m_maxValue;

    // Effective visual frame for x
    double xVisualFrame = qRound(firstVisualFrame / visualIncrementPerPixel) *
            visualIncrementPerPixel;

    const int numVerticesPerLine = 6; // 2 triangles

    // low, mid, high + horizontal axis
    int reserved = numVerticesPerLine * (pixelLength * 3 + 1);

    geometry().setDrawingMode(Geometry::DrawingMode::Triangles);
    geometry().allocate(reserved);
    markDirtyGeometry();

    QVector3D rgb[3];
    if (m_bRgbStacked) {
        rgb[0] = QVector3D(static_cast<float>(m_rgbLowColor_r),
                static_cast<float>(m_rgbLowColor_g),
                static_cast<float>(m_rgbLowColor_b));
        rgb[1] = QVector3D(static_cast<float>(m_rgbMidColor_r),
                static_cast<float>(m_rgbMidColor_g),
                static_cast<float>(m_rgbMidColor_b));
        rgb[2] = QVector3D(static_cast<float>(m_rgbHighColor_r),
                static_cast<float>(m_rgbHighColor_g),
                static_cast<float>(m_rgbHighColor_b));
    } else {
        rgb[0] = QVector3D(static_cast<float>(m_lowColor_r),
                static_cast<float>(m_lowColor_g),
                static_cast<float>(m_lowColor_b));
        rgb[1] = QVector3D(static_cast<float>(m_midColor_r),
                static_cast<float>(m_midColor_g),
                static_cast<float>(m_midColor_b));
        rgb[2] = QVector3D(static_cast<float>(m_highColor_r),
                static_cast<float>(m_highColor_g),
                static_cast<float>(m_highColor_b));
    }

    RGBVertexUpdater axisVertexUpdater{geometry().vertexDataAs<Geometry::RGBColoredPoint2D>()};
    axisVertexUpdater.addRectangle({0.f,
                                           halfBreadth - 0.5f},
            {static_cast<float>(length),
                    halfBreadth + 0.5f},
            {static_cast<float>(m_axesColor_r),
                    static_cast<float>(m_axesColor_g),
                    static_cast<float>(m_axesColor_b)});

    RGBVertexUpdater vertexUpdater[3]{
            {geometry().vertexDataAs<Geometry::RGBColoredPoint2D>() +
                    numVerticesPerLine},
            {geometry().vertexDataAs<Geometry::RGBColoredPoint2D>() +
                    numVerticesPerLine * (1 + pixelLength)},
            {geometry().vertexDataAs<Geometry::RGBColoredPoint2D>() +
                    numVerticesPerLine * (1 + pixelLength * 2)}};
    const double maxSamplingRange = visualIncrementPerPixel / 2.0;
    if (threeBand) {
        for (auto& levels : m_levels) {
            levels.assign(pixelLength, 0.f);
        }
    }

    for (int pos = 0; pos < pixelLength; ++pos) {
        const int visualFrameStart = std::lround(xVisualFrame - maxSamplingRange);
        const int visualFrameStop = std::lround(xVisualFrame + maxSamplingRange);

        const int visualIndexStart = std::max(visualFrameStart * 2, 0);
        const int visualIndexStop =
                std::min(std::max(visualFrameStop, visualFrameStart + 1) * 2, dataSize - 1);

        const float fpos = static_cast<float>(pos) * invDevicePixelRatio;

        // 3 bands, 2 channels
        float max[3][2]{};
        uchar u8max[3][2]{};
        for (int chn = 0; chn < 2; chn++) {
            for (int i = visualIndexStart + chn; i < visualIndexStop + chn; i += 2) {
                const WaveformData& waveformData = data[i];

                u8max[0][chn] = math_max(u8max[0][chn], waveformData.filtered.low);
                u8max[1][chn] = math_max(u8max[1][chn], waveformData.filtered.mid);
                u8max[2][chn] = math_max(u8max[2][chn], waveformData.filtered.high);
            }
            // Cast to float
            max[0][chn] = static_cast<float>(u8max[0][chn]);
            max[1][chn] = static_cast<float>(u8max[1][chn]);
            max[2][chn] = static_cast<float>(u8max[2][chn]);
        }

        // TODO: this can be optimized by using one geometrynode per band
        // + one for the horizontal axis, and uniform color materials,
        // instead of passing constant color as vertex.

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

            vertexUpdater[bandIndex].addRectangle(
                    {fpos - halfPixelSize,
                            halfBreadth - heightFactor * max[bandIndex][0]},
                    {fpos + halfPixelSize,
                            halfBreadth + heightFactor * max[bandIndex][1]},
                    {rgb[bandIndex]});
        }

        xVisualFrame += visualIncrementPerPixel;
    }

    if (threeBand) {
        // Same height above and below the line.
        for (int bandIndex = 0; bandIndex < 3; bandIndex++) {
            smooth(m_levels[bandIndex], &m_smoothed);
            for (int pos = 0; pos < pixelLength; ++pos) {
                const float fpos = static_cast<float>(pos) * invDevicePixelRatio;
                const float height = heightFactor * m_smoothed[pos];
                vertexUpdater[bandIndex].addRectangle(
                        {fpos - halfPixelSize, halfBreadth - height},
                        {fpos + halfPixelSize, halfBreadth + height},
                        {rgb[bandIndex]});
            }
        }
    }

    DEBUG_ASSERT(reserved ==
            vertexUpdater[0].index() + vertexUpdater[1].index() +
                    vertexUpdater[2].index() +
                    numVerticesPerLine); // all lines on the three channels and
                                         // the axis

    markDirtyMaterial();

    return true;
}

} // namespace allshader
