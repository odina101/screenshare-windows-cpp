#pragma once
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QWebSocketServer>
#include <QWebSocket>
#include <QByteArray>
#include <QList>
#include <QHostAddress>
#include <QNetworkInterface>

class StreamServer : public QObject
{
    Q_OBJECT
public:
    explicit StreamServer(QObject *parent = nullptr);
    ~StreamServer();

    bool start(quint16 port);
    void pushChunk(const QByteArray &chunk);
    QString streamUrl() const;
    QString playerUrl() const;

private slots:
    void onNewHttpConnection();
    void onHttpReadyRead();
    void onHttpDisconnected();
    void onNewWsConnection();
    void onWsDisconnected();

private:
    QString buildPlayerHtml() const;
    QString localIp() const;

    QTcpServer       *m_httpServer = nullptr;
    QWebSocketServer *m_wsServer   = nullptr;

    // HTTP streaming clients (chunked transfer)
    QList<QTcpSocket*> m_httpClients;
    // WebSocket clients
    QList<QWebSocket*> m_wsClients;

    QByteArray m_initSegment;   // ftyp+moov — sent to every new client
    bool       m_hasInit = false;

    quint16 m_httpPort = 8089;
    quint16 m_wsPort   = 8090;
};
