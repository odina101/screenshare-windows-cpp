#include "SSDPDiscovery.h"
#include <QNetworkReply>
#include <QDomDocument>
#include <QRegularExpression>
#include <QDebug>

static const char *SSDP_ADDR = "239.255.255.250";
static const quint16 SSDP_PORT = 1900;

static const QStringList SEARCH_TARGETS = {
    "upnp:rootdevice",
    "urn:schemas-upnp-org:device:MediaRenderer:1",
    "urn:dial-multiscreen-org:service:dial:1",
    "urn:schemas-sony-com:service:IRCC:1",
};

SSDPDiscovery::SSDPDiscovery(QObject *parent) : QObject(parent)
{
    m_nam = new QNetworkAccessManager(this);
    m_sock4 = new QUdpSocket(this);
    m_sock4->bind(QHostAddress::AnyIPv4, 0, QUdpSocket::ShareAddress);
    connect(m_sock4, &QUdpSocket::readyRead, this, &SSDPDiscovery::onDatagramReady);
    connect(&m_timer, &QTimer::timeout, this, &SSDPDiscovery::onScanTimeout);
}

SSDPDiscovery::~SSDPDiscovery() {}

void SSDPDiscovery::scan(int durationMs)
{
    m_seen.clear();

    // Send searches at t=0 and t=1.5s for better coverage
    for (const QString &st : SEARCH_TARGETS)
        sendSearch(m_sock4, st);

    QTimer::singleShot(1500, this, [this](){
        for (const QString &st : SEARCH_TARGETS)
            sendSearch(m_sock4, st);
    });

    m_timer.setSingleShot(true);
    m_timer.start(durationMs);
}

void SSDPDiscovery::sendSearch(QUdpSocket *sock, const QString &searchTarget)
{
    QByteArray msg =
        "M-SEARCH * HTTP/1.1\r\n"
        "HOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\n"
        "MX: 3\r\n"
        "ST: " + searchTarget.toUtf8() + "\r\n"
        "\r\n";
    sock->writeDatagram(msg, QHostAddress(SSDP_ADDR), SSDP_PORT);
}

void SSDPDiscovery::onDatagramReady()
{
    while (m_sock4->hasPendingDatagrams()) {
        QByteArray data;
        data.resize(m_sock4->pendingDatagramSize());
        QHostAddress sender;
        m_sock4->readDatagram(data.data(), data.size(), &sender);

        QString resp = QString::fromLatin1(data);

        // Extract LOCATION header
        QRegularExpression locRe("LOCATION:\\s*(\\S+)", QRegularExpression::CaseInsensitiveOption);
        auto m = locRe.match(resp);
        if (!m.hasMatch()) continue;

        QString location = m.captured(1);
        if (m_seen.contains(location)) continue;
        m_seen.insert(location);

        fetchDescription(location);
    }
}

void SSDPDiscovery::fetchDescription(const QString &location)
{
    QUrl url(location);
    QString ip = url.host();

    QNetworkRequest req(url);
    req.setTransferTimeout(5000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ip, location](){
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) return;
        parseDescription(reply->readAll(), ip);
    });
}

void SSDPDiscovery::parseDescription(const QByteArray &xml, const QString &ip)
{
    QDomDocument doc;
    if (!doc.setContent(xml)) return;

    auto text = [&](const QString &tag) -> QString {
        return doc.elementsByTagName(tag).item(0).toElement().text();
    };

    DeviceInfo dev;
    dev.ip           = ip;
    dev.friendlyName = text("friendlyName");
    dev.manufacturer = text("manufacturer");
    dev.modelName    = text("modelName");

    QString mfr   = dev.manufacturer.toLower();
    QString model = dev.modelName.toLower();
    QString fname = dev.friendlyName.toLower();

    // Classify device type
    if (mfr.contains("sony") || fname.contains("bravia") || model.contains("bravia")) {
        dev.type = DeviceInfo::Sony;
    } else if (fname.contains("chromecast") || model.contains("chromecast")
               || doc.toString().contains("urn:dial-multiscreen-org")) {
        dev.type = DeviceInfo::Chromecast;
    } else {
        dev.type = DeviceInfo::DLNA;

        // Find AVTransport control URL
        QDomNodeList services = doc.elementsByTagName("service");
        for (int i = 0; i < services.count(); ++i) {
            QDomElement svc = services.at(i).toElement();
            QString serviceType = svc.elementsByTagName("serviceType").item(0).toElement().text();
            if (serviceType.contains("AVTransport")) {
                QString ctrl = svc.elementsByTagName("controlURL").item(0).toElement().text();
                QUrl base(QString("http://%1").arg(ip));
                dev.controlUrl = QUrl(base).resolved(QUrl(ctrl)).toString();
                break;
            }
        }
    }

    emit deviceFound(dev);
}

void SSDPDiscovery::onScanTimeout()
{
    emit scanFinished();
}
