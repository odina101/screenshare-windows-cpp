#pragma once
#include <QObject>
#include <QUdpSocket>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QSet>

struct DeviceInfo {
    enum Type { Unknown, Sony, Chromecast, DLNA };
    Type    type         = Unknown;
    QString ip;
    QString friendlyName;
    QString manufacturer;
    QString modelName;
    QString controlUrl;   // for DLNA AVTransport
    QString location;     // raw SSDP location URL
};

class SSDPDiscovery : public QObject
{
    Q_OBJECT
public:
    explicit SSDPDiscovery(QObject *parent = nullptr);
    ~SSDPDiscovery();

    void scan(int durationMs = 5000);

signals:
    void deviceFound(const DeviceInfo &device);
    void scanFinished();

private slots:
    void onDatagramReady();
    void onScanTimeout();

private:
    void sendSearch(QUdpSocket *sock, const QString &searchTarget);
    void fetchDescription(const QString &location);
    void parseDescription(const QByteArray &xml, const QString &ip);

    QUdpSocket            *m_sock4 = nullptr;
    QNetworkAccessManager *m_nam   = nullptr;
    QTimer                 m_timer;
    QSet<QString>          m_seen;   // already-fetched locations
};
