#include <dsp/onsets/DetectionFunction.h>
#include <dsp/tempotracking/TempoTrackV2.h>

// Class header comes after library includes here since our preprocessor
// definitions interfere with qm-dsp's headers.
#include "analyzer/plugins/analyzerqueenmarybeats.h"

#include <algorithm>

#include "analyzer/constants.h"
#include "analyzer/plugins/tempocorrection.h"

namespace mixxx {
namespace {

// This determines the resolution of the resulting BeatMap.
// ~12 ms (86 Hz) is a fair compromise between accuracy and analysis speed,
// also matching the preferred window/step sizes from BeatTrack VAMP.
// For a 44.1 kHz track, we go in 512 sample steps
// TODO: kStepSecs and the waveform sample rate of 441
// (defined in AnalyzerWaveform::initialize) do not align well and thus
// generate interference. Currently we are at this odd factor: 441 * 0.01161 = 5.12.
// This should be adjusted to be an integer.
constexpr float kStepSecs = 0.01161f;
// results in 43 Hz @ 44.1 kHz / 47 Hz @ 48 kHz / 47 Hz @ 96 kHz
constexpr int kMaximumBinSizeHz = 50; // Hz

DFConfig makeDetectionFunctionConfig(int stepSizeFrames, int windowSize) {
    // These are the defaults for the VAMP beat tracker plugin we used in Mixxx
    // 2.0.
    DFConfig config;
    config.DFType = DF_COMPLEXSD;
    config.stepSize = stepSizeFrames;
    config.frameLength = windowSize;
    config.dbRise = 3;
    config.adaptiveWhitening = false;
    config.whiteningRelaxCoeff = -1;
    config.whiteningFloor = -1;
    return config;
}

} // namespace

AnalyzerQueenMaryBeats::AnalyzerQueenMaryBeats(double minBpm, double maxBpm)
        : m_windowSize(0),
          m_stepSizeFrames(0),
          m_minBpm(minBpm),
          m_maxBpm(maxBpm) {
}

AnalyzerQueenMaryBeats::~AnalyzerQueenMaryBeats() {
}

bool AnalyzerQueenMaryBeats::initialize(mixxx::audio::SampleRate sampleRate) {
    m_detectionResults.clear();
    m_sampleRate = sampleRate;
    m_stepSizeFrames = static_cast<int>(m_sampleRate * kStepSecs);
    m_windowSize = MathUtilities::nextPowerOfTwo(m_sampleRate / kMaximumBinSizeHz);
    m_pDetectionFunction = std::make_unique<DetectionFunction>(
            makeDetectionFunctionConfig(m_stepSizeFrames, m_windowSize));
    qDebug() << "input sample rate is " << m_sampleRate << ", step size is " << m_stepSizeFrames;

    m_helper.initialize(
            m_windowSize, m_stepSizeFrames, [this](double* pWindow, size_t) {
                // TODO(rryan) reserve?
                m_detectionResults.push_back(
                        m_pDetectionFunction->processTimeDomain(pWindow));
                return true;
            });
    return true;
}

bool AnalyzerQueenMaryBeats::processSamples(const CSAMPLE* pIn, SINT iLen) {
    DEBUG_ASSERT(iLen % kAnalysisChannels == 0);
    if (!m_pDetectionFunction) {
        return false;
    }

    return m_helper.processStereoSamples(pIn, iLen);
}

bool AnalyzerQueenMaryBeats::finalize() {
    m_helper.finalize();

    std::size_t nonZeroCount = m_detectionResults.size();
    while (nonZeroCount > 0 && m_detectionResults.at(nonZeroCount - 1) <= 0.0) {
        --nonZeroCount;
    }

    std::size_t required_size = std::max(static_cast<std::size_t>(2), nonZeroCount) - 2;

    std::vector<double> df;
    df.reserve(required_size);
    auto beatPeriod = std::vector<int>(required_size / 128 + 1);

    // skip first 2 results as it might have detect noise as onset
    // that's how vamp does and seems works best this way
    for (std::size_t i = 2; i < nonZeroCount; ++i) {
        df.push_back(m_detectionResults.at(i));
    }

    TempoTrackV2 tt(m_sampleRate, m_stepSizeFrames);
    tt.calculateBeatPeriod(df, beatPeriod);

    // Custom build: the tracker leans towards 120 BPM and reads music at about 170 BPM
    // as 113 (two thirds), and 180 BPM and more as half of that. Check the tracked tempo against the onsets themselves and,
    // if the faster or slower reading fits better, track again around that tempo.
    std::vector<double> periods;
    periods.reserve(beatPeriod.size());
    for (int period : beatPeriod) {
        if (period > 0) {
            periods.push_back(period);
        }
    }
    if (!periods.empty()) {
        const auto middle = periods.begin() + periods.size() / 2;
        std::nth_element(periods.begin(), middle, periods.end());
        const double period = *middle;
        const TempoCorrection::Result correction =
                TempoCorrection::analyze(df, period, kStepSecs, m_minBpm, m_maxBpm);
        if (correction.factor != 1.0) {
            const double trackedBpm = 60.0 / (period * kStepSecs);
            qDebug() << "AnalyzerQueenMaryBeats: tracked" << trackedBpm << "BPM; within" << m_minBpm
                     << "to" << m_maxBpm << "BPM the onsets fit" << trackedBpm * correction.factor
                     << "BPM (repeat strength: tracked" << correction.tracked << ", x1.5"
                     << correction.faster << ", x2" << correction.doubled << ", x2/3"
                     << correction.slower << "); tracking again at that tempo";
            std::fill(beatPeriod.begin(), beatPeriod.end(), 0);
            tt.calculateBeatPeriod(df, beatPeriod, trackedBpm * correction.factor, true);
        }
    }

    std::vector<double> beats;
    tt.calculateBeats(df, beatPeriod, beats);

    m_resultBeats.reserve(static_cast<int>(beats.size()));
    for (std::size_t i = 0; i < beats.size(); ++i) {
        // we add the halve m_stepSizeFrames here, because the beat
        // is detected between the two samples.
        const auto result = mixxx::audio::FramePos(
                (beats.at(i) * m_stepSizeFrames) + m_stepSizeFrames / 2);
        m_resultBeats.push_back(result);
    }

    m_pDetectionFunction.reset();
    return true;
}

} // namespace mixxx
