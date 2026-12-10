#include "gui/cameraview.h"

#include <QBuffer>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonObject>
#include <QPainter>
#include <QTimer>
#include <cmath>
#include <cstdint>

#ifdef LIBREIR_HAVE_MULTIMEDIA
#include <QCamera>
#include <QCameraDevice>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QVideoFrame>
#include <QVideoSink>
#endif

CameraView::CameraView(QWidget* parent) : QWidget(parent) {
    setMinimumSize(200, 150);
    m_simTimer = new QTimer(this);
    m_simTimer->setInterval(100);
    connect(m_simTimer, &QTimer::timeout, this, &CameraView::renderSim);
}

CameraView::~CameraView() { stop(); }

bool CameraView::liveSupported() {
#ifdef LIBREIR_HAVE_MULTIMEDIA
    return true;
#else
    return false;
#endif
}

QList<QPair<QString, QString>> CameraView::cameras() {
    QList<QPair<QString, QString>> out;
#ifdef LIBREIR_HAVE_MULTIMEDIA
    for (const QCameraDevice& d : QMediaDevices::videoInputs())
        out << qMakePair(QString::fromLatin1(d.id().toHex()), d.description());
#endif
    return out;
}

QJsonArray CameraView::probeAll(const QString& dir) {
    QJsonArray out;
#ifdef LIBREIR_HAVE_MULTIMEDIA
    int n = 0;
    for (const QCameraDevice& d : QMediaDevices::videoInputs()) {
        QJsonObject o{{"name", d.description()}, {"id", QString::fromLatin1(d.id().toHex())}, {"default", d.isDefault()}};
        QJsonArray fmts;
        for (const QCameraFormat& f : d.videoFormats())
            fmts.append(QStringLiteral("%1x%2 %3-%4 fps format %5")
                            .arg(f.resolution().width()).arg(f.resolution().height())
                            .arg(f.minFrameRate()).arg(f.maxFrameRate()).arg(int(f.pixelFormat())));
        o["formats"] = fmts;
        QCamera cam(d);
        QMediaCaptureSession cap;
        QVideoSink sink;
        cap.setCamera(&cam);
        cap.setVideoSink(&sink);
        QImage img;
        int frames = 0;
        QString err;
        QElapsedTimer since;
        since.start();
        QObject::connect(&sink, &QVideoSink::videoFrameChanged, [&](const QVideoFrame& f) {
            ++frames;
            if (since.elapsed() < 2000 || !img.isNull()) return;   // the first frame after 2 s (exposure settled)
            QVideoFrame c(f);
            if (!c.isValid()) return;
            const QImage i = c.toImage();
            if (!i.isNull()) img = i.copy();
        });
        QObject::connect(&cam, &QCamera::errorOccurred, [&](QCamera::Error, const QString& e) { err = e; });
        cam.start();
        QEventLoop l;
        QTimer::singleShot(4000, &l, &QEventLoop::quit);
        l.exec();
        cam.stop();
        o["frames_in_4s"] = frames;
        if (!err.isEmpty()) o["error"] = err;
        if (!img.isNull()) {
            o["size"] = QStringLiteral("%1x%2").arg(img.width()).arg(img.height());
            const QString png = QDir(dir).filePath(QStringLiteral("camera-%1.png").arg(++n));
            img.save(png);
            o["png"] = png;
            QBuffer b;
            b.open(QIODevice::WriteOnly);
            img.scaledToWidth(std::min(img.width(), 800), Qt::SmoothTransformation).save(&b, "JPEG", 85);
            o["picture"] = QString::fromLatin1(b.data().toBase64());
        }
        out.append(o);
    }
#else
    Q_UNUSED(dir);
#endif
    return out;
}

void CameraView::setSource(const QString& id) {
    if (id == m_source) return;
    stop();
    m_source = id;
    m_image = {};
    if (isVisible()) start();
    update();
}

void CameraView::setStagePosition(double x, double y) {
    m_x = x;
    m_y = y;
}

void CameraView::showEvent(QShowEvent*) { start(); }
void CameraView::hideEvent(QHideEvent*) { stop(); }

void CameraView::start() {
    if (m_source.isEmpty()) return;
    if (m_source == "sim") {
        renderSim();
        m_simTimer->start();
        return;
    }
#ifdef LIBREIR_HAVE_MULTIMEDIA
    if (m_camera) return;
    QCameraDevice dev;
    for (const QCameraDevice& d : QMediaDevices::videoInputs())
        if (QString::fromLatin1(d.id().toHex()) == m_source) dev = d;
    if (dev.isNull()) {
        m_placeholder = QStringLiteral("Camera not found");
        update();
        return;
    }
    m_camera = new QCamera(dev, this);
    m_capture = new QMediaCaptureSession(this);
    m_sink = new QVideoSink(this);
    m_capture->setCamera(m_camera);
    m_capture->setVideoSink(m_sink);
    connect(m_sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame& f) {
        m_image = f.toImage();
        update();
    });
    connect(m_camera, &QCamera::errorOccurred, this, [this](QCamera::Error, const QString& e) {
        m_placeholder = QStringLiteral("Camera: ") + e;
        update();
    });
    m_camera->start();
#endif
}

void CameraView::stop() {
    m_simTimer->stop();
#ifdef LIBREIR_HAVE_MULTIMEDIA
    if (m_camera) m_camera->stop();
    delete m_capture;
    delete m_camera;
    delete m_sink;
    m_capture = nullptr;
    m_camera = nullptr;
    m_sink = nullptr;
#endif
}

// A made-up sample: grains scattered over the stage (the same wherever the stage returns), 0.5 µm per pixel.
void CameraView::renderSim() {
    const int w = 640, h = 480;
    const double umPerPx = 0.5, cell = 40;   // µm
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(QColor(206, 196, 172));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    const double x0 = m_x - w / 2 * umPerPx, y0 = m_y + h / 2 * umPerPx;   // top left in stage µm (Y up)
    auto hash = [](int64_t a, int64_t b, int k) {
        uint64_t v = uint64_t(a) * 0x9E3779B97F4A7C15ull ^ uint64_t(b) * 0xC2B2AE3D27D4EB4Full ^ uint64_t(k) * 0x165667B19E3779F9ull;
        v ^= v >> 31;
        v *= 0xBF58476D1CE4E5B9ull;
        v ^= v >> 29;
        return double(v % 100000) / 100000.0;
    };
    const int64_t cx0 = int64_t(std::floor(x0 / cell)) - 1, cx1 = int64_t(std::floor((x0 + w * umPerPx) / cell)) + 1;
    const int64_t cy0 = int64_t(std::floor((y0 - h * umPerPx) / cell)) - 1, cy1 = int64_t(std::floor(y0 / cell)) + 1;
    for (int64_t i = cx0; i <= cx1; ++i)
        for (int64_t j = cy0; j <= cy1; ++j) {
            if (hash(i, j, 0) > 0.45) continue;
            const double gx = (i + hash(i, j, 1)) * cell, gy = (j + hash(i, j, 2)) * cell;
            const double r = (4 + 18 * hash(i, j, 3)) / umPerPx;
            const QPointF c((gx - x0) / umPerPx, (y0 - gy) / umPerPx);
            const int shade = int(60 + 90 * hash(i, j, 4));
            p.save();
            p.translate(c);
            p.rotate(360 * hash(i, j, 5));
            p.setPen(QPen(QColor(shade / 2, shade / 2, shade / 3), 1.5));
            p.setBrush(QColor(shade + 40, shade + 20, shade));
            p.drawEllipse(QPointF(0, 0), r, r * (0.5 + 0.5 * hash(i, j, 6)));
            p.restore();
        }
    p.end();
    m_image = img;
    update();
}

void CameraView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().window());
    if (m_image.isNull()) {
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(rect(), Qt::AlignCenter, m_source.isEmpty() ? QStringLiteral("No camera") : m_placeholder);
        return;
    }
    QSize s = m_image.size().scaled(size(), Qt::KeepAspectRatio);
    const QRect r(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(r, m_image);
    // the crosshair: the middle of the view
    const QPoint c = r.center();
    p.setPen(QPen(QColor(255, 80, 60, 220), 1.5));
    const int a = std::min(r.width(), r.height()) / 20, gap = a / 3;
    p.drawLine(c.x() - a, c.y(), c.x() - gap, c.y());
    p.drawLine(c.x() + gap, c.y(), c.x() + a, c.y());
    p.drawLine(c.x(), c.y() - a, c.x(), c.y() - gap);
    p.drawLine(c.x(), c.y() + gap, c.x(), c.y() + a);
}
