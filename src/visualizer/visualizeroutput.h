#pragma once

#include <QRect>
#include <QSize>

/// The video output: a borderless window that covers one whole screen (a
/// projector, TV or second monitor) and shows only the visualizer picture.
///
/// It is a plain native window that the render thread creates, draws and
/// destroys by itself, with the render thread's own OpenGL context. Nothing
/// of it lives on the main thread, so it keeps running at full speed while
/// the main thread is busy with the library, a search or the skin, and it
/// never takes the focus or the mouse from Mixxx.
class VisualizerOutput {
  public:
    VisualizerOutput();
    ~VisualizerOutput();

    /// Whether this platform has the native output (otherwise the caller
    /// falls back to the ordinary visualizer window).
    static bool isSupported();

    /// Covers `rect` (in physical desktop pixels). Call with the render
    /// context current; the window gets the same pixel format.
    bool open(const QRect& rect);
    void close();
    bool isOpen() const {
        return m_pWindow != nullptr;
    }
    /// The area asked for last, also if it could not be opened.
    QRect rect() const {
        return m_rect;
    }
    QSize pixelSize() const {
        return m_rect.size();
    }

    /// Makes the render context current on the window (false: skip the frame).
    bool beginFrame();
    /// Shows the frame, waiting for the display's refresh. Afterwards the
    /// context is still current on the window; the caller switches back.
    void endFrame();

  private:
    void* m_pWindow;  // HWND
    void* m_pDc;      // HDC
    void* m_pContext; // HGLRC of the render thread
    QRect m_rect;
    bool m_swapIntervalSet;
};
