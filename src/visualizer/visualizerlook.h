#pragma once

/// Picture adjustments applied on top of the projectM image, driven by the
/// mixer controls (see VisualizerAspect). Neutral values leave the image as is.
struct VisualizerLook {
    float zoom = 1.f;         // >1 zooms in, <1 zooms out
    float rotation = 0.f;     // radians
    float swirl = 0.f;        // twist strength, sign = direction
    float ripple = 0.f;       // 0..1 distortion amount
    float kaleidoscope = 0.f; // number of mirrored slices (<2 = off)
    float hue = 0.f;          // radians of colour rotation
    float saturation = 1.f;   // 0 = grey, 1 = normal, >1 = vivid
    float brightness = 1.f;   // multiplier
    float reactivity = 1.f;   // multiplies the reactivity setting
};
