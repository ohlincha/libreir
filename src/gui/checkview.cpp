#include "gui/checkview.h"

#include "gui/plotwidget.h"
#include "gui/theme.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using namespace ir;

class PeakBar : public QWidget {
public:
    PeakBar() { setFixedHeight(12); setMinimumWidth(150); }
    double part = 0;
protected:
    void paintEvent(QPaintEvent*) override {
        const Theme& th = Theme::current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(th.border2);
        p.setBrush(th.panel2);
        p.drawRoundedRect(r, 4, 4);
        const double w = r.width() * std::clamp(part, 0.0, 1.0);
        if (w < 1) return;
        p.setPen(Qt::NoPen);
        p.setBrush(part >= 0.999 ? th.bad : th.accent);
        p.setClipRect(QRectF(r.left(), r.top(), w, r.height()));
        p.drawRoundedRect(r, 4, 4);
    }
};

// from zero, so a drop is seen as what it is
class PeakCourse : public QWidget {
public:
    PeakCourse() { setMinimumSize(220, 84); setFixedHeight(84); setObjectName("checkCourse"); }
    QVector<QPair<QDateTime, double>> points;
protected:
    void paintEvent(QPaintEvent*) override {
        const Theme& th = Theme::current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(62, 20, -14, -32);
        double top = 0;
        for (const auto& q : points) top = std::max(top, q.second);
        const double hi = top > 0 ? top * 1.1 : 1;
        p.setFont(Theme::ui(11));
        p.setPen(th.muted);
        p.drawText(QRectF(4, 0, width() - 4, 16), Qt::AlignLeft | Qt::AlignVCenter, "Peak height");
        p.drawText(QRectF(r.left(), r.bottom() + 15, r.width(), 16), Qt::AlignCenter, "Time (s)");
        p.setFont(Theme::mono(11));
        for (double v : {0.0, top}) {
            if (v == 0 && top == 0) continue;
            const double y = r.bottom() - v / hi * r.height();
            p.setPen(th.border);
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            p.setPen(th.muted);
            p.drawText(QRectF(0, y - 8, r.left() - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                       top < 100 ? QString::number(v, 'g', 3) : QString::number(v, 'f', 0));
        }
        for (int s : {-60, -40, -20, 0})
            p.drawText(QRectF(r.right() + s / 60.0 * r.width() - 20, r.bottom() + 1, 40, 15), Qt::AlignCenter,
                       s ? QStringLiteral("−%1").arg(-s) : QStringLiteral("0"));
        if (points.isEmpty()) return;
        const QDateTime end = points.last().first;
        QPainterPath path;
        QPointF q;
        for (int i = 0; i < points.size(); ++i) {
            q = {r.right() - points[i].first.msecsTo(end) / 60000.0 * r.width(), r.bottom() - points[i].second / hi * r.height()};
            if (i) path.lineTo(q); else path.moveTo(q);
        }
        p.setPen(QPen(th.accent, Theme::line(p), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.setBrush(th.accent);
        p.drawEllipse(q, 2.5, 2.5);
    }
};

CheckView::CheckView(QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);
    auto* row = new QHBoxLayout;
    row->setSpacing(14);
    auto* left = new QVBoxLayout;
    left->setSpacing(3);
    m_peak = new QLabel;
    m_peak->setObjectName("checkPeak");
    m_peak->setFont(Theme::mono(30, QFont::DemiBold));
    m_peak->setStyleSheet("font-size: 30px; font-weight: 600;");
    m_bar = new PeakBar;
    m_of = new QLabel;
    m_of->setProperty("role", "muted");
    left->addWidget(m_peak);
    left->addWidget(m_bar);
    left->addWidget(m_of);
    row->addLayout(left, 2);
    m_courseView = new PeakCourse;
    row->addWidget(m_courseView, 3);
    auto* right = new QVBoxLayout;
    right->setSpacing(4);
    auto choice = [&](const QString& t) {
        auto* b = new QPushButton(t);
        b->setCheckable(true);
        b->setProperty("chip", true);
        b->setProperty("small", true);
        b->setCursor(Qt::PointingHandCursor);
        right->addWidget(b);
        return b;
    };
    m_ifgBtn = choice("Interferogram");
    m_scBtn = choice("Single channel");
    right->addStretch(1);
    connect(m_ifgBtn, &QPushButton::clicked, this, [this] { m_single = false; draw(false); });
    connect(m_scBtn, &QPushButton::clicked, this, [this] { m_single = true; draw(false); });
    row->addLayout(right);
    v->addLayout(row);
    m_warn = new QLabel("Detector saturated. Reduce the signal.");
    m_warn->setObjectName("checkWarning");
    m_warn->setAlignment(Qt::AlignCenter);
    v->addWidget(m_warn);
    m_plot = new PlotWidget;
    m_plot->setObjectName("checkPlot");
    m_plot->setShowLambdaMax(false);
    m_plot->setBare(true);
    v->addWidget(m_plot, 1);
    clear();
}

void CheckView::clear() {
    m_curve = {};
    m_centre = -1;
    for (int i : {0, 1}) { m_lo[i] = INFINITY; m_hi[i] = -INFINITY; }
    m_peak->setText("–");
    m_of->setText("Peak height");
    m_bar->part = 0;
    m_bar->hide();
    m_courseView->points.clear();
    m_courseView->update();
    m_warn->hide();
    m_ifgBtn->hide();
    m_scBtn->hide();
    m_plot->setSpectra({}, {});
    m_plot->setPlaceholder("Waiting for the first curve");
}

void CheckView::setCurve(const Spectrum& curve, double peak, int point, const QVector<QPair<QDateTime, double>>& course) {
    const bool fresh = curve.time != m_curve.time;
    m_curve = curve;
    m_point = point;
    const double full = curve.meta["peak_full_scale"].toDouble();
    m_peak->setText(peak < 100 && full <= 0 ? QString::number(peak, 'g', 3) : QString::number(peak, 'f', 0));
    m_of->setText(full > 0 ? QStringLiteral("Peak height: %1 % of full scale (%2 counts)").arg(100 * peak / full, 0, 'f', 1).arg(full, 0, 'f', 0)
                           : QStringLiteral("Peak height (arb. units)"));
    m_bar->part = full > 0 ? peak / full : 0;
    m_bar->setVisible(full > 0);
    m_bar->update();
    m_warn->setVisible(curve.meta["saturated"].toBool());
    m_warn->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(Theme::current().bad.name()));
    m_courseView->points = course;
    m_courseView->update();
    draw(fresh);
}

void CheckView::draw(bool newCurve) {
    const bool ifg = !m_curve.detector.isEmpty();
    m_ifgBtn->setVisible(ifg);   // no choice where the bench gives the single channel only
    m_scBtn->setVisible(ifg);
    const bool single = m_single || !ifg;
    m_ifgBtn->setChecked(!single);
    m_scBtn->setChecked(single);
    Spectrum s;
    if (single) {
        s = m_curve;
        s.title = "single channel";
    } else {
        const int n = int(m_curve.detector.size());
        s.title = "interferogram";
        s.x.resize(n);
        s.y.resize(n);
        double mean = 0, sq = 0;
        for (int i = 0; i < n; ++i) {
            s.x[i] = i;
            s.y[i] = m_curve.detector[i];
            mean += s.y[i] / n;
        }
        for (double y : s.y) sq += (y - mean) * (y - mean) / n;
        // the burst of this curve; in noise alone (the beam blocked) the view stays where it was
        if (m_centre < 0 || (m_point >= 0 && m_point < n && std::abs(s.y[m_point] - mean) > 8 * std::sqrt(sq))) m_centre = m_point;
        s.meta["x_label"] = "Point";
        s.meta["y_label"] = "Detector signal (ADC counts)";
    }
    if (s.isEmpty()) {
        m_plot->setSpectra({}, {});
        m_plot->setPlaceholder("No spectrum. Check the beam path.");
        m_drawnSingle = single;
        return;
    }
    for (double y : s.y)
        if (std::isfinite(y)) {
            m_lo[single] = std::min(m_lo[single], y);
            m_hi[single] = std::max(m_hi[single], y);
        }
    s.meta["y_from"] = m_lo[single];
    s.meta["y_to"] = m_hi[single];
    m_plot->setSpectra(s, {});
    if (!single) m_plot->follow(m_centre, 200, !newCurve && m_drawnSingle);
    m_drawnSingle = single;
}
