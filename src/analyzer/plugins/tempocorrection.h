#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace mixxx {

/// The beat tracker prefers tempi around 120 BPM. Music at about 170 BPM with
/// steady eighth notes (drum & bass, hardcore...) also repeats every beat and
/// a half, which is 113 BPM, and the tracker then settles on that: two thirds
/// of the real tempo. The same grid read the other way turns a slow shuffle
/// into a tempo that is half again too fast.
///
/// Music at 180 BPM and more with a kick on every beat (hardcore, gabber) is
/// tracked at half its tempo for the same reason.
///
/// This looks at the onset detection function itself, without any preferred
/// tempo, and compares how well it repeats at the tracked beat period and at
/// 2/3, 3/2 and half of it.
///
/// The result always lies in the BPM range from the preferences (70 to 180 by
/// default, as in RBXPORT and Rekordbox): a tempo outside it is halved or
/// doubled into it, and no correction leads out of it.
class TempoCorrection {
  public:
    struct Result {
        double factor = 1.0; // multiply the tracked tempo by this (1, 1.5, 2/3 or those halved or doubled)
        // How strongly the onsets repeat at the tracked beat, at the beat of
        // 1.5 x the tempo and at the beat of 2/3 x the tempo.
        double tracked = 0.0;
        double faster = 0.0;
        double slower = 0.0;
        double doubled = 0.0; // ... and at the beat of 2 x the tempo
    };

    /// `df`: onset detection function, one value per step.
    /// `period`: tracked beat period in steps. `stepSecs`: length of a step.
    /// `minBpm`, `maxBpm`: the range the tempo has to end up in.
    static Result analyze(const std::vector<double>& df,
            double period,
            double stepSecs,
            double minBpm,
            double maxBpm) {
        Result result;
        if (period <= 0.0 || stepSecs <= 0.0 || df.size() < 16 * period) {
            return result;
        }
        const double bpm = 60.0 / (period * stepSecs);
        const Autocorrelation acf(df, static_cast<int>(period * 1.5 * kCombTeeth * 1.05) + 2);
        result.tracked = acf.bestComb(period);
        result.faster = acf.bestComb(period / 1.5);
        result.slower = acf.bestComb(period * 1.5);
        result.doubled = acf.bestComb(period / 2.0);
        if (result.tracked <= 0.0) {
            return result;
        }
        // Faster: the onsets repeat at least as well at the faster beat. (In a library of
        // 80 test tracks, wrongly tracked ones scored 1.05 to 1.17 times the tracked beat
        // here and correctly tracked ones at most 0.78 times.)
        // Slower: only when it is far better, since half and whole notes always repeat well.
        // Double: a slow tracked tempo whose half beats repeat about as well as its beats,
        // which is a kick on each of them. (Of 48 slow-tracked test tracks, those really at
        // twice the tempo scored 0.97 to 1.14 times the tracked beat, slow ones at most 0.91.)
        const bool faster = bpm * 1.5 <= maxBpm && result.faster >= kFasterAtLeast * result.tracked &&
                result.faster >= result.slower;
        const bool doubled = bpm * 2.0 <= maxBpm && result.doubled >= kDoubledAtLeast * result.tracked;
        if (doubled && (!faster || result.doubled >= result.faster)) {
            result.factor = 2.0;
        } else if (faster) {
            result.factor = 1.5;
        } else if (bpm / 1.5 >= minBpm && result.slower > kSlowerAtLeast * result.tracked) {
            result.factor = 1.0 / 1.5;
        }
        // Into the range, by octaves.
        while (bpm * result.factor > maxBpm && bpm * result.factor / 2.0 >= minBpm) {
            result.factor /= 2.0;
        }
        while (bpm * result.factor < minBpm && bpm * result.factor * 2.0 <= maxBpm) {
            result.factor *= 2.0;
        }
        return result;
    }

  private:
    static constexpr int kCombTeeth = 4; // repeats checked: after 1, 2, 3 and 4 beats
    static constexpr double kFasterAtLeast = 1.0;
    static constexpr double kSlowerAtLeast = 1.25;
    static constexpr double kDoubledAtLeast = 0.95;

    /// How much the detection function looks like itself some steps later.
    class Autocorrelation {
      public:
        Autocorrelation(const std::vector<double>& df, int maxLag)
                : m_values(std::max(1, std::min(maxLag, static_cast<int>(df.size()) / 2)), 0.0) {
            const size_t size = df.size();
            double mean = 0.0;
            for (double value : df) {
                mean += value;
            }
            mean /= size;
            std::vector<double> centered(size);
            double energy = 0.0;
            for (size_t i = 0; i < size; ++i) {
                centered[i] = df[i] - mean;
                energy += centered[i] * centered[i];
            }
            if (energy <= 0.0) {
                return;
            }
            for (size_t lag = 0; lag < m_values.size(); ++lag) {
                double sum = 0.0;
                for (size_t i = 0; i + lag < size; ++i) {
                    sum += centered[i] * centered[i + lag];
                }
                // Per overlapping step, relative to no lag at all.
                m_values[lag] = (sum / (size - lag)) / (energy / size);
            }
        }

        double at(double lag) const {
            const int below = static_cast<int>(lag);
            if (below < 0 || below + 1 >= static_cast<int>(m_values.size())) {
                return 0.0;
            }
            const double share = lag - below;
            return m_values[below] * (1.0 - share) + m_values[below + 1] * share;
        }

        /// Average repeat strength after 1 to kCombTeeth beats of this period.
        double comb(double period) const {
            double sum = 0.0;
            for (int tooth = 1; tooth <= kCombTeeth; ++tooth) {
                sum += at(period * tooth);
            }
            return sum / kCombTeeth;
        }

        /// The tracked period is only known to a step or so: take the best nearby.
        double bestComb(double period) const {
            double best = 0.0;
            for (double factor = 0.97; factor <= 1.03; factor += 0.0025) {
                best = std::max(best, comb(period * factor));
            }
            return best;
        }

      private:
        std::vector<double> m_values;
    };
};

} // namespace mixxx
