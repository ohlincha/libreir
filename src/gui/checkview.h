#pragma once
// Check signal: each curve as it comes. The interferogram around its centre burst (or the single channel), the peak
// height as a number with a bar against the converter's full scale, and its course over the last minute.
#include "core/spectrum.h"

#include <QDateTime>
#include <QWidget>

class PlotWidget;
class QLabel;
class QPushButton;

class CheckView : public QWidget {
    Q_OBJECT
public:
    explicit CheckView(QWidget* parent = nullptr);
    void clear();   // a new check: waiting for its first curve
    void setCurve(const ir::Spectrum& curve, double peak, int point, const QVector<QPair<QDateTime, double>>& course);

private:
    void draw(bool newCurve);
    ir::Spectrum m_curve;
    int m_point = 0, m_centre = -1;
    bool m_single = false;             // the choice
    bool m_drawnSingle = false;        // what the plot shows
    double m_lo[2], m_hi[2];           // the widest y range of this check: a weaker signal looks weaker
    PlotWidget* m_plot;
    QPushButton *m_ifgBtn, *m_scBtn;
    QLabel *m_peak, *m_of, *m_warn;
    class PeakBar* m_bar;
    class PeakCourse* m_courseView;
};
