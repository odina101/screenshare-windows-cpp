#pragma once
#include <QObject>
#include <QImage>
#include <QByteArray>
#include <QMutex>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

class FFmpegEncoder : public QObject
{
    Q_OBJECT
public:
    explicit FFmpegEncoder(QObject *parent = nullptr);
    ~FFmpegEncoder();

    Q_INVOKABLE void init();
    Q_INVOKABLE void flush();

public slots:
    void encodeFrame(const QImage &image);

signals:
    void chunkReady(const QByteArray &data);
    void error(const QString &message);

private:
    bool openEncoder(const QString &encoderName, int width, int height);
    bool openMuxer(int width, int height);
    void closeAll();

    QString detectBestEncoder();
    bool testEncoder(const QString &name);

    AVCodecContext  *m_codecCtx  = nullptr;
    AVFormatContext *m_fmtCtx    = nullptr;
    AVStream        *m_stream    = nullptr;
    SwsContext      *m_swsCtx    = nullptr;
    AVFrame         *m_frame     = nullptr;
    AVIOContext     *m_avioCtx   = nullptr;
    uint8_t         *m_avioBuf   = nullptr;

    int   m_width  = 0;
    int   m_height = 0;
    int   m_pts    = 0;
    bool  m_ready  = false;

    // Buffer for AVIOContext
    QByteArray  m_initSegment;
    bool        m_initSent = false;
    QMutex      m_mutex;

    // Static I/O callbacks for FFmpeg
    static int  avioWrite(void *opaque, const uint8_t *buf, int size);
    static int64_t avioSeek(void *opaque, int64_t offset, int whence);
};
