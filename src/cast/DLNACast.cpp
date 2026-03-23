#include "DLNACast.h"
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QDebug>

DLNACast::DLNACast(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
{}

void DLNACast::soapPost(const QString &url, const QString &action,
                         const QByteArray &body,
                         std::function<void(bool, QByteArray)> callback)
{
    QUrl endpoint(url);
    QNetworkRequest req(endpoint);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "text/xml; charset=\"utf-8\"");
    req.setRawHeader("SOAPAction", action.toUtf8());
    req.setTransferTimeout(8000);

    QNetworkReply *reply = m_nam->post(req, body);
    connect(reply, &QNetworkReply::finished, this, [reply, callback](){
        reply->deleteLater();
        bool ok = (reply->error() == QNetworkReply::NoError);
        if (callback) callback(ok, reply->readAll());
    });
}

void DLNACast::cast(const QString &ip, const QString &controlUrl, const QString &streamUrl)
{
    Q_UNUSED(ip)

    // Step 1: SetAVTransportURI
    QByteArray setUri =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\""
        " s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body>"
        "<u:SetAVTransportURI xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
        "<InstanceID>0</InstanceID>"
        "<CurrentURI>" + streamUrl.toUtf8() + "</CurrentURI>"
        "<CurrentURIMetaData></CurrentURIMetaData>"
        "</u:SetAVTransportURI>"
        "</s:Body>"
        "</s:Envelope>";

    soapPost(controlUrl,
             "\"urn:schemas-upnp-org:service:AVTransport:1#SetAVTransportURI\"",
             setUri,
             [this, controlUrl](bool ok, QByteArray) {
        if (!ok) { qWarning() << "DLNACast: SetAVTransportURI failed"; return; }

        // Step 2: Play
        QByteArray play =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\""
            " s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
            "<s:Body>"
            "<u:Play xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
            "<InstanceID>0</InstanceID>"
            "<Speed>1</Speed>"
            "</u:Play>"
            "</s:Body>"
            "</s:Envelope>";

        soapPost(controlUrl,
                 "\"urn:schemas-upnp-org:service:AVTransport:1#Play\"",
                 play);
    });
}

void DLNACast::stop(const QString &controlUrl)
{
    QByteArray stop =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\""
        " s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body>"
        "<u:Stop xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
        "<InstanceID>0</InstanceID>"
        "</u:Stop>"
        "</s:Body>"
        "</s:Envelope>";

    soapPost(controlUrl,
             "\"urn:schemas-upnp-org:service:AVTransport:1#Stop\"",
             stop);
}
