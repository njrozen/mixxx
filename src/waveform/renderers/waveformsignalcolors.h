#pragma once

#include <QColor>
#include <cmath>
#include <QDomNode>

#include "skin/legacy/skincontext.h"

class WaveformSignalColors {
  public:
    WaveformSignalColors();
    virtual ~WaveformSignalColors() {}

    bool setup(const QDomNode &node, const SkinContext& context);

    /// Custom build: the low / mid / high colours of the Filtered waveforms and
    /// overviews are blue, orange and white, as on RBXPORT, Rekordbox and CDJs
    /// ("3 band"), instead of the skin's. Takes effect when the skin is loaded.
    static void setThreeBandColors(bool enabled) {
        s_threeBandColors = enabled;
    }
    static bool threeBandColors() {
        return s_threeBandColors;
    }
    /// With the 3-band colours the mids and highs are drawn a little shorter than
    /// they measure, in front of the bass, so all three stay visible (as on CDJs).
    static float midScale() {
        return s_threeBandColors ? 0.9f : 1.f;
    }
    static float highScale() {
        return s_threeBandColors ? 0.75f : 1.f;
    }
    /// Height to draw for a band level (0 to `maxValue`). With the 3-band look the
    /// quieter parts are drawn larger, so the waveform fills its lane as on RBXPORT
    /// and CDJs instead of a thin line with only the kicks sticking out.
    static float shapeValue(float value, float maxValue) {
        if (!s_threeBandColors || value <= 0.f) {
            return value;
        }
        return maxValue * std::pow(value / maxValue, kThreeBandShape);
    }
    /// The 3-band look also marks every beat at the top and bottom edge, in red on
    /// the first beat of each bar.
    static bool beatMarkers() {
        return s_threeBandColors;
    }

    inline const QColor& getSignalColor() const {
        return m_signalColor;
    }
    inline const QColor& getLowColor() const {
        return m_lowColor;
    }
    inline const QColor& getMidColor() const {
        return m_midColor;
    }
    inline const QColor& getHighColor() const {
        return m_highColor;
    }
    inline const QColor& getRgbLowColor() const {
        return m_rgbLowColor;
    }
    inline const QColor& getRgbMidColor() const {
        return m_rgbMidColor;
    }
    inline const QColor& getRgbHighColor() const {
        return m_rgbHighColor;
    }
    inline const QColor& getRgbLowFilteredColor() const {
        return m_rgbLowFilteredColor;
    }
    inline const QColor& getRgbMidFilteredColor() const {
        return m_rgbMidFilteredColor;
    }
    inline const QColor& getRgbHighFilteredColor() const {
        return m_rgbHighFilteredColor;
    }
    inline const QColor& getAxesColor() const {
        return m_axesColor;
    }
    inline const QColor& getPlayPosColor() const {
        return m_playPosColor;
    }
    inline const QColor& getPlayedOverlayColor() const {
        return m_playedOverlayColor;
    }
    inline const QColor& getPassthroughOverlayColor() const {
        return m_passthroughOverlayColor;
    }
    inline const QColor& getPassthroughLabelColor() const {
        return m_passthroughLabelColor;
    }
    inline const QColor& getBgColor() const {
        return m_bgColor;
    }
    inline int getDimBrightThreshold() const {
        return m_dimBrightThreshold;
    }

  protected:
    static constexpr float kThreeBandShape = 0.8f;
    static bool s_threeBandColors;
    void fallBackFromSignalColor();
    void fallBackDefaultColor();

    double stableHue(double hue) const;

  private:
    QColor m_signalColor;
    QColor m_lowColor;
    QColor m_midColor;
    QColor m_highColor;
    QColor m_rgbLowColor;
    QColor m_rgbMidColor;
    QColor m_rgbHighColor;
    QColor m_rgbLowFilteredColor;
    QColor m_rgbMidFilteredColor;
    QColor m_rgbHighFilteredColor;
    QColor m_axesColor;
    QColor m_playPosColor;
    QColor m_playedOverlayColor;
    QColor m_passthroughOverlayColor;
    QColor m_passthroughLabelColor;
    QColor m_bgColor;
    int m_dimBrightThreshold;
};
