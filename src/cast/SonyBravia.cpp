#include "SonyBravia.h"
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDebug>

SonyBravia::SonyBravia(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
    , m_settings("ScreenMirror", "SonyDevices")
{}

bool SonyBravia::isPaired(const QString &ip) const
{
    return !m_settings.value(ip + "/auth").toString().isEmpty();
}

QString SonyBravia::loadAuth(const QString &ip) const
{
    return m_settings.value(ip + "/auth").toString();
}

void SonyBravia::saveAuth(const QString &ip, const QString &auth)
{
    m_settings.setValue(ip + "/auth", auth);
    m_settings.sync();
}

QNetworkReply* SonyBravia::sonyPost(const QString &ip, const QString &path,
                                     const QByteArray &body, const QString &auth)
{
    QNetworkRequest req(QUrl(QString("http://%1%2").arg(ip, path)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setTransferTimeout(8000);
    if (!auth.isEmpty()) {
        // Basic auth: "ScreenMirror:<pin>"
        req.setRawHeader("Authorization", "Basic " + auth.toUtf8().toBase64());
    }
    return m_nam->post(req, body);
}

void SonyBravia::pair(const QString &ip, const QString &pin, std::function<void(bool)> callback)
{
    // Sony pairing: POST /sony/accessControl with Basic auth "ScreenMirror:<pin>"
    QString auth = "ScreenMirror:" + pin;

    QJsonObject body;
    body["method"]  = "actRegister";
    body["id"]      = 1;
    body["version"] = "1.0";
    QJsonArray params;
    QJsonObject clientInfo;
    clientInfo["clientid"]   = "ScreenMirror:1";
    clientInfo["nickname"]   = "ScreenMirror";
    params.append(clientInfo);
    QJsonArray devs;
    QJsonObject dev;
    dev["value"]     = "yes";
    dev["function"]  = "WOL";
    devs.append(dev);
    params.append(devs);
    body["params"] = params;

    QNetworkReply *reply = sonyPost(ip, "/sony/accessControl",
                                    QJsonDocument(body).toJson(QJsonDocument::Compact), auth);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ip, auth, callback](){
        reply->deleteLater();
        bool ok = (reply->error() == QNetworkReply::NoError);
        if (ok) saveAuth(ip, auth);
        callback(ok);
    });
}

void SonyBravia::openUrl(const QString &ip, const QString &url)
{
    QString auth = loadAuth(ip);

    // Method 1: setActiveApp with webappruntime
    QJsonObject body1;
    body1["method"]  = "setActiveApp";
    body1["id"]      = 2;
    body1["version"] = "1.0";
    QJsonArray params1;
    QJsonObject app;
    app["uri"] = url;
    params1.append(app);
    body1["params"] = params1;

    QNetworkReply *r1 = sonyPost(ip, "/sony/appControl",
                                  QJsonDocument(body1).toJson(QJsonDocument::Compact), auth);
    connect(r1, &QNetworkReply::finished, this, [this, r1, ip, url, auth](){
        r1->deleteLater();
        if (r1->error() == QNetworkReply::NoError) return;

        // Method 2: setTextUrl (older Bravia)
        QJsonObject body2;
        body2["method"]  = "setTextUrl";
        body2["id"]      = 3;
        body2["version"] = "1.0";
        QJsonArray p;
        p.append(url);
        body2["params"] = p;

        QNetworkReply *r2 = sonyPost(ip, "/sony/browser",
                                      QJsonDocument(body2).toJson(QJsonDocument::Compact), auth);
        connect(r2, &QNetworkReply::finished, r2, &QObject::deleteLater);
    });
}

void SonyBravia::wakeUp(const QString &ip)
{
    // IRCC Power On
    QByteArray ircc =
        "<?xml version=\"1.0\"?>"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\""
        " s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body>"
        "<u:X_SendIRCC xmlns:u=\"urn:schemas-sony-com:service:IRCC:1\">"
        "<IRCCCode>AAAAAQAAAAEAAAAuAw==</IRCCCode>"
        "</u:X_SendIRCC>"
        "</s:Body>"
        "</s:Envelope>";

    QNetworkRequest req(QUrl(QString("http://%1/sony/IRCC").arg(ip)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "text/xml; charset=utf-8");
    req.setRawHeader("SOAPAction", "\"urn:schemas-sony-com:service:IRCC:1#X_SendIRCC\"");
    QNetworkReply *r = m_nam->post(req, ircc);
    connect(r, &QNetworkReply::finished, r, &QObject::deleteLater);
}
