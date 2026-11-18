#include "library/related/relatedtablemodel.h"

#include <QSqlQuery>
#include <algorithm>
#include <vector>

#include "library/dao/settingsdao.h"
#include "library/dao/trackschema.h"
#include "library/queryutil.h"
#include "proto/headers.pb.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "moc_relatedtablemodel.cpp"

namespace {

const QString kModelName = QStringLiteral("related:");
const QString kMatchTable = QStringLiteral("related_matches");
const QString kViewName = QStringLiteral("related_tracks");
const QString kHeaderStateSetting = QStringLiteral("header_state_pb");
const QString kLibraryHeaderState = QStringLiteral("mixxx.db.model.library.header_state_pb");
constexpr int kMatchColumnWidth = 60;

constexpr double kMinimumMatch = 0.4; // below this a track is not worth suggesting
constexpr int kMaximumTracks = 300;

} // namespace

RelatedTableModel::RelatedTableModel(QObject* parent,
        TrackCollectionManager* pTrackCollectionManager)
        : TrackSetTableModel(parent, pTrackCollectionManager, "mixxx.db.model.related") {
    createTables();
}

void RelatedTableModel::createTables() {
    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral("CREATE TEMPORARY TABLE IF NOT EXISTS %1 "
                                   "(track_id INTEGER PRIMARY KEY, score INTEGER)")
                    .arg(kMatchTable))) {
        LOG_FAILED_QUERY(query);
    }
    // The match goes into the position column, so the track view shows and sorts it.
    QStringList columns;
    columns << kMatchTable + QStringLiteral(".track_id AS ") + LIBRARYTABLE_ID
            << kMatchTable + QStringLiteral(".score AS ") + PLAYLISTTRACKSTABLE_POSITION
            << QStringLiteral("'' AS ") + LIBRARYTABLE_PREVIEW
            // For sorting the cover art column, as in the playlists.
            << LIBRARYTABLE_COVERART_DIGEST + QStringLiteral(" AS ") + LIBRARYTABLE_COVERART;
    if (!query.exec(QStringLiteral("CREATE TEMPORARY VIEW IF NOT EXISTS %1 AS SELECT %2 FROM %3 "
                                   "INNER JOIN library ON library.id = %3.track_id")
                    .arg(kViewName, columns.join(QStringLiteral(",")), kMatchTable))) {
        LOG_FAILED_QUERY(query);
    }
    columns = {LIBRARYTABLE_ID,
            PLAYLISTTRACKSTABLE_POSITION,
            LIBRARYTABLE_PREVIEW,
            LIBRARYTABLE_COVERART};
    setTable(kViewName,
            LIBRARYTABLE_ID,
            columns,
            m_pTrackCollectionManager->internalCollection()->getTrackSource());
    setHeaderData(fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION),
            Qt::Horizontal,
            tr("Match %"));
    setDefaultSort(fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION),
            Qt::DescendingOrder);
    setSort(defaultSortColumn(), defaultSortOrder());
    seedHeaderState();
}

void RelatedTableModel::initSortColumnMapping() {
    BaseSqlTableModel::initSortColumnMapping();
    // The match column sorts too (it is the playlist position column underneath).
    const int matchColumn = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    m_columnIndexBySortColumnId[static_cast<int>(TrackModel::SortColumnId::Position)] = matchColumn;
    m_sortColumnIdByColumnIndex.insert(matchColumn, TrackModel::SortColumnId::Position);
}

void RelatedTableModel::seedHeaderState() {
    // The first time, take over the column layout of the main library (order,
    // widths, hidden columns), with the match column in front and sorted by it,
    // best first.
    if (!getModelSetting(kHeaderStateSetting).isNull()) {
        return;
    }
    QHash<QString, int> logicalIndexByName;
    for (int section = 0; section < columnCount(); ++section) {
        const QString name =
                headerData(section, Qt::Horizontal, TrackModel::kHeaderNameRole).toString();
        if (!name.isEmpty()) {
            logicalIndexByName.insert(name, section);
        }
    }
    const int matchColumn = fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION);
    const QString matchName =
            headerData(matchColumn, Qt::Horizontal, TrackModel::kHeaderNameRole).toString();

    mixxx::library::HeaderViewState libraryState;
    const QByteArray stored = QByteArray::fromBase64(
            SettingsDAO(m_database).getValue(kLibraryHeaderState).toLatin1());
    if (stored.isEmpty() || !libraryState.ParseFromArray(stored.constData(), stored.size())) {
        return; // no layout to take over: the default one it is
    }
    mixxx::library::HeaderViewState state;
    auto* pMatch = state.add_header_state();
    pMatch->set_column_name(matchName.toStdString());
    pMatch->set_logical_index(matchColumn);
    pMatch->set_hidden(false);
    pMatch->set_size(kMatchColumnWidth);
    for (const auto& header : libraryState.header_state()) {
        const auto it = logicalIndexByName.constFind(QString::fromStdString(header.column_name()));
        // Columns this list does not have would land on the wrong ones.
        if (it == logicalIndexByName.constEnd() || it.value() == matchColumn) {
            continue;
        }
        auto* pHeader = state.add_header_state();
        *pHeader = header;
        pHeader->set_logical_index(it.value());
    }
    for (int i = 0; i < state.header_state_size(); ++i) {
        state.mutable_header_state(i)->set_visual_index(i);
    }
    state.set_sort_indicator_shown(true);
    state.set_sort_indicator_section(matchColumn);
    state.set_sort_order(static_cast<int>(Qt::DescendingOrder));
    QByteArray array(static_cast<int>(state.ByteSizeLong()), '\0');
    state.SerializeToArray(array.data(), array.size());
    setModelSetting(kHeaderStateSetting, QString(array.toBase64()));
}

bool RelatedTableModel::update(const QList<RelatedTrackScore::Source>& sources,
        const QList<TrackId>& exclude) {
    struct Match {
        int trackId;
        double score;
    };
    std::vector<Match> matches;
    if (!sources.isEmpty()) {
        QSqlQuery query(m_database);
        query.setForwardOnly(true);
        if (!query.exec(QStringLiteral(
                    "SELECT library.id, library.bpm, library.key_id FROM library "
                    "INNER JOIN track_locations ON library.location = track_locations.id "
                    "WHERE library.mixxx_deleted = 0 AND track_locations.fs_deleted = 0"))) {
            LOG_FAILED_QUERY(query);
        }
        while (query.next()) {
            const TrackId trackId(query.value(0));
            if (exclude.contains(trackId)) {
                continue;
            }
            const double score = RelatedTrackScore::match(sources,
                    query.value(1).toDouble(),
                    static_cast<mixxx::track::io::key::ChromaticKey>(query.value(2).toInt()));
            if (score >= kMinimumMatch) {
                matches.push_back({query.value(0).toInt(), score});
            }
        }
        std::sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) {
            return a.score > b.score;
        });
        if (matches.size() > kMaximumTracks) {
            matches.resize(kMaximumTracks);
        }
    }

    QList<TrackId> trackIds;
    for (const Match& match : matches) {
        trackIds.append(TrackId(QVariant(match.trackId)));
    }
    if (trackIds == m_trackIds) {
        return false;
    }
    m_trackIds = trackIds;

    ScopedTransaction transaction(m_database);
    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral("DELETE FROM %1").arg(kMatchTable))) {
        LOG_FAILED_QUERY(query);
    }
    query.prepare(QStringLiteral("INSERT INTO %1 (track_id, score) VALUES (:id, :score)")
                    .arg(kMatchTable));
    for (const Match& match : matches) {
        query.bindValue(QStringLiteral(":id"), match.trackId);
        query.bindValue(QStringLiteral(":score"), qRound(match.score * 100.0));
        if (!query.exec()) {
            LOG_FAILED_QUERY(query);
        }
    }
    transaction.commit();
    select();
    return true;
}

bool RelatedTableModel::isColumnInternal(int column) {
    return column == fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_TRACKID) ||
            TrackSetTableModel::isColumnInternal(column);
}

bool RelatedTableModel::isColumnHiddenByDefault(int column) {
    if (column == fieldIndex(ColumnCache::COLUMN_PLAYLISTTRACKSTABLE_POSITION)) {
        return false;
    }
    return BaseSqlTableModel::isColumnHiddenByDefault(column);
}

TrackModel::Capabilities RelatedTableModel::getCapabilities() const {
    return Capability::AddToTrackSet |
            Capability::AddToAutoDJ |
            Capability::EditMetadata |
            Capability::LoadToDeck |
            Capability::LoadToSampler |
            Capability::LoadToPreviewDeck |
            Capability::ResetPlayed |
            Capability::Hide |
            Capability::Analyze |
            Capability::Properties |
            Capability::Sorting;
}

QString RelatedTableModel::modelKey(bool noSearch) const {
    if (noSearch) {
        return kModelName + m_tableName;
    }
    return kModelName + m_tableName + QStringLiteral("#") + currentSearch();
}
