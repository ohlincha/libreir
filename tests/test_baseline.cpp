// Baseline correction: a sloped, curved baseline under one band.
#include "core/baseline.h"

#include <QtTest>
#include <cmath>

using namespace ir;

class TestBaseline : public QObject {
    Q_OBJECT

    static Spectrum make(bool curved) {
        Spectrum s;
        s.ordinate = kAbs;
        for (int i = 0; i <= 1800; ++i) {
            const double x = 4000 - 2.0 * i;
            const double base = 0.1 + 0.00005 * (4000 - x) + (curved ? 2e-8 * (x - 2200) * (x - 2200) : 0);
            s.x << x;
            s.y << base + 0.5 * std::exp(-std::pow((x - 1600) / 10, 2));
        }
        return s;
    }

private slots:
    void rubberband() {
        const Spectrum s = make(false);
        const Spectrum c = correctBaseline(s, {"rubberband", {}});
        double ymax = 0, edge = 0;
        for (int i = 0; i < c.size(); ++i) {
            ymax = std::max(ymax, c.y[i]);
            if (std::abs(c.x[i] - 1600) > 100) edge = std::max(edge, std::abs(c.y[i]));
        }
        QVERIFY(std::abs(ymax - 0.5) < 1e-6);
        QVERIFY(edge < 1e-9);
        QVERIFY(c.meta.contains("baseline"));
    }
    void rubberbandConvex() {   // a U-shaped (convex) baseline is followed (the hull touches it everywhere)
        const Spectrum c = correctBaseline(make(true), {"rubberband", {}});
        double ymax = 0;
        for (double y : c.y) ymax = std::max(ymax, y);
        QVERIFY(std::abs(ymax - 0.5) < 2e-3);
    }
    void points() {
        const Spectrum s = make(false);
        const Spectrum c = correctBaseline(s, {"points", {3800, 1800, 1400, 600}});
        double at1600 = NAN;
        for (int i = 0; i < c.size(); ++i)
            if (c.x[i] == 1600) at1600 = c.y[i];
        QVERIFY2(std::abs(at1600 - 0.5) < 1e-6, qPrintable(QString::number(at1600, 'g', 10)));
        // one point: an offset
        const Spectrum o = correctBaseline(s, {"points", {3000}});
        QVERIFY(std::abs(valueAt(o, 3000)) < 1e-6);
    }
    void transmittanceAgrees() {   // %T corrected = 100 * 10^-(A corrected)
        const Spectrum a = make(false);
        Spectrum t = a;
        t.ordinate = kPercentT;
        for (double& y : t.y) y = 100 * std::pow(10, -y);
        const Spectrum ca = correctBaseline(a, {"rubberband", {}}), ct = correctBaseline(t, {"rubberband", {}});
        for (int i = 0; i < ca.size(); i += 37) QVERIFY(std::abs(ct.y[i] - 100 * std::pow(10, -ca.y[i])) < 1e-9);
    }
    void singleChannelUntouched() {
        Spectrum s = make(false);
        s.ordinate = kSingleChannel;
        QCOMPARE(correctBaseline(s, {"rubberband", {}}).y, s.y);
        QCOMPARE(correctBaseline(make(false), {"none", {}}).y, make(false).y);
    }
};

QTEST_MAIN(TestBaseline)
#include "test_baseline.moc"
