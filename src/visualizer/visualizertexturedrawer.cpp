#include "visualizer/visualizertexturedrawer.h"

#include <QOpenGLContext>
#include <QOpenGLExtraFunctions>
#include <QtDebug>
#include <array>

#include "visualizer/visualizerrenderer.h"

namespace {

// Same GLSL dialect as Mixxx's own GL widgets (compatibility profile).
const char* kVertexShader = R"--(
attribute highp vec2 position;
attribute highp vec2 texcoord;
varying highp vec2 vTexcoord;
void main()
{
    vTexcoord = texcoord;
    gl_Position = vec4(position, 0.0, 1.0);
}
)--";

const char* kFragmentShader = R"--(
uniform sampler2D picture;
uniform highp float brightness;
uniform highp float opacity;
uniform highp float useAlpha;
varying highp vec2 vTexcoord;
void main()
{
    highp vec4 c = texture2D(picture, vTexcoord);
    gl_FragColor = vec4(c.rgb * brightness, mix(1.0, c.a, useAlpha) * opacity);
}
)--";

} // namespace

VisualizerTextureDrawer::VisualizerTextureDrawer() = default;
VisualizerTextureDrawer::~VisualizerTextureDrawer() = default;

void VisualizerTextureDrawer::initialize() {
    initializeOpenGLFunctions();
    m_pShader = std::make_unique<QOpenGLShaderProgram>();
    m_pShader->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader);
    m_pShader->addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader);
    if (!m_pShader->link()) {
        qWarning() << "Visualizer: drawing shader failed:" << m_pShader->log();
    }
}

QRectF VisualizerTextureDrawer::coverRect(QSize picture, QSizeF target) {
    if (picture.isEmpty() || target.isEmpty()) {
        return QRectF(0, 0, 1, 1);
    }
    const double pictureAspect = static_cast<double>(picture.width()) / picture.height();
    const double targetAspect = target.width() / target.height();
    if (targetAspect > pictureAspect) {
        // Target is wider: use the full width, crop top and bottom.
        const double h = pictureAspect / targetAspect;
        return QRectF(0, (1 - h) / 2, 1, h);
    }
    const double w = targetAspect / pictureAspect;
    return QRectF((1 - w) / 2, 0, w, 1);
}

void VisualizerTextureDrawer::draw(unsigned int texture, const QRectF& source, float brightness) {
    if (!m_pShader || !m_pShader->isLinked() || texture == 0) {
        return;
    }
    // Textures rendered by OpenGL are stored bottom-up, so flip vertically.
    const float u1 = static_cast<float>(source.left());
    const float u2 = static_cast<float>(source.right());
    const float v1 = static_cast<float>(1.0 - source.bottom());
    const float v2 = static_cast<float>(1.0 - source.top());
    const std::array<float, 8> positions = {-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f};
    const std::array<float, 8> texcoords = {u1, v1, u2, v1, u1, v2, u2, v2};

    m_pShader->bind();
    const int positionLocation = m_pShader->attributeLocation("position");
    const int texcoordLocation = m_pShader->attributeLocation("texcoord");
    m_pShader->setUniformValue("picture", 0);
    m_pShader->setUniformValue("brightness", brightness);
    m_pShader->setUniformValue("opacity", 1.f);
    m_pShader->setUniformValue("useAlpha", 0.f);
    m_pShader->enableAttributeArray(positionLocation);
    m_pShader->enableAttributeArray(texcoordLocation);
    m_pShader->setAttributeArray(positionLocation, GL_FLOAT, positions.data(), 2);
    m_pShader->setAttributeArray(texcoordLocation, GL_FLOAT, texcoords.data(), 2);

    // Wait on the GPU (not here) until the renderer's context has finished the picture.
    if (void* pFence = VisualizerRenderer::fenceFor(texture)) {
        QOpenGLContext* pContext = QOpenGLContext::currentContext();
        if (pContext && (pContext->format().version() >= qMakePair(3, 2) || pContext->isOpenGLES())) {
            pContext->extraFunctions()->glWaitSync(static_cast<GLsync>(pFence), 0, GL_TIMEOUT_IGNORED);
        }
    }

    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_pShader->disableAttributeArray(positionLocation);
    m_pShader->disableAttributeArray(texcoordLocation);
    m_pShader->release();
}

void VisualizerTextureDrawer::drawLabel(unsigned int texture,
        QSizeF labelSize,
        QSizeF viewport,
        QPointF topRight,
        float opacity) {
    if (!m_pShader || !m_pShader->isLinked() || texture == 0 || opacity <= 0.f ||
            viewport.isEmpty()) {
        return;
    }
    // Pixel rectangle -> clip space (y up).
    auto toClipX = [&viewport](double x) {
        return static_cast<float>(x / viewport.width() * 2.0 - 1.0);
    };
    auto toClipY = [&viewport](double y) {
        return static_cast<float>(1.0 - y / viewport.height() * 2.0);
    };
    const float x1 = toClipX(topRight.x() - labelSize.width());
    const float x2 = toClipX(topRight.x());
    const float y1 = toClipY(topRight.y() + labelSize.height());
    const float y2 = toClipY(topRight.y());
    const std::array<float, 8> positions = {x1, y1, x2, y1, x1, y2, x2, y2};
    // The label image rows run top-down: row 0 at the top edge.
    const std::array<float, 8> texcoords = {0.f, 1.f, 1.f, 1.f, 0.f, 0.f, 1.f, 0.f};

    m_pShader->bind();
    const int positionLocation = m_pShader->attributeLocation("position");
    const int texcoordLocation = m_pShader->attributeLocation("texcoord");
    m_pShader->setUniformValue("picture", 0);
    m_pShader->setUniformValue("brightness", 1.f);
    m_pShader->setUniformValue("opacity", opacity);
    m_pShader->setUniformValue("useAlpha", 1.f);
    m_pShader->enableAttributeArray(positionLocation);
    m_pShader->enableAttributeArray(texcoordLocation);
    m_pShader->setAttributeArray(positionLocation, GL_FLOAT, positions.data(), 2);
    m_pShader->setAttributeArray(texcoordLocation, GL_FLOAT, texcoords.data(), 2);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);

    m_pShader->disableAttributeArray(positionLocation);
    m_pShader->disableAttributeArray(texcoordLocation);
    m_pShader->release();
}
