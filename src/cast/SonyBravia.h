#pragma once
#include <QObject>
#include <QNetworkAccessManager>
#include <QSettings>
#include <functional>

class SonyBravia : public QObject
{
    Q_OBJECT
public:
    explicit SonyBravia(QObject *parent = nullptr);

    // Returns true if this TV has been paired before
    bool isPaired(const QString &ip) const;

    // Initiate PIN-based pairing; callback(success)
    void pair(const QString &ip, const QString &pin, std::function<void(bool)> callback);

    // Open URL in TV browser (requires prior pairing)
    void openUrl(const QString &ip, const QString &url);

    // Wake TV (send power-on via IRCC)
    void wakeUp(const QString &ip);

private:
    QNetworkReply* sonyPost(const QString &ip, const QString &path,
                            const QByteArray &body, const QString &auth = {});
    QString loadAuth(const QString &ip) const;
    void    saveAuth(const QString &ip, const QString &auth);

    QNetworkAccessManager *m_nam;
    QSettings              m_settings;
};
