#include "visualizer/visualizerwindow.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>

#include "moc_visualizerwindow.cpp"
#include "visualizer/visualizerrenderer.h"

VisualizerWindow::VisualizerWindow(VisualizerRenderer* pRenderer)
        : QOpenGLWindow(QOpenGLWindow::NoPartialUpdate),
          m_pRenderer(pRenderer) {
    // Default format: shares textures with the renderer and Mixxx's views.
    setTitle(tr("Mixxx Visualizer"));
    resize(960, 540);
    connect(m_pRenderer, &VisualizerRenderer::frameRendered, this, [this]() { update(); });
}

VisualizerWindow::~VisualizerWindow() = default;

void VisualizerWindow::initializeGL() {
    m_drawer.initialize();
}

void VisualizerWindow::paintGL() {
    QOpenGLFunctions* pGl = context()->functions();
    const qreal ratio = devicePixelRatio();
    pGl->glViewport(0, 0, static_cast<int>(width() * ratio), static_cast<int>(height() * ratio));
    pGl->glClearColor(0.f, 0.f, 0.f, 1.f);
    pGl->glClear(GL_COLOR_BUFFER_BIT);
    m_drawer.draw(m_pRenderer->texture(),
            VisualizerTextureDrawer::coverRect(m_pRenderer->size(), size()));
    VisualizerRenderer* pRenderer = m_pRenderer;
    // Preset name in the top-right corner after a preset change.
    constexpr double kLabelMargin = 12.0;
    m_drawer.drawLabel(pRenderer->presetNameTexture(),
            QSizeF(pRenderer->presetNameSize()) / ratio,
            QSizeF(size()),
            QPointF(width() - kLabelMargin, kLabelMargin),
            pRenderer->presetNameOpacity());
}

void VisualizerWindow::toggleFullScreen() {
    if (visibility() == QWindow::FullScreen) {
        showNormal();
    } else {
        showFullScreen();
    }
}

void VisualizerWindow::keyPressEvent(QKeyEvent* pEvent) {
    switch (pEvent->key()) {
    case Qt::Key_F:
    case Qt::Key_F11:
        toggleFullScreen();
        return;
    case Qt::Key_Escape:
        if (visibility() == QWindow::FullScreen) {
            showNormal();
        }
        return;
    default:
        emit keyCommand(pEvent->key());
        QOpenGLWindow::keyPressEvent(pEvent);
    }
}

void VisualizerWindow::mouseDoubleClickEvent(QMouseEvent* pEvent) {
    Q_UNUSED(pEvent);
    toggleFullScreen();
}

bool VisualizerWindow::event(QEvent* pEvent) {
    if (pEvent->type() == QEvent::Close) {
        emit closed();
    }
    return QOpenGLWindow::event(pEvent);
}
