#pragma once

#include <QObject>
#include <memory>

#include "mixer/basetrackplayer.h"

class ControlObject;

class Deck : public BaseTrackPlayerImpl {
    Q_OBJECT
  public:
    Deck(PlayerManager* pParent,
            UserSettingsPointer pConfig,
            EngineMixer* pMixingEngine,
            EffectsManager* pEffectsManager,
            EngineChannel::ChannelOrientation defaultOrientation,
            const ChannelHandleAndGroup& handleGroup);
    ~Deck() override;

  private:
    // Custom build: state that a controller's MIDI and HID mappings share (they
    // run as separate scripts), e.g. the DDJ-T1's pads and their lights.
    //   pad_mode   0 = hot cues, 1 = move panel
    //   move_mode  0 = beat jump, 1 = loop, 2 = loop in, 3 = loop out
    std::unique_ptr<ControlObject> m_pPadMode;
    std::unique_ptr<ControlObject> m_pMoveMode;
};
