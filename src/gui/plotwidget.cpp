#include "gui/plotwidget.h"

#include "gui/theme.h"

#include <QApplication>
#include <QTimer>
#include <QImage>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QNativeGestureEvent>
#include <algorithm>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

using namespace ir;

PlotWidget::PlotWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);   // + / - / 0 keys
    m_clickTimer = new QTimer(this);   // a single click picks a wavelength unless it turns into a double-click
    m_clickTimer->setSingleShot(true);
    connect(m_clickTimer, &QTimer::timeout, this, [this] { emit wavelengthClicked(m_pendingPick); });
    setMinimumSize(360, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QColor PlotWidget::timeColour(double f) {
    f = std::clamp(f, 0.0, 1.0);
    const bool light = Theme::current().name == "light";
    return QColor::fromHsvF(std::fmod(1.0 - 130.0 / 360.0 * f, 1.0), light ? 0.85 : 0.72, light ? 0.88 : 1.0);
}

void PlotWidget::setPeaks(const QVector<PeakMark>& peaks) {
    m_peaks = peaks;
    update();
}

void PlotWidget::setOverlay(const QVector<Spectrum>& spectra, const QVector<QColor>& colours) {
    m_overlay = spectra;
    m_overlayColours = colours;
    rescale();
}

void PlotWidget::setMainColour(const QColor& c) {
    m_mainColour = c;
    update();
}

void PlotWidget::setMarkers(const QVector<double>& nm, const QVector<QColor>& colours) {
    m_markers = nm;
    m_markerColours = colours;
    update();
}

void PlotWidget::setAnchors(const QVector<QPointF>& points, const QColor& colour) {
    m_anchors = points;
    m_anchorColour = colour;
    update();
}

void PlotWidget::setPicking(bool on) {
    m_picking = on;
    setCursor(on ? Qt::CrossCursor : Qt::ArrowCursor);
}

void PlotWidget::mousePressEvent(QMouseEvent* e) {
    m_press = e->button() == Qt::LeftButton && plotRect().contains(e->position()) && !m_main.isEmpty()
                  ? e->position() : QPointF(-1, -1);
    m_dragging = false;
}

void PlotWidget::mouseReleaseEvent(QMouseEvent* e) {
    const QRectF r = plotRect();
    if (m_dragging) {   // zoom into the box: x from its sides; y from its top, keeping y = 0 in place
        m_dragging = false;
        const QPointF a = m_press, b = e->position();
        m_press = {-1, -1};
        const double x0 = fromPx(std::clamp(a.x(), r.left(), r.right())), x1 = fromPx(std::clamp(b.x(), r.left(), r.right()));
        setX(std::min(x0, x1), std::max(x0, x1));
        const double top = fromPy(std::clamp(std::min(a.y(), b.y()), r.top(), r.bottom()));
        if (std::abs(b.y() - a.y()) >= 20 && top > 0 && m_y1 > 0) {   // a flat drag zooms x only
            m_y0 *= top / m_y1;
            m_y1 = top;
            m_zoomY = true;
        }
        update();
        return;
    }
    m_press = {-1, -1};
    if (!m_picking || e->button() != Qt::LeftButton || !r.contains(e->position()) || m_main.isEmpty()) return;
    const double w = fromPx(e->position().x());
    m_pendingPick = std::round(w);   // to 1 cm-1
    m_clickTimer->start(QApplication::doubleClickInterval());
}

void PlotWidget::setPlaceholder(const QString& t) {
    m_placeholder = t;
    update();
}

void PlotWidget::setShowLambdaMax(bool on) {
    m_lambdaMax = on;
    update();
}

static double niceStep(double range, int target) {
    const double raw = range / std::max(1, target);
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    for (double m : {1.0, 2.0, 2.5, 5.0, 10.0})
        if (raw <= m * mag) return m * mag;
    return 10 * mag;
}

QColor PlotWidget::wavelengthColor(double nm) {
    double r = 0, g = 0, b = 0;
    if (nm >= 380 && nm < 440) { r = -(nm - 440) / 60; b = 1; }
    else if (nm >= 440 && nm < 490) { g = (nm - 440) / 50; b = 1; }
    else if (nm >= 490 && nm < 510) { g = 1; b = -(nm - 510) / 20; }
    else if (nm >= 510 && nm < 580) { r = (nm - 510) / 70; g = 1; }
    else if (nm >= 580 && nm < 645) { r = 1; g = -(nm - 645) / 65; }
    else if (nm >= 645 && nm <= 750) { r = 1; }
    else return QColor(0, 0, 0, 0);
    double f = 1;   // dimmer at the ends of the eye's range
    if (nm < 420) f = 0.35 + 0.65 * (nm - 380) / 40;
    else if (nm > 700) f = 0.35 + 0.65 * (750 - nm) / 50;
    auto c = [f](double v) { return int(std::round(255 * std::pow(v * f, 0.8))); };
    return QColor(c(r), c(g), c(b));
}

void PlotWidget::setSpectra(const Spectrum& main, const Spectrum& prev) {
    m_cut.clear();
    if (main.title != m_main.title && m_overlay.isEmpty()) { m_zoomX = m_zoomY = false; m_following = true; }   // a new measurement: show all
    // another scale (A / %T, normalised, a derivative): the y zoom no longer means anything
    if (main.ordinate != m_main.ordinate || main.meta.value("y_label") != m_main.meta.value("y_label")) m_zoomY = false;
    if (main.isEmpty()) m_peaks.clear();
    m_main = main;
    m_prev = prev;
    rescale();
}

void PlotWidget::rescale() {
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    auto take = [&](const Spectrum& s, bool forX) {
        for (int i = 0; i < s.size(); ++i) {
            if (!std::isfinite(s.y[i])) continue;
            if (forX) {
                x0 = std::min(x0, s.x[i]);
                x1 = std::max(x1, s.x[i]);
            }
            y0 = std::min(y0, s.y[i]);
            y1 = std::max(y1, s.y[i]);
        }
    };
    take(m_main, true);
    // the previous spectrum is shown only if it has the same ordinate
    if (m_prev.ordinate != m_main.ordinate) m_prev = {};
    take(m_prev, m_main.isEmpty());
    for (const Spectrum& o : m_overlay) take(o, m_main.isEmpty());
    if (std::isfinite(x0) && x1 > x0) {
        // keep the whole scan range on the axis while a scan fills in
        const double a = m_main.meta.value("start_nm").toDouble(x1), b = m_main.meta.value("end_nm").toDouble(x0);
        m_fx0 = std::min({x0, a, b});
        m_fx1 = std::max({x1, a, b});
    }
    if (m_main.meta.contains("y_from")) {   // the range wanted
        y0 = std::min(y0, m_main.meta["y_from"].toDouble());
        y1 = std::max(y1, m_main.meta["y_to"].toDouble());
    }
    if (std::isfinite(y0)) {
        // flat: a little room around it (relative, so the tiny values of a normalised derivative keep their shape)
        if (y1 - y0 <= 1e-12 * std::max(std::abs(y0), std::abs(y1))) {
            const double big = std::max(std::abs(y0), std::abs(y1));
            const double pad = big > 0 ? big * 0.05 : 1.0;   // all zero: a unit either side
            y0 -= pad;
            y1 += pad;
        }
        const double pad = (y1 - y0) * 0.08;
        m_fy0 = m_main.ordinate == kAbs && y0 >= 0 && y0 < (y1 - y0) * 0.2 ? std::min(0.0, y0) : y0 - pad;
        m_fy1 = y1 + pad;
    }
    if (!m_zoomX) { m_x0 = m_fx0; m_x1 = m_fx1; }
    if (!m_zoomY) { m_y0 = m_fy0; m_y1 = m_fy1; }
    update();
}

QRectF PlotWidget::plotRect() const { return QRectF(58, 30, width() - 70, height() - 30 - 48); }

// IR convention: wavenumber decreases from left to right
double PlotWidget::toPx(double x) const {
    const QRectF r = plotRect();
    const double f = (x - m_x0) / (m_x1 - m_x0);
    return ascending() ? r.left() + f * r.width() : r.right() - f * r.width();
}
double PlotWidget::fromPx(double px) const {
    const QRectF r = plotRect();
    return m_x0 + (ascending() ? px - r.left() : r.right() - px) / r.width() * (m_x1 - m_x0);
}

void PlotWidget::paintEvent(QPaintEvent*) {
    const Theme& th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = plotRect();
    auto X = [&](double x) { return toPx(x); };
    auto Y = [&](double y) { return r.bottom() - (y - m_y0) / (m_y1 - m_y0) * r.height(); };
    const QFont mono = Theme::mono(12);
    if (m_bare && m_main.isEmpty()) {
        p.setPen(th.muted);
        p.setFont(Theme::ui(15));
        p.drawText(r, Qt::AlignCenter, m_placeholder);
        return;
    }
    p.setFont(mono);

    // horizontal grid and y labels
    const double ys = niceStep(m_y1 - m_y0, 5);
    // by index, with a bound: a step that the axis values cannot resolve must not loop forever
    for (int k = 0; std::isfinite(ys) && ys > 0 && k < 100; ++k) {
        const double y = (std::ceil(m_y0 / ys) + k) * ys;
        if (y > m_y1 + ys * 1e-6) break;
        p.setPen(QPen(th.border, 1));
        p.drawLine(QPointF(r.left(), Y(y)), QPointF(r.right(), Y(y)));
        p.setPen(th.muted);
        p.drawText(QRectF(0, Y(y) - 9, r.left() - 10, 18), Qt::AlignRight | Qt::AlignVCenter,
                   std::abs(y) < ys * 1e-6 ? QStringLiteral("0") : ys >= 1 && std::abs(y) < 1e6 ? QString::number(y, 'f', 0) : QString::number(y, 'g', 3));
    }
    // y axis label
    p.save();
    p.setPen(th.muted);
    p.setFont(Theme::ui(12));
    const QString yl = m_main.meta.contains("y_label") ? m_main.meta["y_label"].toString()   // processed
                       : m_main.ordinate == kProcessed ? "Processed (arb. units)" : m_main.isEmpty() || m_main.ordinate == kAbs ? "Absorbance"
                       : m_main.ordinate == kPercentT ? "Transmittance (%)" : "Single channel (arb. units)";
    const double labelEnd = std::max(r.left(), 6.0 + QFontMetrics(p.font()).horizontalAdvance(yl) + 10);
    if (QFontMetrics(p.font()).horizontalAdvance(yl) > r.left() - 10)   // a longer label from the left edge
        p.drawText(QRectF(6, 4, r.width(), 20), Qt::AlignLeft | Qt::AlignVCenter, yl);
    else
        p.drawText(QRectF(0, 4, r.left() - 10, 20), Qt::AlignRight | Qt::AlignVCenter, yl);
    p.restore();

    const QRectF band(r.left(), r.bottom() - 2, r.width(), 0);   // (no colour band in the IR)
    // x labels
    const double xs = niceStep(m_x1 - m_x0, 7);
    p.setPen(th.muted);
    p.save();
    p.setFont(Theme::ui(12));
    p.drawText(QRectF(r.left(), r.bottom() + 25, r.width(), 20), Qt::AlignCenter,
               ascending() ? m_main.meta["x_label"].toString() : QStringLiteral("Wavenumber (cm⁻¹)"));
    p.restore();
    for (int k = 0; std::isfinite(xs) && xs > 0 && k < 100; ++k) {
        const double x = (std::ceil(m_x0 / xs) + k) * xs;
        if (x > m_x1 + xs * 1e-6) break;
        QRectF tr(X(x) - 40, band.bottom() + 6, 80, 18);
        if (tr.right() > width()) tr.moveRight(width());
        p.drawText(tr, Qt::AlignHCenter | Qt::AlignTop, QString::number(x, 'g', 6));
    }

    // curves
    p.save();
    p.setClipRect(r.adjusted(-2, -2, 2, 2));
    double dx = 0;   // the sideways shift of the curve being drawn (px)
    auto curve = [&](const Spectrum& s, const QColor& c, double w) {
        QPainterPath path;
        bool pen = false;
        for (int i = 0; i < s.size(); ++i) {
            if (!std::isfinite(s.y[i])) { pen = false; continue; }
            const QPointF q(X(s.x[i]) + dx, Y(s.y[i]));
            if (pen) path.lineTo(q); else path.moveTo(q);
            pen = true;
        }
        p.setPen(QPen(c, Theme::line(p, w), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    };
    curve(m_prev, th.faint, 1);
    const double stepPx = m_sideAngle > 0 && m_sideStep > 0 ? std::abs(Y(m_sideStep) - Y(0)) : 0;
    for (int i = 0; i < m_overlay.size(); ++i) {
        dx = stepPx * std::tan(m_sideAngle * M_PI / 180) * (i + 1);
        curve(m_overlay[i], i < m_overlayColours.size() ? m_overlayColours[i] : th.faint, 1);
    }
    dx = 0;
    curve(m_main, m_mainColour.isValid() ? m_mainColour : th.accent, m_overlay.isEmpty() ? 1 : 1.5);
    double lastCut = -1;
    for (const auto& b : m_cut) {   // a too thick sample: where its bands are cut
        const double a = std::max(r.left(), std::min(X(b.first), X(b.second))), z = std::min(r.right(), std::max(X(b.first), X(b.second)));
        if (z <= a) continue;
        QColor fill = th.warn;
        fill.setAlpha(45);
        const QRectF at((a + z) / 2 - std::max(2.0, (z - a) / 2), r.top(), std::max(4.0, z - a), r.height());
        p.fillRect(at, fill);
        p.setPen(th.warn);
        p.setFont(Theme::ui(12));
        const double cx = std::min(at.center().x(), r.right() - 12);   // inside the plot; one word for bands side by side
        if (lastCut < 0 || std::abs(cx - lastCut) >= 28) {
            p.drawText(QRectF(cx - 30, r.bottom() - 20, 60, 18), Qt::AlignCenter, "cut");
            lastCut = cx;
        }
    }
    p.restore();
    for (const QPointF& a : m_anchors) {   // baseline points
        if (a.x() < m_x0 || a.x() > m_x1 || !std::isfinite(a.y())) continue;
        p.setPen(QPen(m_anchorColour, 2));
        p.setBrush(th.bg);
        p.drawEllipse(QPointF(X(a.x()), Y(a.y())), 5, 5);
        p.setBrush(Qt::NoBrush);
    }
    if (!m_main.isEmpty()) {   // peaks: a tick and the wavenumber, rotated; a label is left out where it would overlap a stronger one's
        QVector<QPair<double, double>> taken;   // label extents along x (px)
        const QFont pf = Theme::mono(10);
        const QFontMetrics fm(pf);
        p.save();
        p.setClipRect(r);
        p.setFont(pf);
        for (const PeakMark& k : m_peaks) {   // only those inside the view (zoomed: the rest are off it)
            if (k.x < m_x0 || k.x > m_x1 || !std::isfinite(k.y) || k.y < m_y0 || k.y > m_y1) continue;
            const double side = m_sideAngle > 0 && m_sideStep > 0 ? std::abs(Y(m_sideStep) - Y(0)) * std::tan(m_sideAngle * M_PI / 180) : 0;
            const double px = X(k.x) + side * k.series, py = Y(k.y), dir = k.below ? 1 : -1;
            p.setPen(QPen(k.colour, 1.4));
            p.drawLine(QPointF(px, py + dir * 4), QPointF(px, py + dir * 12));
            const QString t = QString::number(k.x, 'f', 0);
            const double len = fm.horizontalAdvance(t), h = fm.height();
            bool clash = false;
            for (const auto& e : taken)
                if (px + h / 2 > e.first && px - h / 2 < e.second) clash = true;
            if (clash) continue;
            double y0 = k.below ? py + 14 : py - 14 - len;   // the label's top
            y0 = std::clamp(y0, r.top() + 2, r.bottom() - len - 2);
            taken.append({px - h / 2, px + h / 2});
            p.save();
            p.translate(px + fm.ascent() / 2.0 - 1, y0 + len);
            p.rotate(-90);
            p.drawText(QPointF(0, 0), t);
            p.restore();
        }
        p.restore();
        p.setFont(mono);
    }
    for (int i = 0; i < m_markers.size(); ++i) {   // picked wavelengths
        if (m_markers[i] < m_x0 || m_markers[i] > m_x1) continue;
        const QColor c = i < m_markerColours.size() ? m_markerColours[i] : th.second;
        p.setPen(QPen(c, 1.6));
        p.drawLine(QPointF(X(m_markers[i]), r.top()), QPointF(X(m_markers[i]), r.bottom()));
        p.setFont(Theme::mono(11, QFont::DemiBold));
        p.drawText(QPointF(X(m_markers[i]) + 4, r.bottom() - 6), QString::number(m_markers[i], 'g', 6));
        p.setFont(mono);
    }

    // the strongest band (absorbance)
    double lm, am;
    if (m_lambdaMax && !m_main.isEmpty() && m_main.ordinate == kAbs && strongestBand(m_main, &lm, &am, m_x0, m_x1)) {
        QPen dash(th.accent, 1, Qt::CustomDashLine);
        dash.setDashPattern({4, 4});
        p.setPen(dash);
        p.drawLine(QPointF(X(lm), r.top()), QPointF(X(lm), r.bottom()));
        const QFont big = Theme::mono(12, QFont::DemiBold);
        const QString t = QStringLiteral("strongest band %1 cm⁻¹ · A %2").arg(lm, 0, 'f', 1).arg(am, 0, 'f', 3);
        QRectF tag(X(lm) + 6, r.top() - 26, QFontMetrics(big).horizontalAdvance(t) + 16, 22);
        if (tag.right() > width() - 4) tag.moveRight(X(lm) - 6);
        if (tag.left() < labelEnd) tag.moveLeft(labelEnd);   // beside the axis label
        if (!plotRect().contains(m_mouse)) {   // the hover readout uses this strip
            p.setPen(Qt::NoPen);
            p.setBrush(th.panel2);
            p.drawRoundedRect(tag, 6, 6);
            p.setPen(th.accent);
            p.setFont(big);
            p.drawText(tag, Qt::AlignCenter, t);
        }
        p.setFont(mono);
    }

    if (m_dragging) {
        QColor fill = th.accent;
        fill.setAlpha(40);
        p.setPen(QPen(th.accent, 1, Qt::DashLine));
        p.setBrush(fill);
        p.drawRect(QRectF(m_press, m_mouse).normalized().intersected(r));
        p.setBrush(Qt::NoBrush);
    }
    if (m_zoomX || m_zoomY) {
        p.setPen(th.muted);
        p.setFont(Theme::ui(11));
        p.drawText(QRectF(r.left() + 6, r.top() + 2, r.width(), 18), Qt::AlignLeft | Qt::AlignTop,
                   "Zoomed · double-click or 0 to show all");
        p.setFont(mono);
    }
    if (m_main.isEmpty()) {
        p.setPen(th.faint);
        p.setFont(Theme::ui(15));
        p.drawText(r, Qt::AlignCenter, m_placeholder);
        return;
    }
    // value under the mouse
    if (r.contains(m_mouse)) {
        const double x = fromPx(m_mouse.x());
        int best = -1;
        double bd = INFINITY;
        for (int i = 0; i < m_main.size(); ++i)
            if (std::abs(m_main.x[i] - x) < bd) { bd = std::abs(m_main.x[i] - x); best = i; }
        if (best >= 0 && std::isfinite(m_main.y[best])) {
            const QPointF q(X(m_main.x[best]), Y(m_main.y[best]));
            p.setPen(QPen(th.border2, 1));
            p.drawLine(QPointF(q.x(), r.top()), QPointF(q.x(), r.bottom()));
            p.setPen(QPen(th.accentHover, 2));
            p.setBrush(th.bg);
            p.drawEllipse(q, 4.5, 4.5);
            const bool processed = m_main.meta.contains("y_label");   // normalised or a derivative: small numbers
            const QString t = QStringLiteral("%1 cm⁻¹   %2 %3").arg(m_main.x[best], 0, 'f', 1)
                                  .arg(m_main.y[best], 0, processed ? 'g' : 'f', processed ? 4 : m_main.ordinate == kSingleChannel ? 5 : 3)
                                  .arg(processed ? m_main.meta["y_label"].toString() : m_main.ordinate);
            p.setFont(Theme::mono(12));
            p.setPen(th.text);
            p.drawText(QRectF(r.left(), r.top() - 26, r.width(), 22), Qt::AlignRight | Qt::AlignVCenter, t);
        }
    }
}

void PlotWidget::mouseMoveEvent(QMouseEvent* e) {
    m_mouse = e->position();
    if (m_press.x() >= 0 && (e->buttons() & Qt::LeftButton) && (m_mouse - m_press).manhattanLength() > 8) {
        m_dragging = true;
        m_clickTimer->stop();
    }
    update();
}

double PlotWidget::fromPy(double py) const {
    const QRectF r = plotRect();
    return m_y0 + (r.bottom() - py) / r.height() * (m_y1 - m_y0);
}

void PlotWidget::follow(double centre, double half, bool again) {
    if (again || m_main.isEmpty()) m_following = true;
    if (!m_following) return;
    setX(centre - half, centre + half);
    m_following = true;
    update();
}

void PlotWidget::setX(double a, double b) {
    m_following = false;
    if (b - a < 5.0) {   // not narrower than this
        const double c = (a + b) / 2;
        a = c - 5.0 / 2;
        b = c + 5.0 / 2;
    }
    if (b - a >= m_fx1 - m_fx0) { a = m_fx0; b = m_fx1; m_zoomX = false; }
    else {
        if (a < m_fx0) { b += m_fx0 - a; a = m_fx0; }
        if (b > m_fx1) { a -= b - m_fx1; b = m_fx1; }
        m_zoomX = true;
    }
    m_x0 = a;
    m_x1 = b;
}

void PlotWidget::zoomX(double xm, double f) {
    if ((m_x1 - m_x0) * f < 5.0) return;
    setX(xm - (xm - m_x0) * f, xm + (m_x1 - xm) * f);
    update();
}

void PlotWidget::showAll() {
    m_following = false;
    m_zoomX = m_zoomY = false;
    m_x0 = m_fx0; m_x1 = m_fx1; m_y0 = m_fy0; m_y1 = m_fy1;
    update();
}

void PlotWidget::keyPressEvent(QKeyEvent* e) {
    if (m_main.isEmpty()) return QWidget::keyPressEvent(e);
    const QRectF r = plotRect();
    const double xm = r.contains(m_mouse) ? fromPx(m_mouse.x()) : (m_x0 + m_x1) / 2;
    switch (e->key()) {
    case Qt::Key_Plus: case Qt::Key_Equal: zoomX(xm, 0.8); break;
    case Qt::Key_Minus: zoomX(xm, 1.25); break;
    case Qt::Key_0: showAll(); break;
    default: return QWidget::keyPressEvent(e);
    }
    e->accept();
}

bool PlotWidget::event(QEvent* e) {   // touchpad pinch zooms the x axis around the fingers
    if (e->type() == QEvent::NativeGesture) {
        auto* g = static_cast<QNativeGestureEvent*>(e);
        if (g->gestureType() == Qt::ZoomNativeGesture && !m_main.isEmpty()) {
            const QRectF r = plotRect();
            zoomX(fromPx(std::clamp(g->position().x(), r.left(), r.right())), 1.0 / (1.0 + g->value()));
            return true;
        }
    }
    return QWidget::event(e);
}

void PlotWidget::wheelEvent(QWheelEvent* e) {
    const double steps = e->angleDelta().y() / 120.0;
    if (steps == 0 || m_main.isEmpty()) return;
    const double f = std::pow(0.8, steps);   // wheel forward: zoom in
    const QRectF r = plotRect();
    if (e->modifiers() & Qt::ControlModifier) {   // wavelength axis, around the mouse
        const double xm = fromPx(std::clamp(e->position().x(), r.left(), r.right()));
        if ((m_x1 - m_x0) * f < 5.0) return;
        setX(xm - (xm - m_x0) * f, xm + (m_x1 - xm) * f);
    } else {   // y axis: stretched about y = 0, which stays where it is
        if ((m_y1 - m_y0) * f < (m_fy1 - m_fy0) * 1e-4) return;   // relative to the whole range
        m_y0 *= f;
        m_y1 *= f;
        m_zoomY = true;
    }
    e->accept();
    update();
}

void PlotWidget::mouseDoubleClickEvent(QMouseEvent*) {
    m_clickTimer->stop();
    m_dragging = false;
    m_press = {-1, -1};
    showAll();
}

void PlotWidget::leaveEvent(QEvent*) {
    m_mouse = {-1, -1};
    update();
}
