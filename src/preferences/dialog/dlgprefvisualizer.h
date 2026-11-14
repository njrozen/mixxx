#pragma once

#include <array>

#include "preferences/dialog/dlgpreferencepage.h"
#include "preferences/usersettings.h"
#include "visualizer/visualizersettings.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QSlider;
class ControlProxy;

/// Preferences page for the projectM visualizer.
class DlgPrefVisualizer : public DlgPreferencePage {
    Q_OBJECT
  public:
    DlgPrefVisualizer(QWidget* pParent, UserSettingsPointer pConfig);

  public slots:
    void slotUpdate() override;
    void slotApply() override;
    void slotResetToDefaults() override;

  private:
    void showSettings(const VisualizerSettings& settings, double reactivity, bool locked, int placement);
    QLineEdit* addFolderRow(class QFormLayout* pForm, const QString& label, const QString& placeholder);
    void updatePresetCount();

    UserSettingsPointer m_pConfig;
    ControlProxy* m_pReactivity;
    ControlProxy* m_pLock;
    ControlProxy* m_pPlacement;

    QComboBox* m_pPlacementBox;
    QCheckBox* m_pAlsoWindow;
    QComboBox* m_pOutputScreen;
    QCheckBox* m_pOutputShowPresetName;
    class QSpinBox* m_pEmbedHeight;
    QSlider* m_pBackgroundBrightness;
    QCheckBox* m_pAutoChange;
    std::array<QComboBox*, kVisualizerKnobCount> m_knobAspects;
    QSlider* m_pLookStrength;
    std::array<QSlider*, kVisualizerPictureAspectCount> m_aspectStrengths{};
    QCheckBox* m_pShowPresetName;

    QCheckBox* m_pOpenOnStartup;
    QLineEdit* m_pPresetPath;
    QLabel* m_pPresetCount;
    QLineEdit* m_pTexturePath;
    QCheckBox* m_pShuffle;
    QCheckBox* m_pLockPreset;
    QDoubleSpinBox* m_pPresetDuration;
    QDoubleSpinBox* m_pSoftCut;
    QCheckBox* m_pHardCut;
    QDoubleSpinBox* m_pHardCutSensitivity;

    QComboBox* m_pSource; // saved with the settings; the manager updates [Visualizer],source
    QComboBox* m_pArtDecks;
    QComboBox* m_pArtStyle;
    QCheckBox* m_pArtCycleStyles; // "lock the style": checked = styles do not step
    QComboBox* m_pArtBands;
    QCheckBox* m_pArtSmoothBlend;
    QComboBox* m_pRenderScale;
    QCheckBox* m_pAutoResolution;
    std::array<QComboBox*, kVisualizerEventCount> m_eventReactions{};
    std::array<QSlider*, albumart::kParamCount> m_artParams{};

    QSlider* m_pReactivitySlider;
    QLabel* m_pReactivityLabel;
    QComboBox* m_pFps;
    QComboBox* m_pQuality;

    QCheckBox* m_pOnTrackLoad;
    QCheckBox* m_pOnVolumeMax;
    QCheckBox* m_pOnEqLow;
    QCheckBox* m_pOnEqMid;
    QCheckBox* m_pOnEqHigh;
    QCheckBox* m_pOnFader;
    QComboBox* m_pFaderScope;
    QDoubleSpinBox* m_pCooldown;

    QCheckBox* m_pOnPlayingDecks;
    std::array<QLineEdit*, 4> m_playingDeckFolders;
};
