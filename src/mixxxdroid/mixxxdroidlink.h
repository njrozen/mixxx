#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <array>
#include <memory>

#include "preferences/usersettings.h"
#include "track/track_decl.h"

class ControlProxy;
class CoverInfo;
class Library;
class PlayerManager;
class QPixmap;
class QTcpServer;
class QTcpSocket;
class QTimer;

/// The MixxxDroid link: an AYN Thor running MixxxDroid, on the USB cable, becomes the screen and controls of
/// Mixxx's decks 3 and 4 (which Mixxx plays, with decks 1 and 2, so the DDJ-T1 and everything else work as usual).
///
/// Mixxx listens on localhost; adb ("adb reverse", run here every few seconds while the Thor is not connected)
/// carries the Thor's connection over the cable. Messages both ways are JSON, each after a 4-byte big-endian length.
///
/// To the Thor: the decks' state 30 times a second (position, tempo, loops, hot cues, mixer...), each loaded
/// track (title, beat grid, key, a 3-band waveform at 100 points a second, the cover), the library (all tracks,
/// crates, playlists, covers on request) and the main mix at 11 kHz for its visualizer.
/// From the Thor: knobs and buttons of decks 3 and 4 (only those, and the crossfader), and tracks to load on them.
class MixxxDroidLink : public QObject {
    Q_OBJECT
  public:
    static constexpr quint16 kPort = 50547;

    MixxxDroidLink(UserSettingsPointer pConfig,
            std::shared_ptr<PlayerManager> pPlayerManager,
            std::shared_ptr<Library> pLibrary);
    ~MixxxDroidLink() override;

  private slots:
    void onNewConnection();
    void onReadyRead();
    void onTick();
    void onAdbTimer();
    void onCoverFound(const QObject* pRequester, const CoverInfo& coverInfo, const QPixmap& pixmap);

  private:
    struct DeckLink {
        int number = 0;  // 3 or 4
        QString group;   // [Channel3]
        bool connected = false;
        TrackPointer pTrack;
        QMetaObject::Connection waveformConnection, beatsConnection, keyConnection;
    };

    void send(const QJsonObject& message);
    void handle(const QJsonObject& message);
    void handleSet(DeckLink* pDeck, const QString& key, double value);
    void handlePress(DeckLink* pDeck, const QString& key, int n);
    void connectDecks();
    void watchTrack(DeckLink& deck, TrackPointer pTrack);
    void sendTrack(const DeckLink& deck);
    void sendState();
    void sendAudio();
    void sendSources();
    void sendLibrary(const QString& source);
    void requestCover(qint64 trackId, int size, int deck);
    DeckLink* deckFor(const QJsonObject& message);

    ControlProxy* control(const QString& group, const QString& item);
    double get(const QString& group, const QString& item);
    void set(const QString& group, const QString& item, double value);
    void push(const QString& group, const QString& item);

    UserSettingsPointer m_pConfig;
    std::shared_ptr<PlayerManager> m_pPlayerManager;
    std::shared_ptr<Library> m_pLibrary;
    QTcpServer* m_pServer;
    QPointer<QTcpSocket> m_pClient;
    QByteArray m_inBuffer;
    QTimer* m_pTick;
    QTimer* m_pAdbTimer;
    QString m_adb;
    QHash<QString, ControlProxy*> m_controls;
    std::array<DeckLink, 2> m_decks;
    // Covers being fetched: track location -> (track id, deck number or 0, size).
    QObject* m_pCoverRequester;
    struct CoverRequest {
        qint64 id;
        int deck;
        int size;
    };
    QHash<QString, CoverRequest> m_coverRequests;
    // The main mix for the Thor's visualizer, made mono and about 11 kHz.
    float m_audioAcc = 0;
    int m_audioAccN = 0;
};
