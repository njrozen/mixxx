#include "library/related/relatedtrackscore.h"

#include <algorithm>
#include <cmath>

#include "track/keyutils.h"

namespace RelatedTrackScore {

namespace {

constexpr double kTempoZeroAt = 0.08; // 8 % apart: no tempo match at all
constexpr double kOctaveWeight = 0.85; // half or double tempo
constexpr double kTempoWeight = 0.55;
constexpr double kKeyWeight = 0.45;

bool isValidKey(mixxx::track::io::key::ChromaticKey key) {
    return key != mixxx::track::io::key::INVALID;
}

} // namespace

double tempo(double sourceBpm, double trackBpm) {
    if (sourceBpm <= 0.0 || trackBpm <= 0.0) {
        return 0.5;
    }
    double best = 0.0;
    for (const auto& [factor, weight] : {std::pair{1.0, 1.0},
                 std::pair{2.0, kOctaveWeight},
                 std::pair{0.5, kOctaveWeight}}) {
        const double apart = std::abs(trackBpm * factor - sourceBpm) / sourceBpm;
        best = std::max(best, weight * std::max(0.0, 1.0 - apart / kTempoZeroAt));
    }
    return best;
}

double key(mixxx::track::io::key::ChromaticKey sourceKey,
        mixxx::track::io::key::ChromaticKey trackKey) {
    if (!isValidKey(sourceKey) || !isValidKey(trackKey)) {
        return 0.5;
    }
    if (sourceKey == trackKey) {
        return 1.0;
    }
    // Steps around the wheel (1..12), and whether major / minor differs.
    const int sourceNumber = KeyUtils::keyToOpenKeyNumber(sourceKey);
    const int trackNumber = KeyUtils::keyToOpenKeyNumber(trackKey);
    const int forward = (trackNumber - sourceNumber + 12) % 12;
    const int steps = std::min(forward, 12 - forward);
    const bool sameMode = KeyUtils::keyIsMajor(sourceKey) == KeyUtils::keyIsMajor(trackKey);
    if (steps == 0) {
        return 0.9; // relative major / minor
    }
    if (steps == 1) {
        return sameMode ? 0.9 : 0.6;
    }
    if (sameMode && (steps == 2 || forward == 7)) {
        return 0.5; // two steps, or a semitone up
    }
    return 0.15;
}

double match(const Source& source, double trackBpm, mixxx::track::io::key::ChromaticKey trackKey) {
    return kTempoWeight * tempo(source.bpm, trackBpm) + kKeyWeight * key(source.key, trackKey);
}

double match(const QList<Source>& sources,
        double trackBpm,
        mixxx::track::io::key::ChromaticKey trackKey) {
    if (sources.isEmpty()) {
        return 0.0;
    }
    double sum = 0.0;
    double weakest = 1.0;
    for (const Source& source : sources) {
        const double score = match(source, trackBpm, trackKey);
        sum += score;
        weakest = std::min(weakest, score);
    }
    return 0.5 * sum / sources.size() + 0.5 * weakest;
}

} // namespace RelatedTrackScore
