#include "MainWindow.h"
#include <QApplication>
#include <QClipboard>
#include <QMessageBox>
#include <QInputDialog>
#include <QGroupBox>
#include <QFont>
#include <QPixmap>
#include <QEvent>
#include <QPainter>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("ScreenMirror");
    setMinimumSize(960, 620);
    setupUi();

    // Stream server
    m_server = new StreamServer(this);
    m_server->start(8089);

    // Device discovery
    m_discovery = new SSDPDiscovery(this);
    connect(m_discovery, &SSDPDiscovery::deviceFound, this, &MainWindow::onDeviceFound);
    m_discovery->scan();

    // Cast helpers
    m_sony  = new SonyBravia(this);
    m_dlna  = new DLNACast(this);
    m_gcast = new GoogleCast(this);

    // Capture (own thread)
    m_capture = new DXGICapture();
    m_capture->moveToThread(&m_captureThread);
    connect(&m_captureThread, &QThread::started, m_capture, &DXGICapture::init);
    connect(m_capture, &DXGICapture::sourcesChanged,      this, &MainWindow::onSourcesChanged,      Qt::QueuedConnection);
    connect(m_capture, &DXGICapture::thumbnailsRefreshed, this, &MainWindow::onThumbnailsRefreshed, Qt::QueuedConnection);
    connect(m_capture, &DXGICapture::error,               this, &MainWindow::onCaptureError,        Qt::QueuedConnection);
    m_captureThread.start();

    // Encoder (own thread)
    m_encoder = new FFmpegEncoder();
    m_encoder->moveToThread(&m_encoderThread);
    connect(&m_encoderThread, &QThread::started, m_encoder, &FFmpegEncoder::init);
    connect(m_encoder, &FFmpegEncoder::chunkReady, this, &MainWindow::onChunkReady,
            Qt::QueuedConnection);
    connect(m_encoder, &FFmpegEncoder::error, this, &MainWindow::onEncoderError,
            Qt::QueuedConnection);
    connect(m_capture, &DXGICapture::frameReady, m_encoder, &FFmpegEncoder::encodeFrame,
            Qt::QueuedConnection);
    m_encoderThread.start();
}

MainWindow::~MainWindow()
{
    stopCasting();
    m_captureThread.quit();
    m_encoderThread.quit();
    m_captureThread.wait(3000);
    m_encoderThread.wait(3000);
    delete m_capture;
    delete m_encoder;
}

// ---- UI setup ----

void MainWindow::setupUi()
{
    auto *central  = new QWidget(this);
    setCentralWidget(central);
    auto *root = new QVBoxLayout(central);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(10);

    // Title bar
    auto *titleLbl = new QLabel("ScreenMirror", this);
    QFont tf = titleLbl->font();
    tf.setPointSize(18); tf.setBold(true);
    titleLbl->setFont(tf);
    titleLbl->setStyleSheet("color: #6c5ce7;");
    root->addWidget(titleLbl);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    root->addWidget(splitter, 1);

    // --- Left: screen sources ---
    auto *srcGroup  = new QGroupBox("Screen Sources", this);
    auto *srcLayout = new QVBoxLayout(srcGroup);

    m_sourceList = new QListWidget(this);
    m_sourceList->setViewMode(QListView::IconMode);
    m_sourceList->setIconSize(QSize(160, 90));
    m_sourceList->setResizeMode(QListView::Adjust);
    m_sourceList->setSpacing(6);
    m_sourceList->setWordWrap(true);
    m_sourceList->setTextElideMode(Qt::ElideRight);
    m_sourceList->setStyleSheet(
        "QListWidget { background:#1a1a2e; border-radius:8px; outline:0; }"
        "QListWidget::item { color:#ddd; font-size:11px; border-radius:6px; padding:4px; }"
        "QListWidget::item:selected { background:#6c5ce7; color:white; }"
        "QListWidget::item:hover { background:#2d2d4e; }"
    );
    connect(m_sourceList, &QListWidget::currentRowChanged, this, &MainWindow::onSourceSelected);
    srcLayout->addWidget(m_sourceList);
    splitter->addWidget(srcGroup);

    // --- Right: devices ---
    auto *devGroup  = new QGroupBox("TV / Cast Devices", this);
    auto *devLayout = new QVBoxLayout(devGroup);
    m_deviceList = new QListWidget(this);
    m_deviceList->setStyleSheet(
        "QListWidget { background:#1a1a2e; border-radius:8px; outline:0; }"
        "QListWidget::item { color:#ddd; padding:6px; border-radius:4px; }"
        "QListWidget::item:selected { background:#6c5ce7; color:white; }"
        "QListWidget::item:hover { background:#2d2d4e; }"
    );
    connect(m_deviceList, &QListWidget::currentRowChanged, this, &MainWindow::onDeviceSelected);
    devLayout->addWidget(m_deviceList);
    splitter->addWidget(devGroup);
    splitter->setSizes({600, 360});

    // --- Bottom bar ---
    auto *bar = new QHBoxLayout();
    root->addLayout(bar);

    m_statusLabel = new QLabel("Scanning for sources…", this);
    m_statusLabel->setStyleSheet("color:#aaa; font-size:12px;");
    bar->addWidget(m_statusLabel, 1);

    m_urlLabel = new QLabel(this);
    m_urlLabel->setStyleSheet("color:#6c5ce7; font-size:11px; text-decoration:underline;");
    m_urlLabel->setCursor(Qt::PointingHandCursor);
    m_urlLabel->setToolTip("Click to copy stream URL");
    m_urlLabel->installEventFilter(this);
    bar->addWidget(m_urlLabel);

    m_castBtn = new QPushButton("Start Cast", this);
    m_castBtn->setFixedHeight(38);
    m_castBtn->setStyleSheet(
        "QPushButton { background:#6c5ce7; color:white; border-radius:8px; padding:0 20px; font-size:14px; }"
        "QPushButton:hover    { background:#7d6ff0; }"
        "QPushButton:pressed  { background:#5a4ed4; }"
        "QPushButton:disabled { background:#444; color:#888; }"
    );
    connect(m_castBtn, &QPushButton::clicked, this, &MainWindow::onToggleCast);
    m_castBtn->setEnabled(false);
    bar->addWidget(m_castBtn);
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event)
{
    if (obj == m_urlLabel && event->type() == QEvent::MouseButtonPress) {
        QApplication::clipboard()->setText(m_urlLabel->text());
        setStatus("URL copied to clipboard");
    }
    return QMainWindow::eventFilter(obj, event);
}

// ---- Sources ----

// Called only when windows open/close (3s) — rebuilds list structure
void MainWindow::onSourcesChanged(const QList<SourceItem> &sources)
{
    m_sources = sources;
    int prevRow = m_sourceList->currentRow();

    m_sourceList->clear();
    for (const SourceItem &src : sources) {
        auto *item = new QListWidgetItem(m_sourceList);
        QString badge = (src.type == SourceItem::Display) ? "  [Display]" : "";
        item->setText(src.title + badge);
        item->setToolTip(src.title);
        // Placeholder icon until next thumbnail refresh
        QImage ph(160, 90, QImage::Format_RGB32);
        ph.fill(QColor(26, 26, 46));
        item->setIcon(QPixmap::fromImage(ph));
    }

    if (prevRow >= 0 && prevRow < m_sourceList->count())
        m_sourceList->setCurrentRow(prevRow);

    if (m_statusLabel->text() == "Scanning for sources…")
        setStatus("Ready");
}

// Called every 500ms — updates icons in-place, no list rebuild, no flicker
void MainWindow::onThumbnailsRefreshed(const QList<QImage> &thumbs)
{
    // First call: also trigger a sources rebuild if list is empty
    if (m_sourceList->count() == 0 && !thumbs.isEmpty()) {
        QList<SourceItem> src = m_capture->getSources();
        if (!src.isEmpty()) onSourcesChanged(src);
    }

    for (int i = 0; i < thumbs.size() && i < m_sourceList->count(); ++i) {
        const QImage &raw = thumbs[i];
        if (raw.isNull()) continue;

        QImage card = raw.scaled(160, 90, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

        // Title overlay
        QPainter p(&card);
        p.fillRect(0, 72, 160, 18, QColor(0, 0, 0, 170));
        p.setPen(Qt::white);
        QFont f; f.setPointSize(7); p.setFont(f);
        QString title = (i < m_sources.size()) ? m_sources[i].title : QString();
        p.drawText(QRect(3, 73, 154, 16), Qt::AlignVCenter | Qt::TextSingleLine,
                   title.left(34));

        m_sourceList->item(i)->setIcon(QPixmap::fromImage(card));
    }
}

// ---- Devices ----

void MainWindow::onDeviceFound(const DeviceInfo &dev)
{
    for (const DeviceInfo &d : m_devices)
        if (d.ip == dev.ip) return;
    m_devices.append(dev);

    QString label = dev.friendlyName.isEmpty() ? dev.ip : dev.friendlyName;
    QString badge;
    switch (dev.type) {
        case DeviceInfo::Sony:       badge = "  [Sony]";       break;
        case DeviceInfo::Chromecast: badge = "  [Chromecast]"; break;
        case DeviceInfo::DLNA:       badge = "  [DLNA]";       break;
        default: break;
    }
    auto *item = new QListWidgetItem(label + badge);
    item->setForeground(QColor("#ddd"));
    m_deviceList->addItem(item);
}

// ---- Selection ----

void MainWindow::onSourceSelected(int row)
{
    m_selSource = row;
    m_castBtn->setEnabled(m_selSource >= 0 && m_selDevice >= 0);
}

void MainWindow::onDeviceSelected(int row)
{
    m_selDevice = row;
    m_castBtn->setEnabled(m_selSource >= 0 && m_selDevice >= 0);
}

// ---- Cast control ----

void MainWindow::onToggleCast()
{
    m_casting ? stopCasting() : startCasting();
}

void MainWindow::startCasting()
{
    if (m_selSource < 0 || m_selSource >= m_sources.size()) return;

    m_capture->setSource(m_sources[m_selSource]);
    m_capture->startCapture();

    m_casting = true;
    m_castBtn->setText("Stop Cast");
    setStatus("Streaming…", true);

    QString url = m_server->streamUrl();
    m_urlLabel->setText(url);
    tryCast();
}

void MainWindow::stopCasting()
{
    m_capture->stopCapture();
    m_encoder->flush();
    m_casting = false;
    m_castBtn->setText("Start Cast");
    setStatus("Stopped");
    m_urlLabel->clear();
}

void MainWindow::tryCast()
{
    if (m_selDevice < 0 || m_selDevice >= m_devices.size()) return;
    const DeviceInfo &dev = m_devices[m_selDevice];
    QString url = m_server->streamUrl();

    switch (dev.type) {
        case DeviceInfo::Sony: {
            if (!m_sony->isPaired(dev.ip)) {
                bool ok;
                QString pin = QInputDialog::getText(this, "Sony TV Pairing",
                    "Enter the PIN shown on your TV:", QLineEdit::Normal, "", &ok);
                if (!ok || pin.isEmpty()) return;
                m_sony->pair(dev.ip, pin, [this, dev, url](bool success){
                    if (success) m_sony->openUrl(dev.ip, url);
                    else QMessageBox::warning(this, "Pairing Failed", "Could not pair with Sony TV.");
                });
            } else {
                m_sony->openUrl(dev.ip, url);
            }
            break;
        }
        case DeviceInfo::Chromecast:
            m_gcast->cast(dev.ip, url);
            break;
        default:
            m_dlna->cast(dev.ip, dev.controlUrl, url);
            break;
    }
}

void MainWindow::onChunkReady(const QByteArray &chunk)  { m_server->pushChunk(chunk); }
void MainWindow::onEncoderError(const QString &msg)      { setStatus("Encoder: " + msg); }
void MainWindow::onCaptureError(const QString &msg)      { setStatus("Capture: " + msg); }

void MainWindow::setStatus(const QString &text, bool active)
{
    m_statusLabel->setText(text);
    m_statusLabel->setStyleSheet(active
        ? "color:#00b894; font-size:12px;"
        : "color:#aaa; font-size:12px;");
}
