#pragma once

#include <QList>

#include "proto/keys.pb.h"

/// How likely a track is to mix well with what is playing, from its tempo and key.
///
/// Every score is between 0 (does not fit) and 1 (fits perfectly).
namespace RelatedTrackScore {

/// What a deck is playing: its current tempo (with the pitch fader) and key.
struct Source {
    double bpm = 0.0; // <= 0: unknown
    mixxx::track::io::key::ChromaticKey key = mixxx::track::io::key::INVALID;
};

/// Tempo: 1 for the same tempo, falling to 0 at 8 % apart. Half and double
/// tempo (e.g. 87 against 174) count too, a little lower. Unknown tempo: 0.5.
double tempo(double sourceBpm, double trackBpm);

/// Key, by the Camelot / Open Key wheel: 1 same key, 0.9 one step around the
/// wheel or the relative major / minor, 0.6 one step and the other mode,
/// 0.5 two steps ("energy boost") or a semitone up, otherwise 0.15.
/// Unknown key: 0.5.
double key(mixxx::track::io::key::ChromaticKey sourceKey,
        mixxx::track::io::key::ChromaticKey trackKey);

/// Tempo and key together, against one deck.
double match(const Source& source, double trackBpm, mixxx::track::io::key::ChromaticKey trackKey);

/// Against several decks at once: the track has to fit all of them, so the
/// weakest fit counts as much as the average.
double match(const QList<Source>& sources,
        double trackBpm,
        mixxx::track::io::key::ChromaticKey trackKey);

} // namespace RelatedTrackScore
