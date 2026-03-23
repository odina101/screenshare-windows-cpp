#pragma once
#include <QObject>
#include <QSslSocket>
#include <QTimer>
#include <QByteArray>

// Minimal castv2 protocol implementation (TLS + length-prefixed protobuf messages)
class GoogleCast : public QObject
{
    Q_OBJECT
public:
    explicit GoogleCast(QObject *parent = nullptr);
    ~GoogleCast();

    void cast(const QString &ip, const QString &streamUrl);
    void stop();

signals:
    void connected();
    void disconnected();
    void error(const QString &msg);

private slots:
    void onConnected();
    void onReadyRead();
    void onSocketError(QAbstractSocket::SocketError err);
    void onSendHeartbeat();

private:
    // Protobuf helpers (manual minimal encoding)
    static QByteArray encodeVarint(quint64 v);
    static QByteArray encodeLenField(int field, const QByteArray &data);
    static QByteArray encodeVarField(int field, quint64 val);
    static QByteArray buildCastMessage(const QString &sourceId, const QString &destId,
                                       const QString &ns, const QString &payload);
    void sendMessage(const QByteArray &msg);
    void sendJson(const QString &sourceId, const QString &destId,
                  const QString &ns, const QString &json);

    void handleMessage(const QByteArray &msg);

    QSslSocket *m_socket   = nullptr;
    QTimer      m_heartbeat;
    QString     m_streamUrl;
    QString     m_ip;
    QString     m_sessionId;
    QString     m_transportId;
    int         m_requestId = 1;

    enum State { Idle, Connecting, Authenticating, Launching, Playing };
    State m_state = Idle;
};
