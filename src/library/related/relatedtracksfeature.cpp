#include "library/related/relatedtracksfeature.h"

#include <cmath>

#include "control/controlproxy.h"
#include "library/library.h"
#include "library/related/relatedtablemodel.h"
#include "library/treeitem.h"
#include "library/treeitemmodel.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playermanager.h"
#include "moc_relatedtracksfeature.cpp"
#include "track/keyutils.h"
#include "track/track.h"

namespace {

constexpr int kRefreshDelayMs = 600;       // let a burst of deck changes settle first
constexpr double kTempoChangeToRefresh = 0.01; // 1 %

} // namespace

RelatedTracksFeature::RelatedTracksFeature(Library* pLibrary,
        UserSettingsPointer pConfig,
        PlayerManager* pPlayerManager)
        : LibraryFeature(pLibrary, pConfig, QStringLiteral("related")),
          m_pPlayerManager(pPlayerManager),
          m_pSidebarModel(make_parented<TreeItemModel>(this)),
          m_pModel(new RelatedTableModel(this, pLibrary->trackCollectionManager())),
          m_selectedDeck(kAllDecks) {
    m_refreshTimer.setSingleShot(true);
    m_refreshTimer.setInterval(kRefreshDelayMs);
    connect(&m_refreshTimer, &QTimer::timeout, this, &RelatedTracksFeature::refresh);
    if (m_pPlayerManager) {
        connect(m_pPlayerManager,
                &PlayerManager::numberOfDecksChanged,
                this,
                &RelatedTracksFeature::slotNumberOfDecksChanged);
        slotNumberOfDecksChanged(m_pPlayerManager->numberOfDecks());
    } else {
        rebuildSidebar();
    }
}

RelatedTracksFeature::~RelatedTracksFeature() = default;

QVariant RelatedTracksFeature::title() {
    return tr("Related Tracks");
}

TreeItemModel* RelatedTracksFeature::sidebarModel() const {
    return m_pSidebarModel;
}

void RelatedTracksFeature::rebuildSidebar() {
    std::unique_ptr<TreeItem> pRoot = TreeItem::newRoot(this);
    pRoot->appendChild(tr("All playing decks"), kAllDecks);
    for (int deck = 0; deck < static_cast<int>(m_decks.size()); ++deck) {
        pRoot->appendChild(tr("Deck %1").arg(deck + 1), deck);
    }
    m_pSidebarModel->setRootItem(std::move(pRoot));
}

void RelatedTracksFeature::slotNumberOfDecksChanged(int decks) {
    for (int deck = static_cast<int>(m_decks.size()); deck < decks; ++deck) {
        watchDeck(deck);
    }
    rebuildSidebar();
}

void RelatedTracksFeature::watchDeck(int deckIndex) {
    auto pWatch = std::make_unique<DeckWatch>();
    pWatch->group = PlayerManager::groupForDeck(deckIndex);
    pWatch->pPlay = std::make_unique<ControlProxy>(pWatch->group, QStringLiteral("play"), this);
    pWatch->pBpm = std::make_unique<ControlProxy>(pWatch->group, QStringLiteral("bpm"), this);
    pWatch->pKey = std::make_unique<ControlProxy>(pWatch->group, QStringLiteral("key"), this);
    pWatch->pPlay->connectValueChanged(this, &RelatedTracksFeature::slotDeckChanged);
    pWatch->pKey->connectValueChanged(this, &RelatedTracksFeature::slotDeckChanged);
    pWatch->pBpm->connectValueChanged(this, &RelatedTracksFeature::slotTempoChanged);
    if (BaseTrackPlayer* pPlayer = m_pPlayerManager->getPlayer(pWatch->group)) {
        connect(pPlayer,
                &BaseTrackPlayer::newTrackLoaded,
                this,
                &RelatedTracksFeature::slotDeckChanged);
        connect(pPlayer, &BaseTrackPlayer::playerEmpty, this, &RelatedTracksFeature::slotDeckChanged);
    }
    m_decks.push_back(std::move(pWatch));
}

void RelatedTracksFeature::slotDeckChanged() {
    m_refreshTimer.start();
}

void RelatedTracksFeature::slotTempoChanged() {
    // The tempo moves all the time with the pitch fader: only a real change counts.
    for (const auto& pDeck : m_decks) {
        const double bpm = pDeck->pBpm->get();
        bool known = false;
        for (const RelatedTrackScore::Source& source : std::as_const(m_lastSources)) {
            if (source.bpm > 0.0 && std::abs(bpm - source.bpm) / source.bpm < kTempoChangeToRefresh) {
                known = true;
                break;
            }
        }
        if (!known && bpm > 0.0 && m_pPlayerManager->getPlayer(pDeck->group) &&
                m_pPlayerManager->getPlayer(pDeck->group)->getLoadedTrack()) {
            m_refreshTimer.start();
            return;
        }
    }
}

void RelatedTracksFeature::refresh() {
    QList<RelatedTrackScore::Source> sources;
    QList<TrackId> onDecks;
    QList<int> loaded;
    QList<int> playing;
    for (int deck = 0; deck < static_cast<int>(m_decks.size()); ++deck) {
        const BaseTrackPlayer* pPlayer = m_pPlayerManager->getPlayer(m_decks[deck]->group);
        const TrackPointer pTrack = pPlayer ? pPlayer->getLoadedTrack() : TrackPointer();
        if (!pTrack) {
            continue;
        }
        onDecks.append(pTrack->getId());
        loaded.append(deck);
        if (m_decks[deck]->pPlay->toBool()) {
            playing.append(deck);
        }
    }
    QList<int> chosen;
    if (m_selectedDeck == kAllDecks) {
        // Every playing deck; while nothing plays, every loaded one.
        chosen = playing.isEmpty() ? loaded : playing;
    } else if (loaded.contains(m_selectedDeck)) {
        chosen = {m_selectedDeck};
    }
    for (int deck : std::as_const(chosen)) {
        RelatedTrackScore::Source source;
        source.bpm = m_decks[deck]->pBpm->get();
        source.key = KeyUtils::keyFromNumericValue(m_decks[deck]->pKey->get());
        sources.append(source);
    }
    m_lastSources = sources;
    m_pModel->update(sources, onDecks);
}

void RelatedTracksFeature::show(int deck) {
    m_selectedDeck = deck;
    m_refreshTimer.stop();
    refresh();
    emit saveModelState();
    emit showTrackModel(m_pModel);
    emit enableCoverArtDisplay(true);
}

void RelatedTracksFeature::activate() {
    show(kAllDecks);
}

void RelatedTracksFeature::activateChild(const QModelIndex& index) {
    const TreeItem* pItem = static_cast<TreeItem*>(index.internalPointer());
    show(pItem ? pItem->getData().toInt() : kAllDecks);
}
