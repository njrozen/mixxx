#include "visualizer/visualizeraudiotap.h"

#include "util/fifo.h"
#include "util/math.h"

namespace {

// ~170 ms of stereo audio at 48 kHz; must be a power of two.
constexpr int kFifoSize = 16384;

FIFO<CSAMPLE>& fifo() {
    static FIFO<CSAMPLE> s_fifo(kFifoSize);
    return s_fifo;
}

FIFO<CSAMPLE>& linkFifo() {
    static FIFO<CSAMPLE> s_fifo(kFifoSize);
    return s_fifo;
}

} // namespace

std::atomic<bool> VisualizerAudioTap::s_active{false};
std::atomic<bool> VisualizerAudioTap::s_linkActive{false};

void VisualizerAudioTap::write(const CSAMPLE* pInterleavedStereo, int frames) {
    if (s_linkActive.load(std::memory_order_relaxed)) {
        FIFO<CSAMPLE>& link = linkFifo();
        const int samples = math_min(frames * 2, link.writeAvailable());
        if (samples > 0) {
            link.write(pInterleavedStereo, samples);
        }
    }
    if (!isActive()) {
        return;
    }
    FIFO<CSAMPLE>& buffer = fifo();
    const int samples = math_min(frames * 2, buffer.writeAvailable());
    if (samples > 0) {
        buffer.write(pInterleavedStereo, samples);
    }
}

int VisualizerAudioTap::read(CSAMPLE* pDest, int maxSamples) {
    FIFO<CSAMPLE>& buffer = fifo();
    // Keep the sample count even so left/right stay paired.
    const int samples = math_min(maxSamples, buffer.readAvailable()) & ~1;
    if (samples <= 0) {
        return 0;
    }
    return buffer.read(pDest, samples);
}

void VisualizerAudioTap::setActive(bool active) {
    FIFO<CSAMPLE>& buffer = fifo();
    if (!active) {
        s_active.store(false, std::memory_order_relaxed);
        // The engine may still be inside write(); flushing from the reader
        // side is safe for a single-producer/single-consumer ring.
        buffer.flushReadData(buffer.readAvailable());
        return;
    }
    s_active.store(true, std::memory_order_relaxed);
}

void VisualizerAudioTap::setLinkActive(bool active) {
    s_linkActive.store(active, std::memory_order_relaxed);
    if (!active) {
        FIFO<CSAMPLE>& buffer = linkFifo();
        buffer.flushReadData(buffer.readAvailable());
    }
}

int VisualizerAudioTap::readLink(CSAMPLE* pDest, int maxSamples) {
    FIFO<CSAMPLE>& buffer = linkFifo();
    const int samples = math_min(maxSamples, buffer.readAvailable()) & ~1;
    if (samples <= 0) {
        return 0;
    }
    return buffer.read(pDest, samples);
}
