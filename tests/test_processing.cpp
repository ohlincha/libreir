// Processing: Savitzky-Golay smoothing and derivatives, normalisation, peak picking; the session's "process" command.
#include "core/processing.h"
#include "core/session.h"

#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

using namespace ir;

class TestProcessing : public QObject {
    Q_OBJECT

    // bands as Gaussians (centre, height, width) on 4000..400 cm-1 every 2 cm-1, highest first
    static Spectrum bands(const QVector<std::array<double, 3>>& b, double noise = 0) {
        Spectrum s;
        s.ordinate = kAbs;
        quint32 seed = 12345;
        auto rnd = [&] {   // uniform -> about Gaussian (sum of 12)
            double t = 0;
            for (int k = 0; k < 12; ++k) {
                seed = seed * 1664525u + 1013904223u;
                t += seed / 4294967296.0;
            }
            return t - 6;
        };
        for (int i = 0; i <= 1800; ++i) {
            const double x = 4000 - 2.0 * i;
            double y = 0;
            for (const auto& g : b) y += g[1] * std::exp(-std::pow((x - g[0]) / g[2], 2));
            s.x << x;
            s.y << y + noise * rnd();
        }
        return s;
    }

private slots:
    void smoothingKeepsPolynomials() {   // SG of order k reproduces a polynomial of degree k exactly (edges too)
        QVector<double> y;
        for (int i = 0; i < 200; ++i) y << 0.5 - 0.02 * i + 3e-4 * i * i - 1e-6 * i * i * i;
        for (int w : {5, 9, 25}) {
            const QVector<double> s = sig::savgol(y, w, 3);
            for (int i = 0; i < y.size(); ++i) QVERIFY2(std::abs(s[i] - y[i]) < 1e-9, qPrintable(QString::number(i)));
        }
        QVector<double> q;   // order 2 on a parabola; and its derivatives per point
        for (int i = 0; i < 100; ++i) q << 1 + 0.1 * i + 0.01 * i * i;
        const QVector<double> s = sig::savgol(q, 9, 2), d1 = sig::savgol(q, 9, 2, 1), d2 = sig::savgol(q, 9, 2, 2);
        for (int i = 0; i < q.size(); ++i) {
            QVERIFY(std::abs(s[i] - q[i]) < 1e-9);
            QVERIFY(std::abs(d1[i] - (0.1 + 0.02 * i)) < 1e-9);
            QVERIFY(std::abs(d2[i] - 0.02) < 1e-9);
        }
    }
    void smoothingReducesNoise() {
        const Spectrum s = bands({{1600, 0.5, 15}}, 0.01);
        Processing p;
        p.smooth = 15;
        const Spectrum c = process(s, p);
        const Spectrum clean = bands({{1600, 0.5, 15}});
        double e0 = 0, e1 = 0;
        for (int i = 0; i < s.size(); ++i) {
            e0 += std::pow(s.y[i] - clean.y[i], 2);
            e1 += std::pow(c.y[i] - clean.y[i], 2);
        }
        QVERIFY2(e1 < e0 / 4, qPrintable(QString("%1 %2").arg(e0).arg(e1)));
        QVERIFY(c.meta["processing"].toString().contains("Savitzky-Golay 15 points"));
    }
    void derivativesOfAGaussian() {   // 1st: zero crossing at the centre; 2nd: minimum at the centre
        const Spectrum s = bands({{1600, 0.5, 15}});
        Processing p;
        p.derivative = 1;
        const Spectrum d1 = process(s, p);
        int crossing = -1;
        for (int i = 1; i < d1.size(); ++i)
            if (std::abs(d1.x[i] - 1600) < 40 && d1.y[i - 1] * d1.y[i] <= 0) crossing = i;
        QVERIFY(crossing > 0);
        const double xc = d1.x[crossing - 1] + (d1.x[crossing] - d1.x[crossing - 1]) * d1.y[crossing - 1] / (d1.y[crossing - 1] - d1.y[crossing]);
        QVERIFY2(std::abs(xc - 1600) < 0.05, qPrintable(QString::number(xc)));
        // d/dν̃ of a·exp(-((x-c)/w)²) at x = c - w/√2: a·√2/w·e^-0.5 (rising towards the centre)
        // (0.02859; the 9-point window lowers the maximum slope to 0.024706, scipy.signal.savgol_filter's value)
        const double expect = 0.5 * std::sqrt(2.0) / 15 * std::exp(-0.5), got = valueAt(d1, 1600 - 15 / std::sqrt(2.0));
        QVERIFY2(std::abs(got - 0.0247059407) < 1e-8, qPrintable(QString::number(got, 'g', 10)));
        QVERIFY(got < expect && got > 0.85 * expect);
        QCOMPARE(d1.meta["y_label"].toString(), QString("dA/d(cm⁻¹)"));
        p.derivative = 2;
        p.peaks = true;
        QVector<Peak> pk;
        const Spectrum d2 = process(s, p, &pk);
        // -2a/w² = -0.00444; over the 9-point window -0.0038518445 (scipy.signal.savgol_filter)
        QVERIFY2(std::abs(valueAt(d2, 1600) - (-0.0038518445)) < 1e-9, qPrintable(QString::number(valueAt(d2, 1600), 'g', 10)));
        QCOMPARE(pk.size(), 1);   // the band as a minimum of the 2nd derivative
        QVERIFY(std::abs(pk[0].x - 1600) < 0.5);
    }
    void normalisation() {
        const Spectrum s = bands({{2900, 0.3, 20}, {1600, 0.8, 10}});
        auto integral = [](const Spectrum& c, double lo, double hi) {
            double a = 0;
            for (int i = 0; i + 1 < c.size(); ++i)
                if (c.x[i + 1] >= lo && c.x[i] <= hi) a += (c.y[i] + c.y[i + 1]) / 2 * std::abs(c.x[i] - c.x[i + 1]);
            return a;
        };
        Processing p;
        p.normalise = "area";
        const Spectrum a = process(s, p);
        QVERIFY(std::abs(integral(a, 0, 1e9) - 1) < 1e-9);
        QCOMPARE(a.meta["y_label"].toString(), QString("A · area-normalised"));
        p.normalise = "region";
        p.regionLo = 1500;
        p.regionHi = 1700;
        const Spectrum r = process(s, p);
        QVERIFY(std::abs(integral(r, 1500, 1700) - 1) < 1e-9);
        p.normalise = "minmax";
        const Spectrum m = process(s, p);
        QVERIFY(std::abs(*std::max_element(m.y.begin(), m.y.end()) - 1) < 1e-12);
        QVERIFY(std::abs(*std::min_element(m.y.begin(), m.y.end())) < 1e-12);
        p.normalise = "max";
        const Spectrum mx = process(s, p);
        QVERIFY(std::abs(valueAt(mx, 1600) - 1) < 1e-9 && std::abs(valueAt(mx, 2900) - 0.375) < 1e-9);
        Spectrum shifted = s;   // offset: the mean in a band-free region becomes 0
        for (double& y : shifted.y) y += 0.2;
        p.normalise = "offset";
        p.regionLo = 2000;
        p.regionHi = 2200;
        QVERIFY(std::abs(valueAt(process(shifted, p), 2100)) < 1e-9);
        // %T: normalisation does not apply; a single channel is never processed
        Spectrum t = s;
        t.ordinate = kPercentT;
        QCOMPARE(process(t, p).y, t.y);
        t.ordinate = kSingleChannel;
        p.smooth = 9;
        QCOMPARE(process(t, p).y, t.y);
        QVERIFY(!process(t, p).meta.contains("processing"));
    }
    void peaksAtKnownPositions() {
        const Spectrum s = bands({{3300, 0.2, 40}, {2920, 0.4, 12}, {1720, 0.9, 8}, {1100, 0.05, 10}, {700, 0.6, 6}}, 0.002);
        Processing p;
        p.peaks = true;
        p.snr = 10;
        QVector<Peak> pk;
        const Spectrum c = process(s, p, &pk);
        QCOMPARE(pk.size(), 5);
        const double expect[] = {3300, 2920, 1720, 1100, 700};
        for (int i = 0; i < 5; ++i) QVERIFY2(std::abs(pk[i].x - expect[i]) < 1.5, qPrintable(QString::number(pk[i].x)));
        QVERIFY(std::abs(c.meta["peaks"].toString().section(',', 0, 0).toDouble() - 3300) < 1.5);
        p.snr = 50;   // the weak band (0.05, noise 0.002: S/N about 25) drops out at a higher threshold
        process(s, p, &pk);
        QCOMPARE(pk.size(), 4);
        // %T: bands are minima
        Spectrum t = s;
        t.ordinate = kPercentT;
        for (double& y : t.y) y = 100 * std::pow(10, -y);
        p.snr = 10;
        process(t, p, &pk);
        QVERIFY(pk.size() >= 4);
        QVERIFY(std::abs(pk[2].x - 1720) < 1.5);
        QVERIFY(peaksCsv(pk, "%T").startsWith("wavenumber_cm-1,%T,snr\n"));
    }
    void settingsFromJson() {
        Processing p;
        QString e;
        QVERIFY(Processing::fromJson({{"smooth", "11"}, {"normalise", "region"}, {"region", "1800,1500"}, {"derivative", 2},
                                      {"peaks", "true"}, {"snr", 20}}, &p, &e));
        QCOMPARE(p.smooth, 11);
        QCOMPARE(p.regionLo, 1500.0);
        QCOMPARE(p.chip(), QString("smooth · region · 2nd deriv · peaks"));
        QVERIFY(!Processing::fromJson({{"smooth", 10}}, &p, &e));
        QVERIFY(!Processing::fromJson({{"normalise", "offset"}, {"region", "1800"}}, &p, &e));
        Processing q;
        QVERIFY(!Processing::fromJson({{"normalise", "offset"}}, &q, &e));   // needs a region
        QCOMPARE(Processing().chip(), QString("none"));
        Processing r;   // state() round trip (the window reads its chip from it)
        QVERIFY(Processing::fromJson(Processing().toJson(), &r, &e));
        QVERIFY(Processing::fromJson(p.toJson(), &r, &e));
        QCOMPARE(r.chip(), p.chip());
    }
    // ---- the 0.8.0 reviews
    void unevenAxisNoDerivative() {   // a derivative needs evenly spaced wavenumbers: refused with the reason
        Spectrum s = bands({{1600, 0.5, 15}});
        for (int i = 900; i < s.size(); ++i) s.x[i] = s.x[899] - 4.0 * (i - 899);
        Processing p;
        p.derivative = 1;
        const Spectrum d = process(s, p);
        QCOMPARE(d.y, s.y);
        QVERIFY(d.meta["processing"].toString().contains("not evenly spaced"));
        Spectrum dup = bands({{1600, 0.5, 15}});
        dup.x.last() = dup.x[dup.size() - 2];   // a repeated wavenumber
        QCOMPARE(process(dup, p).y, dup.y);
    }
    void flatMinMaxNotStretched() {
        Spectrum s = bands({});
        for (double& y : s.y) y = 1.0;
        Processing p;
        p.smooth = 9;
        p.normalise = "minmax";
        const Spectrum c = process(s, p);
        for (double y : c.y) QVERIFY(std::abs(y - 1.0) < 1e-12);
        QVERIFY(c.meta["processing"].toString().contains("not applied: no range"));
    }
    void gapsMakeNoBands() {   // missing values: no peaks in or at a gap, normalisation from measured points only
        Spectrum t = bands({});
        t.ordinate = kPercentT;
        for (double& y : t.y) y = 80;
        for (int i = 0; i < 10; ++i) t.y[i] = NAN;
        for (int i = 500; i < 520; ++i) t.y[i] = NAN;
        Processing p;
        p.peaks = true;
        p.smooth = 9;
        QVector<Peak> pk;
        bool picked = false;
        const Spectrum c = process(t, p, &pk, &picked);
        QVERIFY(picked);
        QCOMPARE(pk.size(), 0);
        QVERIFY(std::isnan(c.y[5]) && std::isnan(c.y[510]) && std::abs(c.y[100] - 80) < 1e-9);
        Spectrum a = bands({{1600, 0.5, 15}});
        for (int i = 0; i < a.size(); ++i)
            if (a.x[i] >= 1004 && a.x[i] <= 1012) a.y[i] = NAN;
        Processing r;
        r.normalise = "region";
        r.regionLo = 1005;
        r.regionHi = 1010;
        const Spectrum rc = process(a, r);
        QVERIFY(rc.meta["processing"].toString().contains("too few measured points"));
        QCOMPARE(valueAt(rc, 1600), valueAt(a, 1600));
    }
    void smoothedNoiseIsNotPeaks() {   // the noise is carried through the filter: smoothing does not invent bands
        const Spectrum s = bands({}, 0.01);
        for (int w : {0, 9, 15, 25, 51}) {
            Processing p;
            p.smooth = w;
            p.peaks = true;
            QVector<Peak> pk;
            process(s, p, &pk);
            QVERIFY2(pk.size() <= 1, qPrintable(QString("window %1: %2 peaks").arg(w).arg(pk.size())));
        }
        Processing d;   // nor a 2nd derivative
        d.derivative = 2;
        d.peaks = true;
        QVector<Peak> pk;
        process(s, d, &pk);
        QVERIFY2(pk.size() <= 1, qPrintable(QString::number(pk.size())));
    }
    void peakHeightsAreTheCurves() {
        Spectrum s = bands({{1600, 0.5, 3}}, 0.0005);
        Processing p;
        p.peaks = true;
        QVector<Peak> pk;
        const Spectrum c = process(s, p, &pk);
        QCOMPARE(pk.size(), 1);
        double top = -1;
        for (double y : c.y) top = std::max(top, y);
        QVERIFY2(std::abs(pk[0].y - top) < 0.002, qPrintable(QString("%1 %2").arg(pk[0].y).arg(top)));
    }
    void prominenceIsFast() {   // 100 000 points with equal, widely spaced peaks
        QVector<double> x, y;
        for (int i = 0; i < 100000; ++i) {
            x << 100000 - i;
            y << ((i % 1000) == 500 ? 1.0 : 0.0);
        }
        QElapsedTimer t;
        t.start();
        const QVector<Peak> pk = sig::pickPeaks(x, y, 5, false, 0.01, false);
        QCOMPARE(pk.size(), 100);
        QVERIFY2(t.elapsed() < 2000, qPrintable(QString::number(t.elapsed())));
    }
    // A. Savitzky, M. J. E. Golay, Anal. Chem. 36, 1627 (1964) (5 points, quadratic): smoothing
    // (-3, 12, 17, 12, -3)/35, 1st derivative (-2, -1, 0, 1, 2)/10, 2nd derivative (2, -1, -2, -1, 2)/7, per point
    void savgolPublishedTables() {
        const QVector<double> s = sig::savgolCoefficients(5, 2, 0), d1 = sig::savgolCoefficients(5, 2, 1),
                              d2 = sig::savgolCoefficients(5, 2, 2);
        const double es[5] = {-3, 12, 17, 12, -3}, e1[5] = {-2, -1, 0, 1, 2}, e2[5] = {2, -1, -2, -1, 2};
        QCOMPARE(s.size(), 5);
        for (int j = 0; j < 5; ++j) {
            QVERIFY2(std::abs(s[j] - es[j] / 35) < 1e-12, qPrintable(QString::number(s[j])));
            QVERIFY2(std::abs(d1[j] - e1[j] / 10) < 1e-12, qPrintable(QString::number(d1[j])));
            QVERIFY2(std::abs(d2[j] - e2[j] / 7) < 1e-12, qPrintable(QString::number(d2[j])));
        }
        // white noise through the filter: sigma times the coefficients' root sum of squares (sqrt(17/35) = 0.697)
        double q = 0;
        for (double c : s) q += c * c;
        QVERIFY(std::abs(std::sqrt(q) - std::sqrt(17.0 / 35)) < 1e-12);
    }
    void orders() {   // 2 and 3 smooth alike (symmetric window); 4 differs
        QCOMPARE(sig::savgolCoefficients(9, 2), sig::savgolCoefficients(9, 3));
        QVERIFY(sig::savgolCoefficients(9, 4) != sig::savgolCoefficients(9, 2));
        Processing p;
        QString e;
        QVERIFY(Processing::fromJson({{"order", 4}}, &p, &e));
        QVERIFY(!Processing::fromJson({{"order", 5}}, &p, &e));
    }
    void shortSpectra() {
        Spectrum s;
        s.ordinate = kAbs;
        for (int i = 0; i < 6; ++i) { s.x << 1000 - i; s.y << 0.1 * (i + 1); }
        Processing p;
        p.normalise = "max";
        QVERIFY(std::abs(process(s, p).y.last() - 1) < 1e-12);
        s.x << 994;
        s.y << 0.7;
        p.smooth = 25;
        const Spectrum c = process(s, p);
        QVERIFY(c.meta["processing"].toString().contains("smoothing skipped (fewer than 25 points)"));
    }
    void strictSettings() {
        Processing p;
        p.smooth = 9;
        p.derivative = 1;
        p.peaks = true;
        QString e;
        for (const QJsonObject& bad : {QJsonObject{{"derivative", 1.5}}, QJsonObject{{"smooth", 5.5}}, QJsonObject{{"peaks", "treu"}},
                                       QJsonObject{{"peaks", 1}}, QJsonObject{{"derivative", "2nd"}}, QJsonObject{{"smooth", 1e20}},
                                       QJsonObject{{"normalise", 3}}, QJsonObject{{"snr", "lots"}}})
            QVERIFY2(!Processing::fromJson(bad, &p, &e), qPrintable(QJsonDocument(bad).toJson()));
        QCOMPARE(p.smooth, 9);
        QCOMPARE(p.derivative, 1);
        QVERIFY(p.peaks);
    }
    void processedFilesStayProcessed() {   // a derivative saved and opened again is not absorbance
        QTemporaryDir dir;
        Processing p;
        p.derivative = 1;
        const Spectrum d = process(bands({{1600, 0.5, 15}}), p);
        for (const char* ext : {"/d.csv", "/d.jdx"}) {
            QString e;
            QVERIFY(saveSpectrumFile(d, dir.path() + ext, &e));
            Spectrum r;
            QVERIFY2(readSpectrumFile(dir.path() + ext, &r, &e), qPrintable(e));
            QCOMPARE(r.ordinate, kProcessed);
            QCOMPARE(r.meta["y_label"].toString(), QString("dA/d(cm⁻¹)"));
            QVERIFY(r.meta["processing"].toString().contains("1st derivative"));
            QCOMPARE(process(r, p).y, r.y);   // never processed again
        }
        Processing sm;   // smoothing alone: still absorbance
        sm.smooth = 9;
        QString e;
        QVERIFY(saveSpectrumFile(process(bands({{1600, 0.5, 15}}), sm), dir.path() + "/s.jdx", &e));
        Spectrum r;
        QVERIFY(readSpectrumFile(dir.path() + "/s.jdx", &r, &e));
        QCOMPARE(r.ordinate, kAbs);
    }
    void session() {   // through the simulator: the result, compare and saved files carry the processing
        QTemporaryDir dir;
        Session s(dir.path());
        s.setSimTimeScale(0.02);
        s.setPollInterval(0);
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", "sim"}})["ok"].toBool());
        QVERIFY(s.waitIdle(20000));
        s.handle({{"cmd", "background"}});
        QVERIFY(s.waitIdle(30000));
        s.handle({{"cmd", "sim"}, {"sample", true}});
        s.handle({{"cmd", "measure"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(s.state()["last_ok"].toBool());
        const Spectrum raw = s.shown();
        QJsonObject r = s.handle({{"cmd", "process"}, {"smooth", 9}, {"normalise", "area"}, {"peaks", true}, {"snr", 20}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        const QJsonObject st = s.state()["processing"].toObject();
        QCOMPARE(st["smooth"].toInt(), 9);
        QCOMPARE(st["normalise"].toString(), QString("area"));
        const QJsonArray pl = st["peak_list"].toArray();
        QVERIFY2(pl.size() >= 3, qPrintable(QString::number(pl.size())));
        bool ps698 = false;   // polystyrene's 698 cm-1 band
        for (const QJsonValue& v : pl) ps698 |= std::abs(v.toObject()["x"].toDouble() - 698) < 4;
        QVERIFY(ps698);
        const Spectrum shown = s.shown();
        QCOMPARE(shown.size(), raw.size());
        QVERIFY(shown.meta["processing"].toString().contains("total area 1"));
        QVERIFY(s.shownRaw().y == raw.y);   // the raw data are kept
        // saved: the header records the steps and the peaks
        const QString f = dir.path() + "/shown.csv";
        QVERIFY(s.handle({{"cmd", "save"}, {"path", f}})["ok"].toBool());
        QFile in(f);
        QVERIFY(in.open(QIODevice::ReadOnly));
        const QByteArray text = in.readAll();
        QVERIFY(text.contains("# processing: smoothing Savitzky-Golay 9 points, order 2; normalised to total area 1; peaks at S/N 20"));
        QVERIFY(text.contains("# peaks: "));
        QVERIFY(text.contains("wavenumber_cm-1,absorbance_area_normalised"));
        QVERIFY(s.handle({{"cmd", "save"}, {"path", dir.path() + "/shown.jdx"}})["ok"].toBool());
        QFile jin(dir.path() + "/shown.jdx");
        QVERIFY(jin.open(QIODevice::ReadOnly));
        const QByteArray jt = jin.readAll();
        QVERIFY(jt.contains("##$PROCESSING=smoothing") && jt.contains("##YUNITS=ARBITRARY UNITS"));
        // a failed peak save changes nothing
        r = s.handle({{"cmd", "process"}, {"clear", true}, {"save_peaks", dir.path() + "/x.csv"}});
        QVERIFY(!r["ok"].toBool());
        QCOMPARE(s.processing().smooth, 9);
        QVERIFY(!s.handle({{"cmd", "process"}, {"derivative", 1.5}})["ok"].toBool());
        QCOMPARE(s.processing().derivative, 0);
        r = s.handle({{"cmd", "process"}, {"save_peaks", dir.path() + "/peaks.csv"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(QFile::exists(dir.path() + "/peaks.csv"));
        // compare: every spectrum processed the same way
        s.handle({{"cmd", "compare"}, {"add", "result"}});
        s.handle({{"cmd", "compare"}, {"add", "result"}});
        QVector<QVector<Peak>> cpk;
        const QVector<Spectrum> c = s.compared(&cpk);
        QCOMPARE(c.size(), 2);
        QCOMPARE(c[0].y, shown.y);
        QCOMPARE(cpk.size(), 2);
        QCOMPARE(cpk[1].size(), pl.size());
        r = s.handle({{"cmd", "process"}, {"save_peaks", dir.path() + "/cmp.csv"}, {"source", "compare"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        {
            QFile cf(dir.path() + "/cmp.csv");
            QVERIFY(cf.open(QIODevice::ReadOnly));
            const QByteArray ct = cf.readAll();
            QVERIFY(ct.contains("spectrum,wavenumber_cm-1,height,height_label,snr\n") && ct.count('\n') >= 2 * pl.size() + 2);
            // the comments come before the table: nothing after the header row starts with #
            QVERIFY(!ct.mid(ct.indexOf("spectrum,wavenumber")).contains("\n#"));
        }
        {   // stacked in the window: the peak heights as they are
            s.handle({{"cmd", "compare"}, {"offset", true}});
            QVector<QVector<Peak>> st, flat;
            s.compared(&st);
            s.compared(&flat, nullptr, false);
            QVERIFY(!st[1].isEmpty());
            QVERIFY(st[1][0].y != flat[1][0].y);
            QCOMPARE(flat[1][0].y, flat[0][0].y);
            s.handle({{"cmd", "compare"}, {"offset", false}});
        }
        // a measurement while processing is on: also _processed.csv
        s.handle({{"cmd", "measure"}, {"name", "film"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(QFile::exists(s.folder() + "/film_001_processed.csv"));
        // 2nd derivative; then clear
        r = s.handle({{"cmd", "process"}, {"derivative", 2}});
        QVERIFY(r["ok"].toBool());
        QCOMPARE(s.shown().meta["y_label"].toString(), QString("d²A/d(cm⁻¹)² · area-normalised"));
        QVERIFY(!s.handle({{"cmd", "process"}, {"derivative", 3}})["ok"].toBool());
        r = s.handle({{"cmd", "process"}, {"clear", true}});
        QVERIFY(r["ok"].toBool());
        QCOMPARE(s.shown().y, s.shownRaw().y);
        QVERIFY(!s.state()["processing"].toObject().contains("peak_list"));
    }
    void reviewOf081() {   // the 0.8.1 review: regions, offsets, short parts, missing values in JCAMP
        Spectrum a = bands({{1600, 0.5, 15}});   // 4000..400
        Processing r;
        r.normalise = "region";
        r.regionLo = 3995;   // 3 points measured, but only 5 of 1005 cm-1
        r.regionHi = 5000;
        QVERIFY(process(a, r).meta["processing"].toString().contains("too few measured points"));
        // an offset is applied when the derivative is not (uneven wavenumbers)
        Spectrum u = a;
        u.x[100] += 0.7;
        Processing o;
        o.normalise = "offset";
        o.regionLo = 3000;
        o.regionHi = 3500;
        o.derivative = 1;
        const Spectrum uo = process(u, o);
        QVERIFY2(uo.meta["processing"].toString().contains("offset: mean"), qPrintable(uo.meta["processing"].toString()));
        QVERIFY(uo.meta["processing"].toString().contains("derivative not applied"));
        // smoothing on uneven wavenumbers: skipped with the reason
        Processing sm;
        sm.smooth = 9;
        QVERIFY(process(u, sm).meta["processing"].toString().contains("smoothing skipped: wavenumbers not evenly spaced"));
        // a part too short for the smoothing is noise as measured: no peaks invented there
        Spectrum nz = bands({{1600, 0.5, 15}}, 0.01);
        for (int i = 1700; i < 1760; ++i) nz.y[i] = NAN;   // leaves 41 points at the end (window 51)
        Processing pk;
        pk.smooth = 51;
        pk.peaks = true;
        QVector<Peak> found;
        process(nz, pk, &found);
        for (const Peak& k : found) QVERIFY2(k.x > 1000, qPrintable(QString::number(k.x)));
        // a derivative's missing values stay missing in JCAMP
        Spectrum g = bands({{1600, 0.5, 15}});
        for (int i = 900; i < 905; ++i) g.y[i] = NAN;
        Processing d;
        d.derivative = 2;
        const Spectrum dg = process(g, d);
        QTemporaryDir dir;
        QString e;
        QVERIFY(saveSpectrumFile(dg, dir.path() + "/d.jdx", &e));
        Spectrum back;
        QVERIFY2(readSpectrumFile(dir.path() + "/d.jdx", &back, &e), qPrintable(e));
        QCOMPARE(back.size(), dg.size());
        int nans = 0;
        for (double y : back.y) nans += std::isnan(y);
        QVERIFY(nans >= 5);
    }

    void resultKeepsItsBackground() {   // a newer background does not become the earlier result's
        QTemporaryDir dir;
        Session s(dir.path());
        s.setSimTimeScale(0.02);
        s.setPollInterval(0);
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", "sim"}})["ok"].toBool());
        QVERIFY(s.waitIdle(20000));
        s.handle({{"cmd", "background"}});
        QVERIFY(s.waitIdle(30000));
        const QString bg1 = s.background().title;
        s.handle({{"cmd", "sim"}, {"sample", true}});
        s.handle({{"cmd", "measure"}, {"name", "film"}});
        QVERIFY(s.waitIdle(30000));
        const Spectrum r1 = s.shown();
        s.handle({{"cmd", "sim"}, {"sample", false}});
        QVERIFY(s.handle({{"cmd", "set"}, {"resolution", 2}})["ok"].toBool());   // another axis
        s.handle({{"cmd", "background"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(s.background().title != bg1);
        QJsonObject r = s.handle({{"cmd", "set"}, {"zero_filling", 4}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        const Spectrum r4 = s.result();
        QCOMPARE(r4.meta["background"].toString(), bg1);
        QVERIFY2(std::abs(r4.size() - 2.0 * r1.size()) <= 2, qPrintable(QString("%1 %2").arg(r4.size()).arg(r1.size())));
        double x1, y1, x4, y4;
        QVERIFY(strongestBand(r1, &x1, &y1, 650, 750) && strongestBand(r4, &x4, &y4, 650, 750));
        QVERIFY2(std::abs(y1 - y4) < 0.1 * y1, qPrintable(QString("%1 %2").arg(y1).arg(y4)));
        // %T of the result: against its own background too
        QVERIFY(s.handle({{"cmd", "set"}, {"ordinate", "%T"}})["ok"].toBool());
        QCOMPARE(s.result().size(), r4.size());
        // a failed set changes nothing
        QVERIFY(!s.handle({{"cmd", "set"}, {"scans", 20}, {"ordinate", "x"}})["ok"].toBool());
        QVERIFY(s.state()["settings"].toObject()["scans"].toInt() != 20);
    }

    void zeroFillingAndApodization() {   // LibreIR's FT settings: the result computed again, nothing measured again
        QTemporaryDir dir;
        Session s(dir.path());
        s.setSimTimeScale(0.02);
        s.setPollInterval(0);
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", "sim"}})["ok"].toBool());
        QVERIFY(s.waitIdle(20000));
        s.handle({{"cmd", "background"}});
        QVERIFY(s.waitIdle(30000));
        s.handle({{"cmd", "sim"}, {"sample", true}});
        s.handle({{"cmd", "measure"}, {"name", "film"}});
        QVERIFY(s.waitIdle(30000));
        const Spectrum a2 = s.shown();
        QCOMPARE(s.state()["calculation"].toObject()["zero_filling"].toInt(), 2);
        QJsonObject r = s.handle({{"cmd", "set"}, {"zero_filling", 4}, {"apodization", "happ-genzel"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        const Spectrum a4 = s.shown();
        QVERIFY2(std::abs(a4.size() - 2.0 * a2.size()) <= 2, qPrintable(QString("%1 %2").arg(a4.size()).arg(a2.size())));
        QCOMPARE(a4.meta["zero_filling"].toInt(), 4);
        QCOMPARE(a4.meta["apodization"].toString(), QString("Happ-Genzel"));
        double x2, y2, x4, y4;
        QVERIFY(strongestBand(a2, &x2, &y2, 650, 750) && strongestBand(a4, &x4, &y4, 650, 750));
        QVERIFY2(std::abs(x2 - x4) < 2, qPrintable(QString("%1 %2").arg(x2).arg(x4)));
        QCOMPARE(s.background().size(), a4.size());
        // a new measurement uses them too, and its files say so
        s.handle({{"cmd", "measure"}, {"name", "film"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(s.state()["last_ok"].toBool());
        QCOMPARE(s.shown().size(), a4.size());
        QFile csv(s.folder() + "/film_002.csv");
        QVERIFY(csv.open(QIODevice::ReadOnly));
        const QByteArray t = csv.readAll();
        QVERIFY(t.contains("# zero_filling: 4") && t.contains("# apodization: Happ-Genzel"));
        // the spectrometer file opened: computed again too
        QVERIFY(s.handle({{"cmd", "open"}, {"path", s.folder() + "/film_002.0"}})["ok"].toBool());
        QCOMPARE(s.shown().meta["zero_filling"].toInt(), 4);
        QVERIFY(s.handle({{"cmd", "set"}, {"zero_filling", 2}, {"apodization", "bh3"}})["ok"].toBool());
        QCOMPARE(s.shown().meta["zero_filling"].toInt(), 2);
        QVERIFY(!s.handle({{"cmd", "set"}, {"zero_filling", 3}})["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "set"}, {"apodization", "cosine"}})["ok"].toBool());
    }
};

QTEST_MAIN(TestProcessing)
#include "test_processing.moc"
