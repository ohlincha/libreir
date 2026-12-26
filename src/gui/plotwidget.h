#pragma once
// The spectrum plot (QPainter), wavenumber axis high to low as IR convention: the current spectrum in the accent colour (blue), the previous one faint grey, a dashed λmax marker
// with a readout, horizontal grid lines, and the visible spectrum (380–750 nm) as a colour band under the
// wavelength axis. The value under the mouse is shown at the top right.
// Zoom: Ctrl + wheel zooms the wavelength axis around the mouse; the wheel alone stretches the y axis with y = 0
// kept in place; a double-click (or a new measurement) shows everything again.
#include "core/spectrum.h"

#include <QWidget>

class PlotWidget : public QWidget {
    Q_OBJECT
public:
    explicit PlotWidget(QWidget* parent = nullptr);
    void setSpectra(const ir::Spectrum& main, const ir::Spectrum& previous = {});
    // An x range of its own, centre ± half, until the user zooms (again: also after that); showing all is a zoom, too.
    void setBare(bool on) { m_bare = on; }   // no axes while there is nothing to show
    void follow(double centre, double half, bool again = false);
    // the ranges shown (left, right: x; top, bottom: y; low to high), and other ones, as with the mouse
    QRectF shown() const { return QRectF(QPointF(qMin(m_x0, m_x1), m_y0), QPointF(qMax(m_x0, m_x1), m_y1)); }
    const ir::Spectrum& spectrum() const { return m_main; }
    void showX(double from, double to) { setX(from, to); }
    void showY(double from, double to) { m_y0 = from, m_y1 = to, m_zoomY = true; update(); }
    void showAll();
    void setPlaceholder(const QString& text);
    void setShowLambdaMax(bool on);
    // A series of spectra: drawn oldest first in the given colours (red → blue), the main spectrum on top.
    void setCut(const QVector<QPair<double, double>>& bands) { m_cut = bands; update(); }   // after setSpectra
    void setOverlay(const QVector<ir::Spectrum>& spectra, const QVector<QColor>& colours);
    // stacked with an angle: overlay i is also drawn (i + 1)·step·tan(angle) px to the right (step: the offset in the
    // plot's units), as a waterfall; 0: no sideways shift
    void setSideways(double step, int angleDeg) { m_sideStep = step; m_sideAngle = angleDeg; update(); }
    void setMainColour(const QColor& c);       // invalid: the theme's accent
    // Picked wavelengths, drawn as vertical lines in their colours.
    void setMarkers(const QVector<double>& nm, const QVector<QColor>& colours);
    void setPicking(bool on);
    // Picked peaks: a tick at each and its wavenumber (labels that would overlap a stronger one's are left out);
    // below: minima (%T, 2nd derivative), labelled under the curve. Strongest first.
    struct PeakMark {
        double x, y;
        QColor colour;
        bool below;
        int series = 0;   // 0: the main spectrum; i: overlay i − 1 (shifted sideways with it)
    };
    void setPeaks(const QVector<PeakMark>& peaks);
    void setAnchors(const QVector<QPointF>& points, const QColor& colour);   // dots (baseline points)                  // a single click emits wavelengthClicked
    static QColor timeColour(double f);        // 0 = first (red) … 1 = last (blue), through magenta

    QSize sizeHint() const override { return {900, 400}; }
    static QColor wavelengthColor(double nm);   // the colour of light at nm (black outside 380–750)

signals:
    void wavelengthClicked(double nm);

public:

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    bool event(QEvent*) override;

private:
    double m_sideStep = 0;
    int m_sideAngle = 0;
    QRectF plotRect() const;
    double toPx(double wavenumber) const;
    double fromPx(double px) const;
    void rescale();
    bool ascending() const { return m_main.meta.contains("x_label"); }   // points or so; else wavenumbers, high to low
    bool m_following = true, m_bare = false;
    double fromPy(double py) const;
    void zoomX(double centre, double factor);   // factor < 1 zooms in
    void setX(double a, double b);
    QVector<QPair<double, double>> m_cut;
    QVector<ir::Spectrum> m_overlay;
    QVector<QColor> m_overlayColours, m_markerColours;
    QVector<double> m_markers;
    QVector<QPointF> m_anchors;
    QVector<PeakMark> m_peaks;
    QColor m_anchorColour;
    QColor m_mainColour;
    bool m_picking = false;
    class QTimer* m_clickTimer = nullptr;
    double m_pendingPick = 0;
    ir::Spectrum m_main, m_prev;
    double m_x0 = 200, m_x1 = 800, m_y0 = 0, m_y1 = 1;      // shown
    double m_fx0 = 200, m_fx1 = 800, m_fy0 = 0, m_fy1 = 1;  // everything
    bool m_zoomX = false, m_zoomY = false;
    QPointF m_mouse{-1, -1};
    QPointF m_press{-1, -1};   // left button down here; a drag draws a zoom box
    bool m_dragging = false;
    QString m_placeholder = "No spectrum yet. Connect, then press Measure.";
    bool m_lambdaMax = true;
};
