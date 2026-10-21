#pragma once

#include <QOpenGLWindow>
#include <functional>

#include "visualizer/visualizertexturedrawer.h"

class VisualizerRenderer;

/// Separate top-level window showing the visualizer picture.
///
/// Double-click or F/F11 toggles fullscreen, Esc leaves it.
/// N/Right = next preset, P/Left = previous, R = random, L = lock.
class VisualizerWindow : public QOpenGLWindow {
    Q_OBJECT
  public:
    explicit VisualizerWindow(VisualizerRenderer* pRenderer);
    ~VisualizerWindow() override;

  signals:
    void keyCommand(int key);
    void closed();

  protected:
    void initializeGL() override;
    void paintGL() override;
    void keyPressEvent(QKeyEvent* pEvent) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    bool event(QEvent* pEvent) override;

  private:
    void toggleFullScreen();

    VisualizerRenderer* m_pRenderer;
    VisualizerTextureDrawer m_drawer;
};
