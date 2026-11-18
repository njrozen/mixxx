#pragma once

#include <QList>

#include "library/related/relatedtrackscore.h"
#include "library/trackset/tracksettablemodel.h"
#include "track/trackid.h"

/// The tracks that mix best with the given decks, best first. The "Match %"
/// column (the playlist position column underneath) is how well each fits.
class RelatedTableModel final : public TrackSetTableModel {
    Q_OBJECT

  public:
    RelatedTableModel(QObject* parent, TrackCollectionManager* pTrackCollectionManager);
    ~RelatedTableModel() final = default;

    /// Scores the library against these decks, leaving out `exclude` (the
    /// tracks on the decks). Returns whether the list changed.
    bool update(const QList<RelatedTrackScore::Source>& sources, const QList<TrackId>& exclude);

    bool isColumnInternal(int column) final;
    bool isColumnHiddenByDefault(int column) final;
    Capabilities getCapabilities() const final;
    QString modelKey(bool noSearch) const override;

  private:
    void initSortColumnMapping() override;
    void createTables();
    void seedHeaderState();

    QList<TrackId> m_trackIds; // in the list now, best first
};
