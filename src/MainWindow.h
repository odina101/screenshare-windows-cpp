#pragma once
#include <QMainWindow>
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QSplitter>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QThread>
#include <QTimer>
#include <memory>

#include "capture/DXGICapture.h"
#include "encoder/FFmpegEncoder.h"
#include "server/StreamServer.h"
#include "discovery/SSDPDiscovery.h"
#include "cast/SonyBravia.h"
#include "cast/DLNACast.h"
#include "cast/GoogleCast.h"

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

    bool eventFilter(QObject *obj, QEvent *event) override;

private slots:
    void onSourcesChanged(const QList<SourceItem> &sources);
    void onThumbnailsRefreshed(const QList<QImage> &thumbs);
    void onDeviceFound(const DeviceInfo &dev);
    void onSourceSelected(int row);
    void onDeviceSelected(int row);
    void onToggleCast();
    void onChunkReady(const QByteArray &chunk);
    void onEncoderError(const QString &msg);
    void onCaptureError(const QString &msg);

private:
    void setupUi();
    void startCasting();
    void stopCasting();
    void tryCast();
    void setStatus(const QString &text, bool active = false);

    // UI
    QListWidget   *m_sourceList;
    QListWidget   *m_deviceList;
    QPushButton   *m_castBtn;
    QLabel        *m_statusLabel;
    QLabel        *m_urlLabel;

    // Core modules
    DXGICapture   *m_capture   = nullptr;
    FFmpegEncoder *m_encoder   = nullptr;
    StreamServer  *m_server    = nullptr;
    SSDPDiscovery *m_discovery = nullptr;
    SonyBravia    *m_sony      = nullptr;
    DLNACast      *m_dlna      = nullptr;
    GoogleCast    *m_gcast     = nullptr;

    QThread m_captureThread;
    QThread m_encoderThread;

    bool    m_casting   = false;
    int     m_selSource = -1;
    int     m_selDevice = -1;

    QList<SourceItem> m_sources;
    QList<DeviceInfo> m_devices;
};
