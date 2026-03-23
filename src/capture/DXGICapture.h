#pragma once
#include <QObject>
#include <QImage>
#include <QTimer>
#include <QStringList>
#include <QMutex>
#include <QList>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct IDXGIOutputDuplication;
struct ID3D11Texture2D;

struct SourceItem {
    enum Type { Display, Window };
    Type    type         = Display;
    int     displayIndex = 0;
    void   *hwnd         = nullptr;   // HWND for Window type
    QString title;
    QImage  thumbnail;

    // Stable ID for matching across refreshes
    QString id() const {
        return type == Display
            ? QString("display:%1").arg(displayIndex)
            : QString("hwnd:%1").arg(reinterpret_cast<quintptr>(hwnd));
    }
};

class DXGICapture : public QObject
{
    Q_OBJECT
public:
    explicit DXGICapture(QObject *parent = nullptr);
    ~DXGICapture();

    Q_INVOKABLE void init();
    void setSource(const SourceItem &src);
    Q_INVOKABLE void startCapture();
    Q_INVOKABLE void stopCapture();

    QList<SourceItem> getSources();

signals:
    // Emitted when the window list changes (new/closed windows)
    void sourcesChanged(const QList<SourceItem> &sources);
    // Emitted every ~500ms with fresh thumbnails (index → image)
    void thumbnailsRefreshed(const QList<QImage> &thumbs);

    void frameReady(const QImage &frame);
    void error(const QString &message);

private slots:
    void captureLoop();
    void enumerateSources();   // 3s — detect new/closed windows
    void refreshThumbnails();  // 500ms — update thumbnails in-place

private:
    bool   initD3D();
    bool   initDuplication(int displayIndex);
    void   releaseCapture();
    QImage textureToQImage(ID3D11Texture2D *tex);

    // Capture helpers
    QImage captureDisplayBitBlt(int displayIndex, int tw, int th);
    QImage captureWindowThumb(void *hwnd, int tw, int th);
    QImage captureWindowFull(void *hwnd);

    ID3D11Device           *m_device   = nullptr;
    ID3D11DeviceContext    *m_context  = nullptr;
    IDXGIOutputDuplication *m_dupl     = nullptr;
    ID3D11Texture2D        *m_staging  = nullptr;

    QTimer m_captureTimer;   // 33ms  — frame capture
    QTimer m_sourceTimer;    // 3000ms — re-enumerate windows
    QTimer m_thumbTimer;     // 500ms  — thumbnail refresh

    SourceItem        m_currentSource;
    bool              m_running = false;

    QList<SourceItem> m_sources;
    QMutex            m_sourcesMutex;
};
