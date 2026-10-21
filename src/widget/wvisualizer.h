#pragma once

#include "visualizer/visualizertexturedrawer.h"
#include "widget/wbasewidget.h"
#include "widget/wglwidget.h"

class VSyncThread;

/// Skin widget (<Visualizer/>) that shows the projectM visualizer inside
/// the Mixxx window, e.g. above or below the waveforms. Its height follows
/// the number of playing decks (set in Preferences > Visualizer).
class WVisualizer : public WGLWidget, public WBaseWidget {
    Q_OBJECT
  public:
    explicit WVisualizer(QWidget* pParent);
    ~WVisualizer() override;

  public slots:
    void render(VSyncThread* pVSyncThread);
    void swap();
    void slotHeightChanged(int height);

  protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeGL(int w, int h) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    void showEvent(QShowEvent* pEvent) override;
    void hideEvent(QHideEvent* pEvent) override;

  private:
    VisualizerTextureDrawer m_drawer;
    bool m_initialized;
    QSize m_pixelSize; // real drawing size, as reported by resizeGL()
};
