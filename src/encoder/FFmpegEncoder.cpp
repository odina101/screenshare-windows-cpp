#include "FFmpegEncoder.h"
#include <QDebug>
#include <QProcess>

extern "C" {
#include <libavutil/imgutils.h>
#include <libavutil/mathematics.h>
}

// AVIOContext write callback — called by FFmpeg each time it outputs data
int FFmpegEncoder::avioWrite(void *opaque, const uint8_t *buf, int size)
{
    auto *self = static_cast<FFmpegEncoder*>(opaque);
    QByteArray chunk(reinterpret_cast<const char*>(buf), size);

    if (!self->m_initSent) {
        // Buffer until we have the init segment (ftyp + moov)
        self->m_initSegment.append(chunk);
        // moov box signals end of init segment; look for 'moof' marker
        if (self->m_initSegment.contains("moof")) {
            int moofPos = self->m_initSegment.indexOf("moof");
            // Init segment is everything before the first moof
            QByteArray init = self->m_initSegment.left(moofPos - 4); // -4 for box size field
            self->m_initSegment = self->m_initSegment.mid(moofPos - 4);
            self->m_initSent = true;
            emit self->chunkReady(init);
            emit self->chunkReady(self->m_initSegment);
            self->m_initSegment.clear();
        }
    } else {
        emit self->chunkReady(chunk);
    }
    return size;
}

int64_t FFmpegEncoder::avioSeek(void *opaque, int64_t offset, int whence)
{
    Q_UNUSED(opaque); Q_UNUSED(offset);
    if (whence == AVSEEK_SIZE) return -1; // unknown size — streaming
    return -1;
}

FFmpegEncoder::FFmpegEncoder(QObject *parent) : QObject(parent) {}

FFmpegEncoder::~FFmpegEncoder()
{
    closeAll();
}

void FFmpegEncoder::init()
{
    // Nothing to do until first frame arrives (we need dimensions)
}

bool FFmpegEncoder::testEncoder(const QString &name)
{
    const AVCodec *c = avcodec_find_encoder_by_name(name.toUtf8().constData());
    if (!c) return false;
    AVCodecContext *ctx = avcodec_alloc_context3(c);
    if (!ctx) return false;
    ctx->width  = 128;
    ctx->height = 128;
    ctx->pix_fmt = (name == "libx264") ? AV_PIX_FMT_YUV420P : AV_PIX_FMT_NV12;
    ctx->time_base = {1, 30};
    ctx->bit_rate  = 400000;
    av_opt_set(ctx->priv_data, "preset", "ultrafast", 0);
    bool ok = (avcodec_open2(ctx, c, nullptr) >= 0);
    avcodec_free_context(&ctx);
    return ok;
}

QString FFmpegEncoder::detectBestEncoder()
{
    for (const QString &enc : {"h264_nvenc", "h264_amf", "h264_qsv", "h264_mf", "libx264"}) {
        if (testEncoder(enc)) {
            qDebug() << "FFmpegEncoder: using" << enc;
            return enc;
        }
    }
    return "libx264";
}

bool FFmpegEncoder::openEncoder(const QString &encoderName, int width, int height)
{
    const AVCodec *codec = avcodec_find_encoder_by_name(encoderName.toUtf8().constData());
    if (!codec) { emit error("Codec not found: " + encoderName); return false; }

    m_codecCtx = avcodec_alloc_context3(codec);
    m_codecCtx->width       = width;
    m_codecCtx->height      = height;
    m_codecCtx->time_base   = {1, 30};
    m_codecCtx->framerate   = {30, 1};
    m_codecCtx->bit_rate    = 6000000;
    m_codecCtx->gop_size    = 30;
    m_codecCtx->max_b_frames = 0; // No B-frames for low latency

    bool isHW = (encoderName != "libx264");
    m_codecCtx->pix_fmt = isHW ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;

    // Encoder presets for low latency
    if (encoderName == "libx264") {
        av_opt_set(m_codecCtx->priv_data, "preset",  "ultrafast", 0);
        av_opt_set(m_codecCtx->priv_data, "tune",    "zerolatency", 0);
    } else if (encoderName == "h264_nvenc") {
        av_opt_set(m_codecCtx->priv_data, "preset",  "p1",  0); // fastest
        av_opt_set(m_codecCtx->priv_data, "tune",    "ll",  0); // low latency
        av_opt_set(m_codecCtx->priv_data, "zerolatency", "1", 0);
    } else if (encoderName == "h264_amf") {
        av_opt_set(m_codecCtx->priv_data, "usage",   "ultralowlatency", 0);
    } else if (encoderName == "h264_qsv") {
        av_opt_set(m_codecCtx->priv_data, "preset",  "veryfast", 0);
    } else if (encoderName == "h264_mf") {
        av_opt_set(m_codecCtx->priv_data, "hw_encoding", "1", 0);
    }

    m_codecCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;

    if (avcodec_open2(m_codecCtx, codec, nullptr) < 0) {
        avcodec_free_context(&m_codecCtx);
        return false;
    }

    // Allocate frame
    m_frame = av_frame_alloc();
    m_frame->format = m_codecCtx->pix_fmt;
    m_frame->width  = width;
    m_frame->height = height;
    av_frame_get_buffer(m_frame, 32);

    // SwsContext: BGRA → NV12 or YUV420P
    m_swsCtx = sws_getContext(
        width, height, AV_PIX_FMT_BGRA,
        width, height, m_codecCtx->pix_fmt,
        SWS_BILINEAR, nullptr, nullptr, nullptr);

    return true;
}

bool FFmpegEncoder::openMuxer(int width, int height)
{
    // Allocate AVIO buffer
    const int avioBufSize = 65536;
    m_avioBuf = static_cast<uint8_t*>(av_malloc(avioBufSize));
    m_avioCtx = avio_alloc_context(
        m_avioBuf, avioBufSize,
        1,          // write flag
        this,       // opaque
        nullptr,    // read
        &FFmpegEncoder::avioWrite,
        &FFmpegEncoder::avioSeek
    );

    avformat_alloc_output_context2(&m_fmtCtx, nullptr, "mp4", nullptr);
    if (!m_fmtCtx) { emit error("avformat_alloc_output_context2 failed"); return false; }

    m_fmtCtx->pb    = m_avioCtx;
    m_fmtCtx->flags |= AVFMT_FLAG_CUSTOM_IO;

    // Fragmented MP4 flags for streaming
    AVDictionary *opts = nullptr;
    av_dict_set(&opts, "movflags", "frag_keyframe+empty_moov+default_base_moof+faststart", 0);
    av_dict_set(&opts, "frag_duration", "100000", 0); // 100ms fragments

    m_stream = avformat_new_stream(m_fmtCtx, nullptr);
    avcodec_parameters_from_context(m_stream->codecpar, m_codecCtx);
    m_stream->time_base = m_codecCtx->time_base;

    if (avformat_write_header(m_fmtCtx, &opts) < 0) {
        av_dict_free(&opts);
        emit error("avformat_write_header failed");
        return false;
    }
    av_dict_free(&opts);
    return true;
}

void FFmpegEncoder::encodeFrame(const QImage &image)
{
    if (image.isNull()) return;

    int w = image.width();
    int h = image.height();

    // Lazy init on first frame
    if (!m_ready || m_width != w || m_height != h) {
        closeAll();
        m_width  = w;
        m_height = h;
        m_initSent = false;
        m_initSegment.clear();

        QString enc = detectBestEncoder();
        if (!openEncoder(enc, w, h)) {
            // Fallback to libx264
            if (enc != "libx264") openEncoder("libx264", w, h);
            else { emit error("All encoders failed"); return; }
        }
        if (!openMuxer(w, h)) return;
        m_ready = true;
        m_pts   = 0;
    }

    // Convert QImage BGRA → encoder pixel format
    QImage bgra = image.convertToFormat(QImage::Format_ARGB32);
    const uint8_t *srcData[4] = { bgra.constBits(), nullptr, nullptr, nullptr };
    int srcLinesize[4]        = { bgra.bytesPerLine(), 0, 0, 0 };

    av_frame_make_writable(m_frame);
    sws_scale(m_swsCtx, srcData, srcLinesize, 0, h,
              m_frame->data, m_frame->linesize);

    m_frame->pts = m_pts++;

    // Send frame to encoder
    if (avcodec_send_frame(m_codecCtx, m_frame) < 0) return;

    AVPacket *pkt = av_packet_alloc();
    while (avcodec_receive_packet(m_codecCtx, pkt) == 0) {
        pkt->stream_index = m_stream->index;
        av_packet_rescale_ts(pkt, m_codecCtx->time_base, m_stream->time_base);
        av_interleaved_write_frame(m_fmtCtx, pkt);
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    avio_flush(m_fmtCtx->pb);
}

void FFmpegEncoder::flush()
{
    if (!m_ready || !m_codecCtx) return;
    avcodec_send_frame(m_codecCtx, nullptr);
    AVPacket *pkt = av_packet_alloc();
    while (avcodec_receive_packet(m_codecCtx, pkt) == 0) {
        av_packet_unref(pkt);
    }
    av_packet_free(&pkt);
    av_write_trailer(m_fmtCtx);
    closeAll();
}

void FFmpegEncoder::closeAll()
{
    m_ready = false;
    if (m_swsCtx)   { sws_freeContext(m_swsCtx);   m_swsCtx  = nullptr; }
    if (m_frame)    { av_frame_free(&m_frame); }
    if (m_fmtCtx)   { avformat_free_context(m_fmtCtx); m_fmtCtx  = nullptr; }
    if (m_avioCtx)  { av_freep(&m_avioCtx->buffer); avio_context_free(&m_avioCtx); }
    if (m_codecCtx) { avcodec_free_context(&m_codecCtx); }
    m_avioBuf = nullptr;
    m_stream  = nullptr;
    m_pts     = 0;
}
