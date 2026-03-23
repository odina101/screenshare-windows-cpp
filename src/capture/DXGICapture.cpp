#include "DXGICapture.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;

#include <QMutexLocker>
#include <QDebug>
#include <QtConcurrent/QtConcurrent>

#define SAFE_RELEASE(p) do { if(p){ (p)->Release(); (p)=nullptr; } } while(0)

// ---- EnumWindows callback ----
struct EnumCtx { QList<SourceItem> *out; };

static BOOL CALLBACK enumWindowsProc(HWND hwnd, LPARAM lp)
{
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;

    wchar_t title[256]{};
    GetWindowTextW(hwnd, title, 256);
    if (title[0] == L'\0') return TRUE;

    LONG ex = GetWindowLong(hwnd, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return TRUE;
    // Do NOT filter WS_EX_NOREDIRECTIONBITMAP — Chromium browsers (Brave, Chrome, Edge)
    // all set this flag for their GPU-composited rendering. We still capture them fine.

    RECT rc{};
    GetWindowRect(hwnd, &rc);
    if ((rc.right - rc.left) < 100 || (rc.bottom - rc.top) < 100) return TRUE;

    wchar_t cls[64]{};
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"Shell_TrayWnd") == 0) return TRUE;
    if (wcscmp(cls, L"Progman")       == 0) return TRUE;
    if (wcscmp(cls, L"WorkerW")       == 0) return TRUE;

    SourceItem item;
    item.type  = SourceItem::Window;
    item.hwnd  = hwnd;
    item.title = QString::fromWCharArray(title);
    reinterpret_cast<EnumCtx*>(lp)->out->append(item);
    return TRUE;
}

// ---- DXGICapture ----

DXGICapture::DXGICapture(QObject *parent) : QObject(parent)
{
    connect(&m_captureTimer, &QTimer::timeout, this, &DXGICapture::captureLoop);
    connect(&m_sourceTimer,  &QTimer::timeout, this, &DXGICapture::enumerateSources);
    connect(&m_thumbTimer,   &QTimer::timeout, this, &DXGICapture::refreshThumbnails);
}

DXGICapture::~DXGICapture()
{
    stopCapture();
    releaseCapture();
    SAFE_RELEASE(m_context);
    SAFE_RELEASE(m_device);
}

void DXGICapture::init()
{
    initD3D();
    enumerateSources();         // initial list — always emits sourcesChanged on first call
    refreshThumbnails();        // initial thumbnails
    m_sourceTimer.start(3000);  // re-enumerate every 3s
    m_thumbTimer.start(200);    // refresh thumbnails every 200ms (~5fps)
}

bool DXGICapture::initD3D()
{
    D3D_FEATURE_LEVEL fl;
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
                                    0, nullptr, 0, D3D11_SDK_VERSION,
                                    &m_device, &fl, &m_context);
    if (FAILED(hr)) {
        emit error(QString("D3D11CreateDevice failed: 0x%1").arg((quint32)hr,8,16,QChar('0')));
        return false;
    }
    return true;
}

bool DXGICapture::initDuplication(int idx)
{
    releaseCapture();
    if (!m_device) return false;

    ComPtr<IDXGIDevice>  dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    m_device->QueryInterface(__uuidof(IDXGIDevice),
                              reinterpret_cast<void**>(dxgiDev.GetAddressOf()));
    dxgiDev->GetAdapter(adapter.GetAddressOf());

    ComPtr<IDXGIOutput> out;
    if (FAILED(adapter->EnumOutputs(idx, out.GetAddressOf()))) {
        emit error(QString("Cannot open display %1").arg(idx));
        return false;
    }
    ComPtr<IDXGIOutput1> out1;
    if (FAILED(out.As(&out1))) return false;
    if (FAILED(out1->DuplicateOutput(m_device, &m_dupl))) return false;

    DXGI_OUTPUT_DESC desc{};
    out->GetDesc(&desc);
    UINT w = desc.DesktopCoordinates.right  - desc.DesktopCoordinates.left;
    UINT h = desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = w; td.Height = h;
    td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(m_device->CreateTexture2D(&td, nullptr, &m_staging))) return false;
    return true;
}

void DXGICapture::releaseCapture()
{
    SAFE_RELEASE(m_staging);
    SAFE_RELEASE(m_dupl);
}

// ---- Source enumeration (3s) ----

void DXGICapture::enumerateSources()
{
    QList<SourceItem> newList;

    // Displays
    if (m_device) {
        ComPtr<IDXGIDevice>  dxgiDev;
        ComPtr<IDXGIAdapter> adapter;
        m_device->QueryInterface(__uuidof(IDXGIDevice),
                                  reinterpret_cast<void**>(dxgiDev.GetAddressOf()));
        dxgiDev->GetAdapter(adapter.GetAddressOf());

        UINT i = 0;
        ComPtr<IDXGIOutput> out;
        while (adapter->EnumOutputs(i, out.ReleaseAndGetAddressOf()) != DXGI_ERROR_NOT_FOUND) {
            DXGI_OUTPUT_DESC desc{};
            out->GetDesc(&desc);
            int w = desc.DesktopCoordinates.right  - desc.DesktopCoordinates.left;
            int h = desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top;
            SourceItem item;
            item.type         = SourceItem::Display;
            item.displayIndex = static_cast<int>(i);
            item.title        = QString("Display %1  (%2×%3)").arg(i).arg(w).arg(h);
            newList.append(item);
            ++i;
        }
    }

    // Windows
    QList<SourceItem> wins;
    EnumCtx ctx{ &wins };
    EnumWindows(enumWindowsProc, reinterpret_cast<LPARAM>(&ctx));
    newList.append(wins);

    // Always emit on first call; afterwards only when list changes
    bool firstRun = m_sources.isEmpty();
    bool changed  = firstRun || (newList.size() != m_sources.size());
    if (!changed) {
        for (int i = 0; i < newList.size(); ++i)
            if (newList[i].id() != m_sources[i].id()) { changed = true; break; }
    }

    if (changed) {
        QMutexLocker lock(&m_sourcesMutex);
        m_sources = newList;
        lock.unlock();
        emit sourcesChanged(newList);
    }
}

// ---- Thumbnail refresh (200ms) ----
// All windows captured in parallel via QtConcurrent so 10 windows
// take the same time as 1 — no blocking the capture thread.

void DXGICapture::refreshThumbnails()
{
    QMutexLocker lock(&m_sourcesMutex);
    QList<SourceItem> snap = m_sources;
    lock.unlock();

    if (snap.isEmpty()) return;

    // Capture each source thumbnail on a thread-pool thread simultaneously
    QList<QImage> thumbs = QtConcurrent::blockingMapped(snap,
        [this](const SourceItem &src) -> QImage {
            if (src.type == SourceItem::Display)
                return captureDisplayBitBlt(src.displayIndex, 160, 90);
            HWND hwnd = reinterpret_cast<HWND>(src.hwnd);
            if (!IsWindow(hwnd)) return QImage();
            return captureWindowThumb(src.hwnd, 160, 90);
        });

    emit thumbnailsRefreshed(thumbs);
}

QList<SourceItem> DXGICapture::getSources()
{
    QMutexLocker lock(&m_sourcesMutex);
    return m_sources;
}

// ---- Capture loop (30fps streaming) ----

void DXGICapture::captureLoop()
{
    if (!m_running) return;

    QImage frame;
    if (m_currentSource.type == SourceItem::Display) {
        if (!m_dupl) return;
        IDXGIResource *res = nullptr;
        DXGI_OUTDUPL_FRAME_INFO info{};
        HRESULT hr = m_dupl->AcquireNextFrame(0, &info, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return;
        if (FAILED(hr)) {
            releaseCapture();
            initDuplication(m_currentSource.displayIndex);
            return;
        }
        ComPtr<ID3D11Texture2D> tex;
        hr = res->QueryInterface(__uuidof(ID3D11Texture2D),
                                  reinterpret_cast<void**>(tex.GetAddressOf()));
        res->Release();
        if (SUCCEEDED(hr) && m_staging) {
            m_context->CopyResource(m_staging, tex.Get());
            frame = textureToQImage(m_staging);
        }
        m_dupl->ReleaseFrame();
    } else {
        HWND hwnd = reinterpret_cast<HWND>(m_currentSource.hwnd);
        if (!IsWindow(hwnd)) { emit error("Window closed"); stopCapture(); return; }
        frame = captureWindowFull(m_currentSource.hwnd);
    }

    if (!frame.isNull())
        emit frameReady(frame);
}

void DXGICapture::setSource(const SourceItem &src) { m_currentSource = src; }

void DXGICapture::startCapture()
{
    if (m_running) return;
    if (m_currentSource.type == SourceItem::Display)
        if (!initDuplication(m_currentSource.displayIndex)) return;
    m_running = true;
    m_captureTimer.start(33);
}

void DXGICapture::stopCapture()
{
    m_running = false;
    m_captureTimer.stop();
    releaseCapture();
}

// ---- Bitmap helpers ----

// Capture a full display using BitBlt (reads the composited screen)
QImage DXGICapture::captureDisplayBitBlt(int displayIndex, int tw, int th)
{
    // Get display virtual-screen offset + size
    // EnumDisplayMonitors gives us the RECT for each monitor
    struct MonInfo { int idx; RECT rc; bool found; };
    MonInfo mi{ displayIndex, {}, false };

    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM lp) -> BOOL {
        auto *mi = reinterpret_cast<MonInfo*>(lp);
        MONITORINFO info{ sizeof(MONITORINFO) };
        GetMonitorInfoW(hm, &info);
        if (mi->idx == 0) {
            mi->rc    = info.rcMonitor;
            mi->found = true;
            return FALSE; // stop
        }
        mi->idx--;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&mi));

    if (!mi.found) return {};

    int x = mi.rc.left, y = mi.rc.top;
    int w = mi.rc.right - mi.rc.left;
    int h = mi.rc.bottom - mi.rc.top;
    if (w <= 0 || h <= 0) return {};

    HDC hdcScreen = GetDC(nullptr);
    HDC hdcMem    = CreateCompatibleDC(hdcScreen);
    HBITMAP hbm   = CreateCompatibleBitmap(hdcScreen, w, h);
    SelectObject(hdcMem, hbm);

    // BitBlt from virtual screen coordinates
    BitBlt(hdcMem, 0, 0, w, h, hdcScreen, x, y, SRCCOPY | CAPTUREBLT);

    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi); bi.biWidth = w; bi.biHeight = -h;
    bi.biPlanes = 1; bi.biBitCount = 32; bi.biCompression = BI_RGB;

    QImage img(w, h, QImage::Format_RGB32);
    GetDIBits(hdcMem, hbm, 0, h, img.bits(),
              reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS);

    DeleteObject(hbm);
    DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcScreen);

    return img.isNull() ? QImage() :
           img.scaled(tw, th, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

// Capture a window thumbnail using PrintWindow + PW_RENDERFULLCONTENT.
// Works even when the window is behind others (correct content, not screen position).
// Called from a thread pool so multiple windows are captured simultaneously.
QImage DXGICapture::captureWindowThumb(void *vhwnd, int tw, int th)
{
    HWND hwnd = reinterpret_cast<HWND>(vhwnd);
    if (!IsWindow(hwnd) || IsIconic(hwnd)) return {};

    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return {};
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return {};

    HDC hdcScr = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScr);
    HBITMAP hbm = CreateCompatibleBitmap(hdcScr, w, h);
    HGDIOBJ old = SelectObject(hdcMem, hbm);

    // PW_RENDERFULLCONTENT: captures GPU-composited content (Chromium, D3D, etc.)
    // regardless of whether the window is occluded by other windows
    PrintWindow(hwnd, hdcMem, PW_RENDERFULLCONTENT);

    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi); bi.biWidth = w; bi.biHeight = -h;
    bi.biPlanes = 1; bi.biBitCount = 32; bi.biCompression = BI_RGB;

    QImage img(w, h, QImage::Format_RGB32);
    GetDIBits(hdcMem, hbm, 0, h, img.bits(),
              reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS);

    SelectObject(hdcMem, old);
    DeleteObject(hbm); DeleteDC(hdcMem); ReleaseDC(nullptr, hdcScr);

    if (img.isNull()) return {};
    return img.scaled(tw, th, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

// Full-res window capture for streaming
QImage DXGICapture::captureWindowFull(void *vhwnd)
{
    HWND hwnd = reinterpret_cast<HWND>(vhwnd);
    RECT rc{};
    GetWindowRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return {};

    HDC hdcScr = GetDC(nullptr);
    HDC hdcMem = CreateCompatibleDC(hdcScr);
    HBITMAP hbm = CreateCompatibleBitmap(hdcScr, w, h);
    SelectObject(hdcMem, hbm);

    PrintWindow(hwnd, hdcMem, PW_RENDERFULLCONTENT);

    BITMAPINFOHEADER bi{};
    bi.biSize = sizeof(bi); bi.biWidth = w; bi.biHeight = -h;
    bi.biPlanes = 1; bi.biBitCount = 32; bi.biCompression = BI_RGB;

    QImage img(w, h, QImage::Format_RGB32);
    GetDIBits(hdcMem, hbm, 0, h, img.bits(),
              reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS);

    DeleteObject(hbm); DeleteDC(hdcMem); ReleaseDC(nullptr, hdcScr);
    return img;
}

QImage DXGICapture::textureToQImage(ID3D11Texture2D *tex)
{
    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(m_context->Map(tex, 0, D3D11_MAP_READ, 0, &mapped))) return {};
    QImage img(reinterpret_cast<const uchar*>(mapped.pData),
               static_cast<int>(desc.Width), static_cast<int>(desc.Height),
               static_cast<int>(mapped.RowPitch), QImage::Format_RGB32);
    QImage result = img.copy();
    m_context->Unmap(tex, 0);
    return result;
}
