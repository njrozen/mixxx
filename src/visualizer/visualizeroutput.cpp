#include "visualizer/visualizeroutput.h"

#include <QtDebug>
#include <QtGlobal>

#ifdef Q_OS_WIN

#include <windows.h>

namespace {

const wchar_t* kWindowClass = L"MixxxVisualizerOutput";

LRESULT CALLBACK outputWindowProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SETCURSOR:
        // No mouse pointer on the projector.
        SetCursor(nullptr);
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
        // Only Mixxx closes it.
        return 0;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    default:
        return DefWindowProcW(hWnd, message, wParam, lParam);
    }
}

bool registerWindowClass() {
    static bool s_registered = false;
    if (s_registered) {
        return true;
    }
    WNDCLASSEXW windowClass = {};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_OWNDC;
    windowClass.lpfnWndProc = &outputWindowProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    windowClass.lpszClassName = kWindowClass;
    s_registered = RegisterClassExW(&windowClass) != 0;
    return s_registered;
}

} // namespace

VisualizerOutput::VisualizerOutput()
        : m_pWindow(nullptr),
          m_pDc(nullptr),
          m_pContext(nullptr),
          m_swapIntervalSet(false) {
}

VisualizerOutput::~VisualizerOutput() {
    close();
}

bool VisualizerOutput::isSupported() {
    return true;
}

bool VisualizerOutput::open(const QRect& rect) {
    close();
    m_rect = rect;
    // The render context and the pixel format of the surface it is current on.
    const HGLRC context = wglGetCurrentContext();
    const HDC currentDc = wglGetCurrentDC();
    if (!context || !currentDc || !registerWindowClass()) {
        return false;
    }
    const int pixelFormat = GetPixelFormat(currentDc);
    PIXELFORMATDESCRIPTOR descriptor = {};
    if (pixelFormat == 0 ||
            !DescribePixelFormat(currentDc, pixelFormat, sizeof(descriptor), &descriptor)) {
        return false;
    }
    // Borderless, above the taskbar of that screen, never activated, not in the taskbar.
    const HWND window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
            kWindowClass,
            L"Mixxx Visualizer Output",
            WS_POPUP,
            rect.x(),
            rect.y(),
            rect.width(),
            // One pixel more than the screen: a window of exactly the screen's size makes
            // graphics drivers switch to exclusive fullscreen, which stalls drawing from a
            // window that is not the active one.
            rect.height() + 1,
            nullptr,
            nullptr,
            GetModuleHandleW(nullptr),
            nullptr);
    if (!window) {
        return false;
    }
    const HDC dc = GetDC(window);
    if (!dc || !SetPixelFormat(dc, pixelFormat, &descriptor)) {
        qWarning() << "Visualizer: the video output cannot use the picture's pixel format";
        DestroyWindow(window);
        return false;
    }
    ShowWindow(window, SW_SHOWNOACTIVATE);
    m_pWindow = window;
    m_pDc = dc;
    m_pContext = context;
    m_swapIntervalSet = false;
    return true;
}

void VisualizerOutput::close() {
    m_rect = QRect();
    if (!m_pWindow) {
        return;
    }
    if (wglGetCurrentDC() == static_cast<HDC>(m_pDc)) {
        wglMakeCurrent(nullptr, nullptr);
    }
    DestroyWindow(static_cast<HWND>(m_pWindow));
    m_pWindow = nullptr;
    m_pDc = nullptr;
    m_pContext = nullptr;
}

bool VisualizerOutput::beginFrame() {
    if (!m_pWindow) {
        return false;
    }
    // The window belongs to this thread, so its messages are handled here.
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&message);
    }
    if (!wglMakeCurrent(static_cast<HDC>(m_pDc), static_cast<HGLRC>(m_pContext))) {
        return false;
    }
    if (!m_swapIntervalSet) {
        m_swapIntervalSet = true;
        // In step with the display: no tearing, and the swap paces the thread.
        using SwapInterval = BOOL(WINAPI*)(int);
        if (const auto setSwapInterval =
                        reinterpret_cast<SwapInterval>(wglGetProcAddress("wglSwapIntervalEXT"))) {
            setSwapInterval(1);
        }
    }
    return true;
}

void VisualizerOutput::endFrame() {
    if (m_pDc) {
        SwapBuffers(static_cast<HDC>(m_pDc));
    }
}

#else // !Q_OS_WIN

VisualizerOutput::VisualizerOutput()
        : m_pWindow(nullptr),
          m_pDc(nullptr),
          m_pContext(nullptr),
          m_swapIntervalSet(false) {
}

VisualizerOutput::~VisualizerOutput() = default;

bool VisualizerOutput::isSupported() {
    return false;
}

bool VisualizerOutput::open(const QRect& rect) {
    m_rect = rect;
    return false;
}

void VisualizerOutput::close() {
    m_rect = QRect();
}

bool VisualizerOutput::beginFrame() {
    return false;
}

void VisualizerOutput::endFrame() {
}

#endif
