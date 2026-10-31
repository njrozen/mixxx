#include "mixer/deck.h"

#include "control/controlobject.h"
#include "moc_deck.cpp"

Deck::Deck(PlayerManager* pParent,
        UserSettingsPointer pConfig,
        EngineMixer* pMixingEngine,
        EffectsManager* pEffectsManager,
        EngineChannel::ChannelOrientation defaultOrientation,
        const ChannelHandleAndGroup& handleGroup)
        : BaseTrackPlayerImpl(pParent,
                  pConfig,
                  pMixingEngine,
                  pEffectsManager,
                  defaultOrientation,
                  handleGroup,
                  /*defaultMainMix*/ true,
                  /*defaultHeadphones*/ false,
                  /*primaryDeck*/ true),
          m_pPadMode(std::make_unique<ControlObject>(ConfigKey(getGroup(), QStringLiteral("pad_mode")))),
          m_pMoveMode(std::make_unique<ControlObject>(ConfigKey(getGroup(), QStringLiteral("move_mode")))),
          m_pPadPage(std::make_unique<ControlObject>(ConfigKey(getGroup(), QStringLiteral("pad_page")))) {
}

Deck::~Deck() = default;
