#include "StreamServer.h"
#include <QDebug>
#include <QDateTime>

StreamServer::StreamServer(QObject *parent) : QObject(parent)
{
    m_httpServer = new QTcpServer(this);
    m_wsServer   = new QWebSocketServer("ScreenMirror", QWebSocketServer::NonSecureMode, this);
    connect(m_httpServer, &QTcpServer::newConnection, this, &StreamServer::onNewHttpConnection);
    connect(m_wsServer,   &QWebSocketServer::newConnection, this, &StreamServer::onNewWsConnection);
}

StreamServer::~StreamServer()
{
    m_httpServer->close();
    m_wsServer->close();
}

bool StreamServer::start(quint16 port)
{
    m_httpPort = port;
    m_wsPort   = port + 1;

    if (!m_httpServer->listen(QHostAddress::Any, m_httpPort)) {
        qWarning() << "HTTP server failed on port" << m_httpPort;
        return false;
    }
    if (!m_wsServer->listen(QHostAddress::Any, m_wsPort)) {
        qWarning() << "WS server failed on port" << m_wsPort;
        return false;
    }
    qDebug() << "StreamServer: HTTP on" << m_httpPort << "  WS on" << m_wsPort;
    return true;
}

QString StreamServer::localIp() const
{
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (iface.flags() & QNetworkInterface::IsLoopBack) continue;
        if (!(iface.flags() & QNetworkInterface::IsUp)) continue;
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol)
                return entry.ip().toString();
        }
    }
    return "127.0.0.1";
}

QString StreamServer::streamUrl() const
{
    return QString("http://%1:%2/stream").arg(localIp()).arg(m_httpPort);
}

QString StreamServer::playerUrl() const
{
    return QString("http://%1:%2/player").arg(localIp()).arg(m_httpPort);
}

void StreamServer::pushChunk(const QByteArray &chunk)
{
    if (chunk.isEmpty()) return;

    // Detect init segment (contains 'ftyp' or 'moov' boxes, never 'moof')
    bool isFrag = chunk.contains("moof") || chunk.contains("mdat");
    bool isInit = !isFrag && (chunk.contains("ftyp") || chunk.contains("moov"));

    if (isInit) {
        m_initSegment = chunk;
        m_hasInit = true;
    }

    // Send to all HTTP chunked clients
    for (QTcpSocket *s : m_httpClients) {
        if (s->isWritable()) {
            QByteArray hexLen = QByteArray::number(chunk.size(), 16) + "\r\n";
            s->write(hexLen);
            s->write(chunk);
            s->write("\r\n");
        }
    }

    // Send to all WS clients
    for (QWebSocket *ws : m_wsClients) {
        if (ws->isValid())
            ws->sendBinaryMessage(chunk);
    }
}

// ----- HTTP -----

void StreamServer::onNewHttpConnection()
{
    while (m_httpServer->hasPendingConnections()) {
        QTcpSocket *sock = m_httpServer->nextPendingConnection();
        connect(sock, &QTcpSocket::readyRead,   this, &StreamServer::onHttpReadyRead);
        connect(sock, &QTcpSocket::disconnected, this, &StreamServer::onHttpDisconnected);
        sock->setProperty("headerDone", false);
        sock->setProperty("buffer", QByteArray());
    }
}

void StreamServer::onHttpReadyRead()
{
    auto *sock = qobject_cast<QTcpSocket*>(sender());
    if (!sock) return;

    QByteArray buf = sock->property("buffer").toByteArray();
    buf += sock->readAll();
    sock->setProperty("buffer", buf);

    if (sock->property("headerDone").toBool()) return;

    if (!buf.contains("\r\n\r\n")) return; // headers not complete yet
    sock->setProperty("headerDone", true);

    QString req = QString::fromLatin1(buf.left(buf.indexOf("\r\n\r\n")));
    QString path;
    if (req.startsWith("GET ")) {
        path = req.section(' ', 1, 1);
    }

    if (path == "/stream") {
        // Send HTTP/1.1 200 with chunked transfer
        QByteArray headers =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: video/mp4\r\n"
            "Transfer-Encoding: chunked\r\n"
            "Cache-Control: no-cache\r\n"
            "Connection: keep-alive\r\n"
            "Access-Control-Allow-Origin: *\r\n"
            "\r\n";
        sock->write(headers);

        // Send init segment if we have it
        if (m_hasInit && !m_initSegment.isEmpty()) {
            QByteArray hexLen = QByteArray::number(m_initSegment.size(), 16) + "\r\n";
            sock->write(hexLen);
            sock->write(m_initSegment);
            sock->write("\r\n");
        }
        m_httpClients.append(sock);

    } else if (path == "/player" || path == "/") {
        QString html = buildPlayerHtml();
        QByteArray body = html.toUtf8();
        QByteArray resp =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: text/html; charset=utf-8\r\n"
            "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
            "Connection: close\r\n"
            "\r\n";
        sock->write(resp);
        sock->write(body);
        sock->disconnectFromHost();

    } else {
        sock->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        sock->disconnectFromHost();
    }
}

void StreamServer::onHttpDisconnected()
{
    auto *sock = qobject_cast<QTcpSocket*>(sender());
    if (!sock) return;
    m_httpClients.removeAll(sock);
    sock->deleteLater();
}

// ----- WebSocket -----

void StreamServer::onNewWsConnection()
{
    while (m_wsServer->hasPendingConnections()) {
        QWebSocket *ws = m_wsServer->nextPendingConnection();
        connect(ws, &QWebSocket::disconnected, this, &StreamServer::onWsDisconnected);
        m_wsClients.append(ws);
        // Send init segment immediately
        if (m_hasInit && !m_initSegment.isEmpty())
            ws->sendBinaryMessage(m_initSegment);
    }
}

void StreamServer::onWsDisconnected()
{
    auto *ws = qobject_cast<QWebSocket*>(sender());
    if (!ws) return;
    m_wsClients.removeAll(ws);
    ws->deleteLater();
}

// ----- HTML player page -----

QString StreamServer::buildPlayerHtml() const
{
    QString wsUrl = QString("ws://%1:%2").arg(localIp()).arg(m_wsPort);
    QString httpUrl = streamUrl();

    return QString(R"html(<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<title>ScreenMirror</title>
<style>
  body { margin:0; background:#000; display:flex; justify-content:center; align-items:center; height:100vh; }
  video { max-width:100%; max-height:100%; }
</style>
</head>
<body>
<video id="v" autoplay muted playsinline></video>
<script>
const wsUrl   = '%1';
const httpUrl = '%2';
const video   = document.getElementById('v');

// Try MediaSource + WebSocket first (lowest latency)
if ('MediaSource' in window && WebSocket) {
  const ms = new MediaSource();
  video.src = URL.createObjectURL(ms);
  ms.addEventListener('sourceopen', () => {
    const mime = 'video/mp4; codecs="avc1.42E01E"';
    if (!MediaSource.isTypeSupported(mime)) { fallbackHttp(); return; }
    const sb = ms.addSourceBuffer(mime);
    sb.mode = 'sequence';
    const ws = new WebSocket(wsUrl);
    ws.binaryType = 'arraybuffer';
    const queue = [];
    let appending = false;
    const append = () => {
      if (appending || queue.length === 0) return;
      appending = true;
      sb.appendBuffer(queue.shift());
    };
    sb.addEventListener('updateend', () => { appending = false; append(); });
    ws.onmessage = e => {
      if (queue.length < 30) queue.push(e.data);
      append();
    };
    ws.onerror = () => fallbackHttp();
  });
} else {
  fallbackHttp();
}

function fallbackHttp() {
  video.src = httpUrl;
  video.play();
}
</script>
</body>
</html>)html").arg(wsUrl, httpUrl);
}
