#include "GoogleCast.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDataStream>
#include <QDebug>

// castv2 namespaces
static const char *NS_AUTH       = "urn:x-cast:com.google.cast.tp.deviceauth";
static const char *NS_HEARTBEAT  = "urn:x-cast:com.google.cast.tp.heartbeat";
static const char *NS_CONNECTION = "urn:x-cast:com.google.cast.tp.connection";
static const char *NS_RECEIVER   = "urn:x-cast:com.google.cast.receiver";
static const char *NS_MEDIA      = "urn:x-cast:com.google.cast.media";
static const char *APP_ID        = "CC1AD845";  // Default Media Receiver

// ---- Minimal protobuf encoder ----

QByteArray GoogleCast::encodeVarint(quint64 v)
{
    QByteArray out;
    while (v > 127) {
        out.append(char((v & 0x7F) | 0x80));
        v >>= 7;
    }
    out.append(char(v & 0x7F));
    return out;
}

QByteArray GoogleCast::encodeLenField(int field, const QByteArray &data)
{
    QByteArray out;
    out += encodeVarint((quint64(field) << 3) | 2); // wire type 2 = length-delimited
    out += encodeVarint(data.size());
    out += data;
    return out;
}

QByteArray GoogleCast::encodeVarField(int field, quint64 val)
{
    QByteArray out;
    out += encodeVarint((quint64(field) << 3) | 0); // wire type 0 = varint
    out += encodeVarint(val);
    return out;
}

// CastMessage protobuf:
//  field 1: protocol_version (varint, 0 = CASTV2_1_0)
//  field 2: source_id (string)
//  field 3: destination_id (string)
//  field 4: namespace (string)
//  field 5: payload_type (varint, 0 = STRING)
//  field 6: payload_utf8 (string)
QByteArray GoogleCast::buildCastMessage(const QString &sourceId, const QString &destId,
                                          const QString &ns, const QString &payload)
{
    QByteArray msg;
    msg += encodeVarField(1, 0);                                     // protocol_version
    msg += encodeLenField(2, sourceId.toUtf8());                     // source_id
    msg += encodeLenField(3, destId.toUtf8());                       // destination_id
    msg += encodeLenField(4, ns.toUtf8());                           // namespace
    msg += encodeVarField(5, 0);                                     // payload_type = STRING
    msg += encodeLenField(6, payload.toUtf8());                      // payload_utf8
    return msg;
}

void GoogleCast::sendMessage(const QByteArray &msg)
{
    if (!m_socket || !m_socket->isEncrypted()) return;
    // castv2 framing: big-endian uint32 length prefix
    QByteArray frame;
    QDataStream ds(&frame, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::BigEndian);
    ds << quint32(msg.size());
    frame += msg;
    m_socket->write(frame);
}

void GoogleCast::sendJson(const QString &sourceId, const QString &destId,
                           const QString &ns, const QString &json)
{
    sendMessage(buildCastMessage(sourceId, destId, ns, json));
}

// ---- Constructor / Destructor ----

GoogleCast::GoogleCast(QObject *parent) : QObject(parent)
{
    connect(&m_heartbeat, &QTimer::timeout, this, &GoogleCast::onSendHeartbeat);
}

GoogleCast::~GoogleCast()
{
    stop();
}

// ---- Public API ----

void GoogleCast::cast(const QString &ip, const QString &streamUrl)
{
    if (m_state != Idle) stop();
    m_ip        = ip;
    m_streamUrl = streamUrl;
    m_requestId = 1;
    m_state     = Connecting;

    m_socket = new QSslSocket(this);
    m_socket->setPeerVerifyMode(QSslSocket::VerifyNone); // self-signed cert on Chromecast
    connect(m_socket, &QSslSocket::encrypted,   this, &GoogleCast::onConnected);
    connect(m_socket, &QSslSocket::readyRead,   this, &GoogleCast::onReadyRead);
    connect(m_socket, QOverload<QAbstractSocket::SocketError>::of(&QSslSocket::errorOccurred),
            this, &GoogleCast::onSocketError);

    m_socket->connectToHostEncrypted(ip, 8009);
}

void GoogleCast::stop()
{
    m_heartbeat.stop();
    m_state = Idle;
    if (m_socket) {
        m_socket->disconnectFromHost();
        m_socket->deleteLater();
        m_socket = nullptr;
    }
}

// ---- Slots ----

void GoogleCast::onConnected()
{
    qDebug() << "GoogleCast: TLS connected to" << m_ip;
    m_state = Authenticating;

    // Send auth challenge (empty DeviceAuthMessage protobuf wrapped in CastMessage)
    // DeviceAuthMessage { challenge: AuthChallenge {} }
    // field 1 (challenge) = embedded message (wire type 2), empty = just tag+len=0
    QByteArray authChallenge;
    authChallenge += GoogleCast::encodeVarint((1 << 3) | 2); // field 1, wire 2
    authChallenge += GoogleCast::encodeVarint(0);             // length = 0

    QByteArray castMsg;
    castMsg += encodeVarField(1, 0);                                          // version
    castMsg += encodeLenField(2, "sender-0");                                 // source_id
    castMsg += encodeLenField(3, "receiver-0");                               // dest_id
    castMsg += encodeLenField(4, QByteArray(NS_AUTH));                        // namespace
    castMsg += encodeVarField(5, 1);                                          // payload_type = BINARY
    castMsg += encodeLenField(7, authChallenge);                              // payload_binary

    sendMessage(castMsg);

    // Connect transport
    sendJson("sender-0", "receiver-0", NS_CONNECTION,
             R"({"type":"CONNECT","userAgent":"ScreenMirror/1.0"})");

    // Launch Default Media Receiver
    m_state = Launching;
    QString launch = QString(R"({"type":"LAUNCH","appId":"%1","requestId":%2})")
                         .arg(APP_ID).arg(m_requestId++);
    sendJson("sender-0", "receiver-0", NS_RECEIVER, launch);

    // Start heartbeat
    m_heartbeat.start(5000);
    emit connected();
}

void GoogleCast::onReadyRead()
{
    static QByteArray buf;
    buf += m_socket->readAll();

    while (buf.size() >= 4) {
        quint32 msgLen = (quint8(buf[0]) << 24) | (quint8(buf[1]) << 16)
                       | (quint8(buf[2]) << 8)  |  quint8(buf[3]);
        if (quint32(buf.size()) < 4 + msgLen) break;
        QByteArray msg = buf.mid(4, msgLen);
        buf = buf.mid(4 + msgLen);
        handleMessage(msg);
    }
}

void GoogleCast::handleMessage(const QByteArray &msg)
{
    // Minimal protobuf decode: find field 6 (payload_utf8) or field 4 (namespace)
    // We do a quick scan for JSON payload to detect RECEIVER_STATUS
    QString payload;
    qsizetype i = 0;
    while (i < msg.size()) {
        quint64 tag = 0; int shift = 0;
        while (i < msg.size() && (quint8(msg[i]) & 0x80)) { tag |= (quint64(quint8(msg[i]) & 0x7F) << shift); ++i; shift += 7; }
        if (i < msg.size()) { tag |= (quint64(quint8(msg[i]) & 0x7F) << shift); ++i; }
        int wireType = static_cast<int>(tag & 7);
        int fieldNum = static_cast<int>(tag >> 3);
        if (wireType == 2) {
            quint64 len = 0; shift = 0;
            while (i < msg.size() && (quint8(msg[i]) & 0x80)) { len |= (quint64(quint8(msg[i]) & 0x7F) << shift); ++i; shift += 7; }
            if (i < msg.size()) { len |= (quint64(quint8(msg[i]) & 0x7F) << shift); ++i; }
            if (i + static_cast<qsizetype>(len) > msg.size()) break;
            if (fieldNum == 6) payload = QString::fromUtf8(msg.mid(i, static_cast<qsizetype>(len)));
            i += static_cast<qsizetype>(len);
        } else if (wireType == 0) {
            while (i < msg.size() && (quint8(msg[i++]) & 0x80)) {}
        } else break;
    }

    if (payload.isEmpty()) return;

    QJsonObject json = QJsonDocument::fromJson(payload.toUtf8()).object();
    QString type = json["type"].toString();

    if (type == "RECEIVER_STATUS" && m_state == Launching) {
        // Extract transport ID of the launched app
        QJsonObject status = json["status"].toObject();
        QJsonArray apps = status["applications"].toArray();
        if (!apps.isEmpty()) {
            QJsonObject app = apps[0].toObject();
            m_transportId = app["transportId"].toString();
            m_sessionId   = app["sessionId"].toString();

            if (!m_transportId.isEmpty()) {
                m_state = Playing;
                // Connect to app transport
                sendJson("sender-0", m_transportId, NS_CONNECTION,
                         R"({"type":"CONNECT"})");

                // Load stream
                QString load = QString(
                    R"({"type":"LOAD","requestId":%1,"media":{"contentId":"%2","contentType":"video/mp4","streamType":"LIVE"},"autoplay":true})"
                ).arg(m_requestId++).arg(m_streamUrl);
                sendJson("sender-0", m_transportId, NS_MEDIA, load);
            }
        }
    } else if (type == "PING") {
        sendJson("sender-0", "receiver-0", NS_HEARTBEAT, R"({"type":"PONG"})");
    }
}

void GoogleCast::onSendHeartbeat()
{
    sendJson("sender-0", "receiver-0", NS_HEARTBEAT, R"({"type":"PING"})");
}

void GoogleCast::onSocketError(QAbstractSocket::SocketError err)
{
    Q_UNUSED(err)
    emit error("Chromecast socket error: " + m_socket->errorString());
    stop();
}
