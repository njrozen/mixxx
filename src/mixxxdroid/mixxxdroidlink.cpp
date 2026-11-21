#include "mixxxdroid/mixxxdroidlink.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPixmap>
#include <QProcess>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QtDebug>
#include <QtEndian>
#include <algorithm>
#include <cmath>

#include "control/controlproxy.h"
#include "library/coverartcache.h"
#include "library/library.h"
#include "library/trackcollection.h"
#include "library/trackcollectionmanager.h"
#include "mixer/deck.h"
#include "mixer/playermanager.h"
#include "moc_mixxxdroidlink.cpp"
#include "track/beats.h"
#include "track/track.h"
#include "visualizer/visualizeraudiotap.h"
#include "waveform/isynctimeprovider.h"
#include "waveform/visualplayposition.h"
#include "waveform/waveform.h"

namespace {

/// "The next display frame is now": VisualPlayPosition then gives the position being heard at this moment, as
/// Mixxx's own waveforms see it (updated every audio buffer, where "playposition" is only 15 times a second).
class NowSyncTime : public VSyncTimeProvider {
  public:
    std::chrono::microseconds fromTimerToNextSync(const PerformanceTimer& timer) override {
        return std::chrono::microseconds(timer.elapsed().toIntegerMicros());
    }
    std::chrono::microseconds getSyncInterval() const override {
        return std::chrono::microseconds(16667);
    }
};

constexpr int kTickMs = 33;          // state 30 times a second
constexpr int kAdbEveryMs = 4000;    // "adb reverse" while the Thor is not connected
constexpr int kWaveRate = 100;       // waveform points a second, as MixxxDroid's own analysis
constexpr int kAudioRate = 11025;    // the main mix for the Thor's visualizer
constexpr int kDeckCoverSize = 512;
constexpr int kListCoverSize = 96;
constexpr int kMaxFrame = 16 * 1024 * 1024;

const QString kMaster = QStringLiteral("[Master]");

QString eqGroup(const QString& channel) {
    return QStringLiteral("[EqualizerRack1_%1_Effect1]").arg(channel);
}

QString filterGroup(const QString& channel) {
    return QStringLiteral("[QuickEffectRack1_%1]").arg(channel);
}

/// Mixxx's ChromaticKey (1-12 major C..B, 13-24 minor) as MixxxDroid's key (0-11 major, 12-23 minor, -1 none).
int appKey(int chromaticKey) {
    return chromaticKey >= 1 && chromaticKey <= 24 ? chromaticKey - 1 : -1;
}

QString findAdb() {
    QString adb = QStandardPaths::findExecutable(QStringLiteral("adb"));
    if (!adb.isEmpty()) {
        return adb;
    }
    const QString local = qEnvironmentVariable("LOCALAPPDATA");
    const QStringList candidates{local + QStringLiteral("/Android/Sdk/platform-tools/adb.exe"),
            QDir::homePath() + QStringLiteral("/AppData/Local/Android/Sdk/platform-tools/adb.exe")};
    for (const QString& candidate : candidates) {
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }
    return QString();
}

QString jpegBase64(const QPixmap& pixmap, int size) {
    QImage image = pixmap.toImage().scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    image = image.copy((image.width() - size) / 2, (image.height() - size) / 2, size, size);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.convertToFormat(QImage::Format_RGB888).save(&buffer, "JPG", 85);
    return QString::fromLatin1(bytes.toBase64());
}

} // namespace

MixxxDroidLink::MixxxDroidLink(UserSettingsPointer pConfig,
        std::shared_ptr<PlayerManager> pPlayerManager,
        std::shared_ptr<Library> pLibrary)
        : m_pConfig(pConfig),
          m_pPlayerManager(std::move(pPlayerManager)),
          m_pLibrary(std::move(pLibrary)),
          m_pServer(new QTcpServer(this)),
          m_pTick(new QTimer(this)),
          m_pAdbTimer(new QTimer(this)),
          m_adb(findAdb()),
          m_pCoverRequester(new QObject(this)) {
    for (int i = 0; i < 4; ++i) {
        m_decks[i].number = i + 1;
        m_decks[i].group = QStringLiteral("[Channel%1]").arg(i + 1);
        m_decks[i].thor = i >= 2;
    }
    m_clock.start();
    connect(m_pServer, &QTcpServer::newConnection, this, &MixxxDroidLink::onNewConnection);
    // Localhost only: the Thor comes in through adb on the cable, nothing else can reach it.
    if (!m_pServer->listen(QHostAddress::LocalHost, kPort)) {
        qWarning() << "MixxxDroid link: cannot listen on port" << kPort << m_pServer->errorString();
    }
    connect(m_pTick, &QTimer::timeout, this, &MixxxDroidLink::onTick);
    m_pTick->setTimerType(Qt::PreciseTimer);
    connect(m_pAdbTimer, &QTimer::timeout, this, &MixxxDroidLink::onAdbTimer);
    if (!m_adb.isEmpty()) {
        m_pAdbTimer->start(kAdbEveryMs);
        onAdbTimer();
    } else {
        qInfo() << "MixxxDroid link: adb not found; connect the Thor over Wi-Fi debugging or add adb to PATH";
    }
    if (CoverArtCache* pCache = CoverArtCache::instance()) {
        connect(pCache, &CoverArtCache::coverFound, this, &MixxxDroidLink::onCoverFound);
    }

    // Decks 3 and 4: follow what is loaded on them (they may only appear with a 4-deck skin).
    connectDecks();
    if (m_pPlayerManager) {
        connect(m_pPlayerManager.get(), &PlayerManager::numberOfDecksChanged, this, [this](int) { connectDecks(); });
    }
    qInfo() << "MixxxDroid link: listening on localhost:" << kPort << (m_adb.isEmpty() ? QString() : QStringLiteral("with ") + m_adb);
}

MixxxDroidLink::~MixxxDroidLink() {
    VisualizerAudioTap::setLinkActive(false);
}

// ---- Connection ----------------------------------------------------------------------------

void MixxxDroidLink::onAdbTimer() {
    if (m_pClient) {
        return;
    }
    // Maps the Thor's localhost:kPort to ours over the cable. Harmless when no device is connected.
    QProcess::startDetached(m_adb,
            {QStringLiteral("reverse"),
                    QStringLiteral("tcp:%1").arg(kPort),
                    QStringLiteral("tcp:%1").arg(kPort)});
}

void MixxxDroidLink::onNewConnection() {
    while (QTcpSocket* pSocket = m_pServer->nextPendingConnection()) {
        if (m_pClient) {
            m_pClient->disconnect(this);
            m_pClient->deleteLater();
        }
        m_pClient = pSocket;
        m_inBuffer.clear();
        pSocket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        connect(pSocket, &QTcpSocket::readyRead, this, &MixxxDroidLink::onReadyRead);
        connect(pSocket, &QTcpSocket::disconnected, this, [this, pSocket]() {
            if (m_pClient == pSocket) {
                m_pClient = nullptr;
                m_pTick->stop();
                // A stick held as the cable came out must not leave the deck bent.
                for (const auto& deck : m_decks) {
                    if (deck.thor) {
                        set(deck.group, QStringLiteral("wheel"), 0.0);
                    }
                }
                VisualizerAudioTap::setLinkActive(false);
                qInfo() << "MixxxDroid link: the Thor disconnected";
            }
            pSocket->deleteLater();
        });
        qInfo() << "MixxxDroid link: the Thor connected";
        send(QJsonObject{{"t", "hello"}, {"version", 2}, {"decks", QJsonArray{3, 4}}, {"view", QJsonArray{1, 2}}});
        for (const auto& deck : m_decks) {
            sendTrack(deck);
        }
        sendSources();
        VisualizerAudioTap::setLinkActive(true);
        m_pTick->start(kTickMs);
    }
}

void MixxxDroidLink::send(const QJsonObject& message) {
    if (!m_pClient || m_pClient->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    const QByteArray body = QJsonDocument(message).toJson(QJsonDocument::Compact);
    char header[4];
    qToBigEndian<quint32>(static_cast<quint32>(body.size()), header);
    m_pClient->write(header, 4);
    m_pClient->write(body);
}

void MixxxDroidLink::onReadyRead() {
    if (!m_pClient) {
        return;
    }
    m_inBuffer.append(m_pClient->readAll());
    while (m_inBuffer.size() >= 4) {
        const quint32 length = qFromBigEndian<quint32>(m_inBuffer.constData());
        if (length > kMaxFrame) {
            qWarning() << "MixxxDroid link: bad message, closing";
            m_pClient->abort();
            return;
        }
        if (m_inBuffer.size() < static_cast<int>(4 + length)) {
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(m_inBuffer.mid(4, length));
        m_inBuffer.remove(0, 4 + length);
        if (doc.isObject()) {
            handle(doc.object());
        }
    }
}

// ---- Controls ------------------------------------------------------------------------------

ControlProxy* MixxxDroidLink::control(const QString& group, const QString& item) {
    const QString key = group + QChar(',') + item;
    auto it = m_controls.find(key);
    if (it != m_controls.end()) {
        if (it.value()->valid()) {
            return it.value();
        }
        // Not there yet (decks 3 and 4 come with a 4-deck skin): look again.
        delete it.value();
        m_controls.erase(it);
    }
    ControlProxy* pProxy = new ControlProxy(group, item, this, ControlFlag::NoWarnIfMissing);
    m_controls.insert(key, pProxy);
    return pProxy;
}

double MixxxDroidLink::get(const QString& group, const QString& item) {
    ControlProxy* pProxy = control(group, item);
    return pProxy->valid() ? pProxy->get() : 0.0;
}

void MixxxDroidLink::set(const QString& group, const QString& item, double value) {
    ControlProxy* pProxy = control(group, item);
    if (pProxy->valid()) {
        pProxy->set(value);
    }
}

void MixxxDroidLink::push(const QString& group, const QString& item) {
    set(group, item, 1.0);
    set(group, item, 0.0);
}

MixxxDroidLink::DeckLink* MixxxDroidLink::deckFor(const QJsonObject& message) {
    const int number = message.value("deck").toInt();
    for (auto& deck : m_decks) {
        if (deck.number == number && deck.thor) {
            return &deck;
        }
    }
    return nullptr; // only decks 3 and 4 are the Thor's (1 and 2 it only shows)
}

double MixxxDroidLink::heardPosition(const QString& group, double duration) {
    const QSharedPointer<VisualPlayPosition> pVisual = VisualPlayPosition::getVisualPlayPosition(group);
    if (pVisual && pVisual->isValid()) {
        NowSyncTime now;
        const double fraction = pVisual->getAtNextVSync(&now);
        if (fraction >= 0) {
            return fraction * duration;
        }
    }
    return get(group, QStringLiteral("playposition")) * duration;
}

void MixxxDroidLink::handle(const QJsonObject& message) {
    const QString type = message.value("t").toString();
    if (type == QLatin1String("set")) {
        const QString key = message.value("key").toString();
        if (key == QLatin1String("crossfader")) {
            set(kMaster, QStringLiteral("crossfader"), std::clamp(message.value("value").toDouble(), -1.0, 1.0));
        } else if (DeckLink* pDeck = deckFor(message)) {
            handleSet(pDeck, key, message.value("value").toDouble());
        }
    } else if (type == QLatin1String("press")) {
        if (DeckLink* pDeck = deckFor(message)) {
            handlePress(pDeck, message.value("key").toString(), message.value("n").toInt());
        }
    } else if (type == QLatin1String("load")) {
        DeckLink* pDeck = deckFor(message);
        if (!pDeck || !m_pLibrary) {
            return;
        }
        const TrackPointer pTrack = m_pLibrary->trackCollectionManager()->getTrackById(
                TrackId(QVariant(message.value("id").toVariant().toLongLong())));
        if (pTrack) {
            m_pPlayerManager->slotLoadLocationToPlayer(pTrack->getLocation(), pDeck->group, false);
        }
    } else if (type == QLatin1String("sources")) {
        sendSources();
    } else if (type == QLatin1String("library")) {
        sendLibrary(message.value("source").toString());
    } else if (type == QLatin1String("cover")) {
        requestCover(message.value("id").toVariant().toLongLong(), kListCoverSize, 0);
    }
}

void MixxxDroidLink::handleSet(DeckLink* pDeck, const QString& key, double value) {
    const QString& g = pDeck->group;
    if (key == QLatin1String("volume")) {
        set(g, QStringLiteral("volume"), std::clamp(value, 0.0, 1.0));
    } else if (key == QLatin1String("pregain")) {
        set(g, QStringLiteral("pregain"), std::clamp(value, 0.0, 4.0));
    } else if (key == QLatin1String("eq_low")) {
        set(eqGroup(g), QStringLiteral("parameter1"), std::clamp(value, 0.0, 4.0));
    } else if (key == QLatin1String("eq_mid")) {
        set(eqGroup(g), QStringLiteral("parameter2"), std::clamp(value, 0.0, 4.0));
    } else if (key == QLatin1String("eq_high")) {
        set(eqGroup(g), QStringLiteral("parameter3"), std::clamp(value, 0.0, 4.0));
    } else if (key == QLatin1String("filter")) {
        set(filterGroup(g), QStringLiteral("super1"), std::clamp(value, 0.0, 1.0));
    } else if (key == QLatin1String("pfl")) {
        set(g, QStringLiteral("pfl"), value > 0.5 ? 1.0 : 0.0);
    } else if (key == QLatin1String("keylock")) {
        set(g, QStringLiteral("keylock"), value > 0.5 ? 1.0 : 0.0);
    } else if (key == QLatin1String("bpm")) {
        if (value > 0) {
            set(g, QStringLiteral("bpm"), value);
        }
    } else if (key == QLatin1String("wheel")) {
        // Playing: added to the speed (the jog stick's nudge). Stopped: the speed it moves through the song.
        set(g, QStringLiteral("wheel"), std::clamp(value, -8.0, 8.0));
    } else if (key == QLatin1String("position")) {
        // Seconds into the track (tapping the overview, the touch jog wheel while stopped).
        const double duration = get(g, QStringLiteral("duration"));
        if (duration > 0) {
            set(g, QStringLiteral("playposition"), std::clamp(value / duration, 0.0, 1.0));
        }
    } else if (key == QLatin1String("loop_size")) {
        set(g, QStringLiteral("beatloop_size"), value);
        set(g, QStringLiteral("beatjump_size"), value);
    }
}

void MixxxDroidLink::handlePress(DeckLink* pDeck, const QString& key, int n) {
    const QString& g = pDeck->group;
    if (key == QLatin1String("play")) {
        set(g, QStringLiteral("play"), get(g, QStringLiteral("play")) > 0 ? 0.0 : 1.0);
    } else if (key == QLatin1String("cue_down")) {
        set(g, QStringLiteral("cue_default"), 1.0);
    } else if (key == QLatin1String("cue_up")) {
        set(g, QStringLiteral("cue_default"), 0.0);
    } else if (key == QLatin1String("sync")) {
        push(g, QStringLiteral("beatsync"));
    } else if (key == QLatin1String("loop_toggle")) {
        push(g, get(g, QStringLiteral("loop_enabled")) > 0 ? QStringLiteral("reloop_toggle") : QStringLiteral("beatloop_activate"));
    } else if (key == QLatin1String("loop_double")) {
        push(g, QStringLiteral("loop_double"));
    } else if (key == QLatin1String("loop_halve")) {
        push(g, QStringLiteral("loop_halve"));
    } else if (key == QLatin1String("jump_forward")) {
        push(g, QStringLiteral("beatjump_forward"));
    } else if (key == QLatin1String("jump_backward")) {
        push(g, QStringLiteral("beatjump_backward"));
    } else if (key == QLatin1String("hotcue") && n >= 1 && n <= 8) {
        push(g, QStringLiteral("hotcue_%1_activate").arg(n));
    } else if (key == QLatin1String("hotcue_clear") && n >= 1 && n <= 8) {
        push(g, QStringLiteral("hotcue_%1_clear").arg(n));
    } else if (key == QLatin1String("grid_earlier")) {
        push(g, QStringLiteral("beats_translate_earlier"));
    } else if (key == QLatin1String("grid_later")) {
        push(g, QStringLiteral("beats_translate_later"));
    } else if (key == QLatin1String("grid_faster")) {
        push(g, QStringLiteral("beats_adjust_faster"));
    } else if (key == QLatin1String("grid_slower")) {
        push(g, QStringLiteral("beats_adjust_slower"));
    } else if (key == QLatin1String("grid_here")) {
        push(g, QStringLiteral("beats_translate_curpos"));
    } else if (key == QLatin1String("eject")) {
        push(g, QStringLiteral("eject"));
    }
}

// ---- Tracks --------------------------------------------------------------------------------

void MixxxDroidLink::watchTrack(DeckLink& deck, TrackPointer pTrack) {
    disconnect(deck.waveformConnection);
    disconnect(deck.beatsConnection);
    disconnect(deck.keyConnection);
    deck.pTrack = pTrack;
    if (pTrack) {
        // The waveform and the grid often arrive after the load (analysis): send the track again then.
        DeckLink* pDeck = &deck;
        deck.waveformConnection = connect(pTrack.get(), &Track::waveformUpdated, this, [this, pDeck]() { sendTrack(*pDeck); });
        deck.beatsConnection = connect(pTrack.get(), &Track::beatsUpdated, this, [this, pDeck]() { sendTrack(*pDeck); });
        deck.keyConnection = connect(pTrack.get(), &Track::keyChanged, this, [this, pDeck]() { sendTrack(*pDeck); });
    }
    sendTrack(deck);
}

void MixxxDroidLink::sendTrack(const DeckLink& deck) {
    if (!m_pClient) {
        return;
    }
    const TrackPointer& pTrack = deck.pTrack;
    QJsonObject msg{{"t", "track"}, {"deck", deck.number}};
    if (!pTrack) {
        msg.insert("id", -1);
        send(msg);
        return;
    }
    const double duration = pTrack->getDuration();
    msg.insert("id", pTrack->getId().toVariant().toLongLong());
    msg.insert("title", pTrack->getTitle().isEmpty() ? pTrack->getFileInfo().baseName() : pTrack->getTitle());
    msg.insert("artist", pTrack->getArtist());
    msg.insert("album", pTrack->getAlbum());
    msg.insert("location", pTrack->getLocation());
    msg.insert("duration", duration);
    msg.insert("key", appKey(static_cast<int>(pTrack->getKey())));

    // The beat grid: tempo and the first beat (Mixxx's grids are constant in "Electronic music" mode).
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    const double sampleRate = pTrack->getSampleRate().isValid() ? pTrack->getSampleRate().value() : 44100.0;
    if (pBeats) {
        const mixxx::audio::FramePos first = pBeats->findNextBeat(mixxx::audio::kStartFramePos);
        msg.insert("bpm", pTrack->getBpm());
        if (first.isValid()) {
            msg.insert("firstBeat", first.value() / sampleRate);
        }
    }

    // The waveform, 3 bands at kWaveRate points a second (Mixxx's own analysis, both channels together).
    const ConstWaveformPointer pWave = pTrack->getWaveform();
    if (pWave && pWave->getDataSize() > 0 && pWave->getAudioVisualRatio() > 0 && duration > 0) {
        const int points = static_cast<int>(std::ceil(duration * kWaveRate));
        QByteArray low(points, 0), mid(points, 0), high(points, 0);
        // Visual samples a second, per channel.
        const double rate = sampleRate / pWave->getAudioVisualRatio();
        const int size = pWave->getDataSize();
        for (int i = 0; i < size; ++i) {
            // Data is interleaved left / right.
            const int p = static_cast<int>((i / 2) / rate * kWaveRate);
            if (p < 0 || p >= points) {
                continue;
            }
            low[p] = static_cast<char>(std::max<unsigned char>(low[p], pWave->getLow(i)));
            mid[p] = static_cast<char>(std::max<unsigned char>(mid[p], pWave->getMid(i)));
            high[p] = static_cast<char>(std::max<unsigned char>(high[p], pWave->getHigh(i)));
        }
        msg.insert("wave",
                QJsonObject{{"rate", kWaveRate},
                        {"low", QString::fromLatin1(low.toBase64())},
                        {"mid", QString::fromLatin1(mid.toBase64())},
                        {"high", QString::fromLatin1(high.toBase64())}});
    }
    send(msg);
    requestCover(pTrack->getId().toVariant().toLongLong(), kDeckCoverSize, deck.number);
}

// ---- State ---------------------------------------------------------------------------------

void MixxxDroidLink::onTick() {
    sendState();
    sendAudio();
}

void MixxxDroidLink::sendState() {
    QJsonArray decks;
    const qint64 nowMicros = m_clock.elapsed().toIntegerMicros();
    for (auto& deck : m_decks) {
        const QString& g = deck.group;
        if (!deck.thor && get(g, QStringLiteral("track_loaded")) <= 0) {
            // Decks 1 and 2 are only to look at: nothing to send while empty.
            decks.append(QJsonObject{{"deck", deck.number}, {"loaded", false}});
            deck.lastPos = -1;
            continue;
        }
        const double rate = get(g, QStringLiteral("track_samplerate"));
        // Cue, loop and hot cue positions are in samples (two per frame).
        auto seconds = [rate](double samples) { return samples >= 0 && rate > 0 ? samples / 2.0 / rate : -1.0; };
        const double duration = get(g, QStringLiteral("duration"));
        QJsonArray hot;
        for (int h = 1; h <= 8; ++h) {
            const bool set = get(g, QStringLiteral("hotcue_%1_status").arg(h)) > 0;
            hot.append(set ? seconds(get(g, QStringLiteral("hotcue_%1_position").arg(h))) : -1.0);
        }
        // The position heard now, and how fast it moves (track seconds a second): the tempo, the wheel, a
        // controller's jog... measured from the last report, so the Thor's waveform glides without guessing.
        const bool playing = get(g, QStringLiteral("play")) > 0;
        const double wheel = get(g, QStringLiteral("wheel"));
        const double pos = heardPosition(g, duration);
        const double model = playing ? std::max(0.0, get(g, QStringLiteral("rate_ratio"))) + wheel : wheel;
        if (deck.lastPos >= 0 && nowMicros > deck.lastPosMicros) {
            const double measured = (pos - deck.lastPos) / ((nowMicros - deck.lastPosMicros) / 1e6);
            // A jump (seek, loop, hot cue) is not a speed.
            deck.rate = std::abs(measured - model) > 0.5 ? model : deck.rate * 0.5 + measured * 0.5;
        } else {
            deck.rate = model;
        }
        deck.lastPos = pos;
        deck.lastPosMicros = nowMicros;
        decks.append(QJsonObject{
                {"deck", deck.number},
                {"loaded", get(g, QStringLiteral("track_loaded")) > 0},
                {"pos", pos},
                {"rate", deck.rate},
                {"wheel", wheel},
                {"duration", duration},
                {"playing", playing},
                {"bpm", get(g, QStringLiteral("bpm"))},
                {"fileBpm", get(g, QStringLiteral("file_bpm"))},
                {"keylock", get(g, QStringLiteral("keylock")) > 0},
                {"pfl", get(g, QStringLiteral("pfl")) > 0},
                {"volume", get(g, QStringLiteral("volume"))},
                {"pregain", get(g, QStringLiteral("pregain"))},
                {"eqLow", get(eqGroup(g), QStringLiteral("parameter1"))},
                {"eqMid", get(eqGroup(g), QStringLiteral("parameter2"))},
                {"eqHigh", get(eqGroup(g), QStringLiteral("parameter3"))},
                {"filter", get(filterGroup(g), QStringLiteral("super1"))},
                {"vu", get(g, QStringLiteral("vu_meter"))},
                {"loopOn", get(g, QStringLiteral("loop_enabled")) > 0},
                {"loopIn", seconds(get(g, QStringLiteral("loop_start_position")))},
                {"loopOut", seconds(get(g, QStringLiteral("loop_end_position")))},
                {"loopSize", get(g, QStringLiteral("beatloop_size"))},
                {"cue", seconds(get(g, QStringLiteral("cue_point")))},
                {"key", appKey(static_cast<int>(get(g, QStringLiteral("key"))))},
                {"sync", get(g, QStringLiteral("sync_enabled")) > 0},
                {"hot", hot},
        });
    }
    send(QJsonObject{{"t", "state"}, {"decks", decks}, {"crossfader", get(kMaster, QStringLiteral("crossfader"))}});
}

void MixxxDroidLink::sendAudio() {
    // The main mix, mono at about 11 kHz, for the visualizer behind the Thor's waveforms.
    const double sampleRate = std::max(8000.0, get(QStringLiteral("[App]"), QStringLiteral("samplerate")));
    const int factor = std::max(1, static_cast<int>(std::lround(sampleRate / kAudioRate)));
    CSAMPLE buffer[4096];
    QByteArray pcm;
    int n;
    while ((n = VisualizerAudioTap::readLink(buffer, 4096)) > 0) {
        for (int i = 0; i + 1 < n; i += 2) {
            m_audioAcc += (buffer[i] + buffer[i + 1]) * 0.5f;
            if (++m_audioAccN == factor) {
                const float v = std::clamp(m_audioAcc / factor, -1.0f, 1.0f);
                const qint16 s = static_cast<qint16>(v * 32767.0f);
                pcm.append(reinterpret_cast<const char*>(&s), 2); // little-endian on x86
                m_audioAcc = 0;
                m_audioAccN = 0;
            }
        }
    }
    if (!pcm.isEmpty()) {
        send(QJsonObject{{"t", "audio"}, {"rate", sampleRate / factor}, {"pcm", QString::fromLatin1(pcm.toBase64())}});
    }
}

// ---- Library -------------------------------------------------------------------------------

void MixxxDroidLink::sendSources() {
    if (!m_pLibrary) {
        return;
    }
    QSqlDatabase db = m_pLibrary->trackCollectionManager()->internalCollection()->database();
    QJsonArray crates, playlists;
    QSqlQuery q(db);
    if (q.exec(QStringLiteral("SELECT id, name FROM crates ORDER BY name COLLATE NOCASE"))) {
        while (q.next()) {
            crates.append(QJsonArray{q.value(0).toLongLong(), q.value(1).toString()});
        }
    }
    // hidden = 0: the playlists you made (not the history or Auto DJ).
    if (q.exec(QStringLiteral("SELECT id, name FROM Playlists WHERE hidden = 0 ORDER BY name COLLATE NOCASE"))) {
        while (q.next()) {
            playlists.append(QJsonArray{q.value(0).toLongLong(), q.value(1).toString()});
        }
    }
    send(QJsonObject{{"t", "sources"}, {"crates", crates}, {"playlists", playlists}});
}

void MixxxDroidLink::sendLibrary(const QString& source) {
    if (!m_pLibrary) {
        return;
    }
    QSqlDatabase db = m_pLibrary->trackCollectionManager()->internalCollection()->database();
    QSqlQuery q(db);
    const QString columns = QStringLiteral(
            "SELECT l.id, l.title, l.artist, l.album, l.bpm, l.key_id, l.duration, l.year, l.genre, tl.location "
            "FROM library l JOIN track_locations tl ON tl.id = l.location ");
    const QString alive = QStringLiteral("l.mixxx_deleted = 0 AND tl.fs_deleted = 0");
    if (source.startsWith(QLatin1String("crate:"))) {
        q.prepare(columns + QStringLiteral("JOIN crate_tracks c ON c.track_id = l.id WHERE c.crate_id = :id AND ") + alive);
        q.bindValue(":id", source.mid(6).toLongLong());
    } else if (source.startsWith(QLatin1String("playlist:"))) {
        q.prepare(columns + QStringLiteral("JOIN PlaylistTracks p ON p.track_id = l.id WHERE p.playlist_id = :id AND ") +
                alive + QStringLiteral(" ORDER BY p.position"));
        q.bindValue(":id", source.mid(9).toLongLong());
    } else {
        q.prepare(columns + QStringLiteral("WHERE ") + alive);
    }
    QJsonArray tracks;
    if (q.exec()) {
        while (q.next()) {
            QString title = q.value(1).toString();
            if (title.isEmpty()) {
                title = QFileInfo(q.value(9).toString()).completeBaseName();
            }
            tracks.append(QJsonArray{q.value(0).toLongLong(),
                    title,
                    q.value(2).toString(),
                    q.value(3).toString(),
                    q.value(4).toDouble(),
                    appKey(q.value(5).toInt()),
                    q.value(6).toDouble(),
                    q.value(7).toString().left(4).toInt(),
                    q.value(8).toString()});
        }
    } else {
        qWarning() << "MixxxDroid link: library query failed" << q.lastError();
    }
    send(QJsonObject{{"t", "library"}, {"source", source}, {"tracks", tracks}});
}

void MixxxDroidLink::requestCover(qint64 trackId, int size, int deck) {
    if (!m_pLibrary || !CoverArtCache::instance() || trackId < 0) {
        return;
    }
    const TrackPointer pTrack = m_pLibrary->trackCollectionManager()->getTrackById(TrackId(QVariant(trackId)));
    if (!pTrack) {
        return;
    }
    m_coverRequests.insert(pTrack->getLocation(), CoverRequest{trackId, deck, size});
    CoverArtCache::requestUncachedCover(m_pCoverRequester, pTrack, size);
}

void MixxxDroidLink::onCoverFound(const QObject* pRequester, const CoverInfo& coverInfo, const QPixmap& pixmap) {
    if (pRequester != m_pCoverRequester) {
        return;
    }
    const auto it = m_coverRequests.find(coverInfo.trackLocation);
    if (it == m_coverRequests.end()) {
        return;
    }
    const CoverRequest request = it.value();
    m_coverRequests.erase(it);
    QJsonObject msg{{"t", "cover"}, {"id", request.id}, {"deck", request.deck}};
    if (!pixmap.isNull()) {
        msg.insert("jpg", jpegBase64(pixmap, request.size));
    }
    send(msg);
}

void MixxxDroidLink::connectDecks() {
    if (!m_pPlayerManager) {
        return;
    }
    for (auto& deck : m_decks) {
        if (deck.connected || deck.number > m_pPlayerManager->numberOfDecks()) {
            continue;
        }
        Deck* pDeck = m_pPlayerManager->getDeck(deck.number - 1);
        if (!pDeck) {
            continue;
        }
        deck.connected = true;
        DeckLink* pLink = &deck;
        connect(pDeck, &BaseTrackPlayer::newTrackLoaded, this, [this, pLink](TrackPointer pTrack) {
            watchTrack(*pLink, pTrack);
        });
        connect(pDeck, &BaseTrackPlayer::playerEmpty, this, [this, pLink]() {
            watchTrack(*pLink, TrackPointer());
        });
        watchTrack(deck, pDeck->getLoadedTrack());
    }
}
