// GLEW must be included before any other OpenGL header, and Qt's OpenGL
// headers conflict with it, so its initialization lives in its own file.
#include <GL/glew.h>

#include "visualizer/visualizerglew.h"

bool visualizerInitGlew(const char** ppError) {
    // Needed for core profile contexts, otherwise GLEW skips modern entry points.
    glewExperimental = GL_TRUE;
    const GLenum result = glewInit();
    // GLEW 2.2 reports GLEW_ERROR_NO_GLX_DISPLAY on non-X11 platforms where
    // glewInit() actually succeeded; only treat real failures as errors.
    if (result != GLEW_OK && result != GLEW_ERROR_NO_GLX_DISPLAY) {
        if (ppError) {
            *ppError = reinterpret_cast<const char*>(glewGetErrorString(result));
        }
        return false;
    }
    // glewInit() can leave a harmless GL_INVALID_ENUM behind on core profiles.
    while (glGetError() != GL_NO_ERROR) {
    }
    return true;
}
