#pragma once
#include <QObject>
#include <QNetworkAccessManager>

class DLNACast : public QObject
{
    Q_OBJECT
public:
    explicit DLNACast(QObject *parent = nullptr);

    // Send stream URL to a DLNA AVTransport device
    void cast(const QString &ip, const QString &controlUrl, const QString &streamUrl);
    void stop(const QString &controlUrl);

private:
    void soapPost(const QString &url, const QString &action,
                  const QByteArray &body,
                  std::function<void(bool, QByteArray)> callback = {});

    QNetworkAccessManager *m_nam;
};
