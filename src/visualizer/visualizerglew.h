#pragma once

/// Loads the OpenGL entry points that projectM uses (through GLEW) for the
/// OpenGL context that is current on the calling thread.
/// Returns false and sets *ppError to a message on failure.
bool visualizerInitGlew(const char** ppError);
