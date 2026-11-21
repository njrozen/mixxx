#pragma once

#include <atomic>

#include "util/types.h"

/// Hands the main mix from the audio engine to the visualizer.
///
/// The engine thread calls write() once per audio callback; the visualizer
/// reads whatever has arrived once per video frame. The buffer is a
/// lock-free single-producer/single-consumer ring, so the engine never
/// blocks. Nothing is copied unless a visualizer is reading.
class VisualizerAudioTap {
  public:
    /// Engine thread: append interleaved stereo frames (dropped if full).
    static void write(const CSAMPLE* pInterleavedStereo, int frames);

    /// GUI thread: read up to maxSamples interleaved samples, returns count.
    static int read(CSAMPLE* pDest, int maxSamples);

    /// Start/stop capturing. Stopping also discards buffered audio.
    static void setActive(bool active);
    /// The MixxxDroid link's own copy (a second reader would steal the visualizer's audio).
    static void setLinkActive(bool active);
    static int readLink(CSAMPLE* pDest, int maxSamples);

    static bool isActive() {
        return s_active.load(std::memory_order_relaxed);
    }

  private:
    static std::atomic<bool> s_active;
    static std::atomic<bool> s_linkActive;
};
