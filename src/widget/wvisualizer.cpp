#include "widget/wvisualizer.h"

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLWindow>
#include <QtDebug>

#include "moc_wvisualizer.cpp"
#include "visualizer/visualizermanager.h"
#include "visualizer/visualizerrenderer.h"

WVisualizer::WVisualizer(QWidget* pParent)
        : WGLWidget(pParent),
          WBaseWidget(this),
          m_initialized(false) {
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    if (VisualizerManager* pManager = VisualizerManager::instance()) {
        connect(pManager,
                &VisualizerManager::embeddedHeightChanged,
                this,
                &WVisualizer::slotHeightChanged);
        slotHeightChanged(pManager->embeddedHeight());
    }
}

WVisualizer::~WVisualizer() {
    if (VisualizerManager* pManager = VisualizerManager::instance()) {
        pManager->unregisterView(this);
    }
}

void WVisualizer::slotHeightChanged(int height) {
    VisualizerManager* pManager = VisualizerManager::instance();
    if (pManager && pManager->libraryHidden() &&
            objectName() == QLatin1String("VisualizerAboveLibrary")) {
        // In the library's space: at least the usual height, and all the room there is.
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setMinimumHeight(height);
        setMaximumHeight(QWIDGETSIZE_MAX);
        return;
    }
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(height);
}

void WVisualizer::showEvent(QShowEvent* pEvent) {
    WGLWidget::showEvent(pEvent);
    if (VisualizerManager* pManager = VisualizerManager::instance()) {
        // The skin sets the object name after construction; size by it now.
        slotHeightChanged(pManager->embeddedHeight());
        pManager->registerView(this);
    }
}

void WVisualizer::hideEvent(QHideEvent* pEvent) {
    if (VisualizerManager* pManager = VisualizerManager::instance()) {
        pManager->unregisterView(this);
    }
    WGLWidget::hideEvent(pEvent);
}

void WVisualizer::initializeGL() {
    m_drawer.initialize();
    m_initialized = true;
}

void WVisualizer::resizeGL(int w, int h) {
    m_pixelSize = QSize(w, h);
}

void WVisualizer::render(VSyncThread* pVSyncThread) {
    Q_UNUSED(pVSyncThread);
    if (!shouldRender() || !isVisible()) {
        return;
    }
    makeCurrentIfNeeded();
    paintGL();
    doneCurrent();
}

void WVisualizer::swap() {
    if (!shouldRender() || !isVisible()) {
        return;
    }
    makeCurrentIfNeeded();
    swapBuffers();
    doneCurrent();
}

void WVisualizer::paintGL() {
    QOpenGLContext* pContext = QOpenGLContext::currentContext();
    if (!pContext) {
        return;
    }
    if (!m_initialized) {
        initializeGL();
    }
    QOpenGLFunctions* pGl = pContext->functions();
    // Draw at the size the GL view really has (it is not always scaled like
    // the widget by the Windows display scaling).
    if (m_pixelSize.isEmpty()) {
        GLint viewport[4] = {0, 0, 0, 0};
        pGl->glGetIntegerv(GL_VIEWPORT, viewport);
        m_pixelSize = QSize(viewport[2], viewport[3]);
    }
    pGl->glViewport(0, 0, m_pixelSize.width(), m_pixelSize.height());
    pGl->glClearColor(0.f, 0.f, 0.f, 1.f);
    pGl->glClear(GL_COLOR_BUFFER_BIT);
    VisualizerManager* pManager = VisualizerManager::instance();
    VisualizerRenderer* pRenderer = pManager ? pManager->renderer() : nullptr;
    if (pRenderer && pRenderer->isRunning()) {
        m_drawer.draw(pRenderer->texture(),
                VisualizerTextureDrawer::coverRect(pRenderer->size(), size()));
        // Preset name in the top-right corner after a preset change.
        // (In widget units: the GL surface is stretched over the whole widget.)
        constexpr double kLabelMargin = 10.0;
        m_drawer.drawLabel(pRenderer->presetNameTexture(),
                QSizeF(pRenderer->presetNameSize()) / devicePixelRatioF(),
                QSizeF(size()),
                QPointF(width() - kLabelMargin, kLabelMargin),
                pRenderer->presetNameOpacity());
    }
}

void WVisualizer::mouseDoubleClickEvent(QMouseEvent* pEvent) {
    Q_UNUSED(pEvent);
    // Double-click: also show the picture fullscreen in its own window.
    if (VisualizerManager* pManager = VisualizerManager::instance()) {
        pManager->toggleFullscreenWindow();
    }
}
