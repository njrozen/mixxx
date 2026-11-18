#pragma once

#include <QList>
#include <QPointer>
#include <QTimer>
#include <memory>

#include "library/libraryfeature.h"
#include "library/related/relatedtrackscore.h"
#include "util/parented_ptr.h"

class ControlProxy;
class PlayerManager;
class RelatedTableModel;
class TreeItemModel;

/// "Related Tracks" in the library sidebar: tracks that would mix well with
/// what is playing, by tempo and key, best first.
///
/// Its own item and "All playing decks" use every playing deck together (or
/// every loaded deck while nothing plays); "Deck 1" ... use one deck. The list
/// follows the decks while it is open: a track loaded, played or stopped, the
/// key changed or the tempo moved by more than 1 %.
class RelatedTracksFeature final : public LibraryFeature {
    Q_OBJECT

  public:
    RelatedTracksFeature(Library* pLibrary,
            UserSettingsPointer pConfig,
            PlayerManager* pPlayerManager);
    ~RelatedTracksFeature() override;

    QVariant title() override;
    TreeItemModel* sidebarModel() const override;
    bool hasTrackTable() override {
        return true;
    }

  public slots:
    void activate() override;
    void activateChild(const QModelIndex& index) override;

  private slots:
    void slotNumberOfDecksChanged(int decks);
    void slotDeckChanged();
    void slotTempoChanged();
    void refresh();

  private:
    static constexpr int kAllDecks = -1;

    struct DeckWatch {
        QString group;
        std::unique_ptr<ControlProxy> pPlay;
        std::unique_ptr<ControlProxy> pBpm;
        std::unique_ptr<ControlProxy> pKey;
    };

    void show(int deck);
    void rebuildSidebar();
    void watchDeck(int deckIndex);

    PlayerManager* const m_pPlayerManager;
    parented_ptr<TreeItemModel> m_pSidebarModel;
    RelatedTableModel* m_pModel;
    std::vector<std::unique_ptr<DeckWatch>> m_decks;
    QTimer m_refreshTimer;
    int m_selectedDeck; // kAllDecks or a deck index
    QList<RelatedTrackScore::Source> m_lastSources;
};
