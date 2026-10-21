#pragma once

#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QRectF>
#include <QSize>
#include <memory>

/// Draws (part of) the visualizer picture into the current OpenGL viewport.
/// Each OpenGL context that shows the picture owns one of these; the
/// picture's texture is shared between Mixxx's contexts.
class VisualizerTextureDrawer : protected QOpenGLFunctions {
  public:
    VisualizerTextureDrawer();
    ~VisualizerTextureDrawer();

    /// Must be called with the target context current.
    void initialize();

    /// Draws the region `source` of the texture over the whole viewport.
    /// `source` is in normalized coordinates with (0,0) = top-left of the picture.
    void draw(unsigned int texture, const QRectF& source, float brightness = 1.f);

    /// Part of a picture of size `picture` that fills a target of size `target`
    /// without stretching (centered, cropped like CSS "cover").
    static QRectF coverRect(QSize picture, QSizeF target);

    /// Blends a label texture (with transparency) whose top-right corner sits at
    /// `topRight`, measured from the top-left of a view of size `viewport`.
    /// All sizes use the same units (widget units: the whole viewport is filled).
    void drawLabel(unsigned int texture, QSizeF labelSize, QSizeF viewport, QPointF topRight, float opacity);

  private:
    std::unique_ptr<QOpenGLShaderProgram> m_pShader;
};
