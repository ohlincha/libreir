// The FT against synthetic data, and (when the private files are on this machine) against the vendor software's own results.
#include "core/ft.h"
#include "core/specfile.h"
#include "core/spectrum.h"
#include <random>

#include <QDir>
#include <QtTest>
#include <cmath>

using namespace ir;

class TestFt : public QObject {
    Q_OBJECT
private slots:
    void fftMatchesDft() {
        QVector<cplx> a(64), b;
        for (int i = 0; i < 64; ++i) a[i] = cplx(std::sin(0.3 * i) + 0.1 * i, std::cos(0.7 * i));
        b = a;
        fft(a);
        for (int k = 0; k < 64; ++k) {
            cplx s(0);
            for (int n = 0; n < 64; ++n) s += b[n] * std::polar(1.0, -2 * M_PI * k * n / 64);
            QVERIFY(std::abs(s - a[k]) < 1e-9);
        }
    }

    // zero filling and apodization (LibreIR's own FT): a single line at 1600 cm-1
    static QVector<float> line(int len, double nu, int z = -1) {
        const double lwn = 15799.797586, dx = 1 / (2 * lwn);   // cm per point (half a laser fringe)
        if (z < 0) z = len / 2;
        QVector<float> ifg(len);
        for (int i = 0; i < len; ++i)
            ifg[i] = float(std::exp(-std::pow((i - z) / (20.0 * len), 2)) * std::cos(2 * M_PI * nu * (i - z) * dx));
        return ifg;
    }
    static void peak(const Spectrum& s, double* x, double* fwhm) {
        int m = 0;
        for (int i = 0; i < s.size(); ++i)
            if (s.y[i] > s.y[m]) m = i;
        const double half = s.y[m] / 2;
        auto cross = [&](int dir) {
            int i = m;
            while (i + dir >= 0 && i + dir < s.size() && s.y[i + dir] > half) i += dir;
            const int j = i + dir;
            return s.x[i] + (s.x[j] - s.x[i]) * (s.y[i] - half) / (s.y[i] - s.y[j]);
        };
        double off = 0;   // parabola through the top
        const double den = s.y[m - 1] - 2 * s.y[m] + s.y[m + 1];
        if (den != 0) off = 0.5 * (s.y[m - 1] - s.y[m + 1]) / den;
        *x = s.x[m] + off * (s.x[m + 1] - s.x[m - 1]) / 2;
        *fwhm = std::abs(cross(1) - cross(-1));
    }
    void singleSided() {   // the zero path difference near one end: the window is centred on it, for every window
        const QVector<float> one = line(4000, 1601.3, 150), two = line(2 * 3849 + 1, 1601.3);
        for (const QString& a : FtOptions::apodizations()) {
            FtParams p;
            p.sweeps = 1;
            p.apodization = a;
            p.zeroFill = 8;   // (finely sampled: a boxcar line is about one point wide at ZFF 2, too coarse to measure its width)
            Spectrum s1, s2;
            QString e;
            QVERIFY(singleChannel(one, p, &s1, &e));
            QVERIFY(singleChannel(two, p, &s2, &e));
            QCOMPARE(s1.meta["sweep"].toString(), QString("single-sided"));
            QVERIFY(!s2.meta.contains("sweep"));
            QCOMPARE(s1.meta["fft_points"].toInt(), s2.meta["fft_points"].toInt());
            double x1, w1, x2, w2;
            peak(s1, &x1, &w1);
            peak(s2, &x2, &w2);
            double h1 = 0, h2 = 0;
            for (double y : s1.y) h1 = std::max(h1, y);
            for (double y : s2.y) h2 = std::max(h2, y);
            // the same line: position and height as from the double-sided sweep of the same path difference
            QVERIFY2(std::abs(x1 - 1601.3) < 0.3, qPrintable(a + QString(" %1").arg(x1)));
            // Mertz: the same width as the double-sided sweep (the magnitude made it 1.5-1.7 times wider)
            QCOMPARE(s1.meta["phase_correction"].toString(), QString("Mertz"));
            QVERIFY2(std::abs(w1 / w2 - 1) < 0.02, qPrintable(a + QString(" %1 %2").arg(w1).arg(w2)));
            QVERIFY2(std::abs(h1 / h2 - 1) < 0.02, qPrintable(a + QString(" %1 %2").arg(h1).arg(h2)));
        }
    }

    void singleSidedBackwardAndShort() {
        // a backward sweep (the zero path difference near the end) gives the same line as the forward one
        QVector<float> fwd = line(4000, 1601.3, 150), bwd(fwd.size());
        for (int i = 0; i < fwd.size(); ++i) bwd[i] = fwd[fwd.size() - 1 - i];
        FtParams p;
        p.sweeps = 1;
        Spectrum sf, sb;
        QString e;
        QVERIFY(singleChannel(fwd, p, &sf, &e));
        QVERIFY(singleChannel(bwd, p, &sb, &e));
        QCOMPARE(sb.meta["phase_correction"].toString(), QString("Mertz"));
        QCOMPARE(sf.size(), sb.size());
        double top = 0;
        for (double y : sf.y) top = std::max(top, y);
        for (int i = 0; i < sf.size(); ++i) QVERIFY2(std::abs(sf.y[i] - sb.y[i]) < 1e-6 * top, qPrintable(QString::number(i)));
        // forward and backward in one acquisition (two sweeps): the same again
        QVector<float> both = fwd + bwd;
        p.sweeps = 2;
        Spectrum s2;
        QVERIFY(singleChannel(both, p, &s2, &e));
        for (int i = 0; i < sf.size(); ++i) QVERIFY(std::abs(sf.y[i] - s2.y[i]) < 1e-6 * top);
        // too few points before the zero path difference for a phase: the magnitude, said so
        p.sweeps = 1;
        Spectrum ss;
        QVERIFY(singleChannel(line(4000, 1601.3, 5), p, &ss, &e));
        QCOMPARE(ss.meta["phase_correction"].toString(), QString("power spectrum (magnitude)"));
        // a double-sided sweep keeps the magnitude
        Spectrum sd;
        QVERIFY(singleChannel(line(4000, 1601.3), p, &sd, &e));
        QCOMPARE(sd.meta["phase_correction"].toString(), QString("power spectrum (magnitude)"));
    }

    void singleSidedNarrowBandDepth() {
        // a narrow absorption band (HWHM 2 cm-1) on a flat continuum, 4 cm-1 resolution, 32 cm-1 phase resolution, with a
        // linear phase error (ZPD between two samples) and a slowly changing one (as from the beam splitter): the
        // single-sided band depth as the double-sided one, 0.457 (the real part without the phase correction: 0.77)
        const double lwn = 15799.797586, dx = 1 / (2 * lwn);
        const int after = int(std::lround(0.9 / (4 * dx))), before = int(std::lround(0.9 / (32 * dx)));   // 1/(res) path
        auto ifgOf = [&](int from, int to) {
            QVector<float> v;
            for (int i = from; i <= to; ++i) {
                const double x = (i + 0.3) * dx;   // (ZPD 0.3 of a point before sample 0)
                double y = 0;
                for (double nu = 1000; nu <= 3000; nu += 1) {   // continuum 1000-3000 minus a Lorentzian at 2000.5
                    const double t = 1 - 0.5 / (1 + std::pow((nu - 2000.5) / 2, 2));
                    y += t * std::cos(2 * M_PI * nu * x + 0.8 + 0.002 * (nu - 2000));
                }
                v << float(y);
            }
            return v;
        };
        FtParams p;
        p.sweeps = 1;
        p.apodization = "boxcar";
        p.phaseResolution = 32;
        p.low = 1500;
        p.high = 2500;
        Spectrum s1, s2;
        QString e;
        QVERIFY(singleChannel(ifgOf(-before, after), p, &s1, &e));
        QVERIFY(singleChannel(ifgOf(-after, after), p, &s2, &e));
        auto depth = [](const Spectrum& s) {
            double lo = 1e300, cont = 0;
            int n = 0;
            for (int i = 0; i < s.size(); ++i) {
                if (std::abs(s.x[i] - 2000.5) < 10) lo = std::min(lo, s.y[i]);
                if (std::abs(s.x[i] - 1750) < 100) cont += s.y[i], ++n;
            }
            return 1 - lo / (cont / n);
        };
        const double d1 = depth(s1), d2 = depth(s2);
        QVERIFY2(std::abs(d1 - d2) < 0.006, qPrintable(QString("%1 %2").arg(d1).arg(d2)));
    }

    void zeroFillingAndApodization() {
        const QVector<float> ifg = line(4000, 1601.3);
        FtParams p;
        p.sweeps = 1;
        Spectrum s2, s4, s1, s8, box, bh4, hg, tri;
        QString e;
        QVERIFY(singleChannel(ifg, p, &s2, &e));
        p.zeroFill = 4;
        QVERIFY(singleChannel(ifg, p, &s4, &e));
        p.zeroFill = 8;
        QVERIFY(singleChannel(ifg, p, &s8, &e));
        p.zeroFill = 1;
        QVERIFY(singleChannel(ifg, p, &s1, &e));
        QVERIFY2(std::abs(s4.size() - 2.0 * s2.size()) <= 2, qPrintable(QString("%1 %2").arg(s4.size()).arg(s2.size())));
        QVERIFY(std::abs(s8.size() - 2.0 * s4.size()) <= 2 && std::abs(2.0 * s1.size() - s2.size()) <= 2);
        QCOMPARE(s4.meta["zero_filling"].toInt(), 4);
        double x2, x4, x8, w2, w4, w8;
        peak(s2, &x2, &w2);
        peak(s4, &x4, &w4);
        peak(s8, &x8, &w8);
        QVERIFY2(std::abs(x4 - 1601.3) < 0.3 && std::abs(x8 - 1601.3) < 0.3 && std::abs(x2 - 1601.3) < 0.6,
                 qPrintable(QString("%1 %2 %3").arg(x2).arg(x4).arg(x8)));
        QVERIFY(std::abs(w4 - w8) < 0.1 * w8);   // the line shape does not change, only its sampling
        p.zeroFill = 4;   // apodization: boxcar narrowest, then triangular / Happ-Genzel, Blackman-Harris widest
        p.apodization = "boxcar";
        QVERIFY(singleChannel(ifg, p, &box, &e));
        p.apodization = "bh4";
        QVERIFY(singleChannel(ifg, p, &bh4, &e));
        p.apodization = "happ-genzel";
        QVERIFY(singleChannel(ifg, p, &hg, &e));
        p.apodization = "triangular";
        QVERIFY(singleChannel(ifg, p, &tri, &e));
        double xb, wb, x4b, w4b, xh, wh, xt, wt;
        peak(box, &xb, &wb);
        peak(bh4, &x4b, &w4b);
        peak(hg, &xh, &wh);
        peak(tri, &xt, &wt);
        // FWHM in units of 1/L (L the optical path difference of the sweep): boxcar 1.21, Happ-Genzel 1.82,
        // triangular 1.77, Blackman-Harris 3-term 2.27, 4-term 2.72
        const double invL = 2 * 15799.797586 / 4000;
        QVERIFY2(std::abs(wb / invL - 1.21) < 0.1, qPrintable(QString::number(wb / invL)));
        QVERIFY2(std::abs(wh / invL - 1.82) < 0.12, qPrintable(QString::number(wh / invL)));
        QVERIFY2(std::abs(wt / invL - 1.77) < 0.12, qPrintable(QString::number(wt / invL)));
        QVERIFY2(std::abs(w4 / invL - 2.27) < 0.15, qPrintable(QString::number(w4 / invL)));
        QVERIFY2(w4b > w4, qPrintable(QString("%1 %2").arg(w4b).arg(w4)));
        for (double x : {xb, x4b, xh, xt}) QVERIFY(std::abs(x - 1601.3) < 0.3);
        // Norton-Beer weak, medium, strong: FWHM 1.2, 1.4, 1.6 times that of boxcar (Naylor & Tahic 2007, Table 1)
        const QStringList nb{"nb-weak", "nb-medium", "nb-strong"};
        for (int k = 0; k < 3; ++k) {
            p.apodization = nb[k];
            Spectrum s;
            QVERIFY(singleChannel(ifg, p, &s, &e));
            double xn, wn;
            peak(s, &xn, &wn);
            QVERIFY2(std::abs(wn / wb - (1.2 + 0.2 * k)) < 0.06, qPrintable(nb[k] + QString(": %1").arg(wn / wb)));
            QVERIFY(std::abs(xn - 1601.3) < 0.3);
            QCOMPARE(s.meta["apodization"].toString(), FtOptions::apodizationName(nb[k]));
        }
        QCOMPARE(box.meta["apodization"].toString(), QString("boxcar (none)"));
        p.apodization = "cosine";
        QVERIFY(!singleChannel(ifg, p, &box, &e));
        p.apodization = "bh3";
        p.zeroFill = 3;
        QVERIFY(!singleChannel(ifg, p, &box, &e));
    }

    // a double-sided sweep with a band at 0 %T and noise: the magnitude leaves the band on a positive floor, Mertz (the
    // user's choice) keeps it at zero; both agree elsewhere; the result names the phase correction and hints at Mertz
    void doubleSidedMertzChoice() {
        const int len = 4096, z = 2050;
        const double lwn = 15799.797586, dx = 1 / (2 * lwn), phi = 0.5;   // a constant phase error, radians
        auto clean = [&](bool band) {
            QVector<double> acc(len, 0.0);
            for (double nu = 600; nu <= 3400; nu += 2) {
                const double t = band ? 1 - std::exp(-std::pow((nu - 2000) / 200, 8)) : 1;
                const double amp = std::exp(-std::pow((nu - 2000) / 900, 2)) * t;
                for (int i = 0; i < len; ++i) acc[i] += amp * std::cos(2 * M_PI * nu * (i - z) * dx + phi);
            }
            return acc;
        };
        const QVector<double> withBand = clean(true), without = clean(false);
        auto noisy = [&](const QVector<double>& acc, double sigma, unsigned seed) {
            std::mt19937 g(seed);
            std::normal_distribution<double> n(0, 1);
            QVector<float> ifg(len);
            for (int i = 0; i < len; ++i) ifg[i] = float(acc[i] + sigma * n(g));
            return ifg;
        };
        auto percentT = [&](const QVector<float>& smp, bool mertz, Spectrum* res) {
            FtParams p;
            p.sweeps = 1;
            p.mertzDoubleSided = mertz;
            p.low = 600, p.high = 3400;
            Spectrum b, s;
            QString e;
            if (!singleChannel(noisy(without, 0, 1), p, &b, &e) || !singleChannel(smp, p, &s, &e)) return false;
            return ratio(s, b, kPercentT, res, &e);
        };
        double inMag = 0, inMz = 0, out = 0;
        int nIn = 0;
        for (unsigned seed = 2; seed < 10; ++seed) {
            const QVector<float> smp = noisy(withBand, 3.0, seed);
            Spectrum mag, mz;
            QVERIFY(percentT(smp, false, &mag));
            QVERIFY(percentT(smp, true, &mz));
            QCOMPARE(mag.meta["phase_correction"].toString(), QString("power spectrum (magnitude)"));
            QCOMPARE(mz.meta["phase_correction"].toString(), QString("Mertz"));
            for (int i = 0; i < mag.size(); ++i) {
                const double d = std::abs(mag.x[i] - 2000);
                if (d < 120) inMag += mag.y[i], inMz += mz.y[i], ++nIn;
                else if (d > 350 && d < 900) out = std::max(out, std::abs(mag.y[i] - mz.y[i]));
            }
            QVERIFY(phaseHint(mag).contains("Mertz"));
            QVERIFY(phaseHint(mz).isEmpty());
            Spectrum a = mag;   // the same in absorbance
            a.ordinate = kAbs;
            for (double& y : a.y) y = y > 0 ? -std::log10(y / 100) : NAN;
            QVERIFY(phaseHint(a).contains("Mertz"));
        }
        {   // a Mertz sample over a magnitude background: refused (measure a new background)
            FtParams p;
            p.sweeps = 1, p.low = 600, p.high = 3400;
            Spectrum b, s, r;
            QString e;
            QVERIFY(singleChannel(noisy(without, 0, 1), p, &b, &e));
            p.mertzDoubleSided = true;
            QVERIFY(singleChannel(noisy(withBand, 3.0, 2), p, &s, &e));
            QVERIFY(!ratio(s, b, kPercentT, &r, &e) && e.contains("new background"));
        }
        inMag /= nIn, inMz /= nIn;
        QVERIFY2(inMag > 0.5 && inMag > 4 * std::abs(inMz), qPrintable(QString("floor: magnitude %1 %T, Mertz %2 %T").arg(inMag).arg(inMz)));
        QVERIFY2(out < 1.0, qPrintable(QString("outside the band they differ by %1 %T").arg(out)));
    }

    void specFileWriteRead() {
        SpecFile f;
        SpecBlock p;
        p.type = specfile::kAcquisition;
        p.isParams = true;
        p.params["NSS"] = 10;
        p.params["RES"] = 4.0;
        p.params["AQM"] = QString("DD");
        SpecBlock d;
        d.type = specfile::kSampleIfg;
        d.data = {1.5f, -2.0f, 3.25f};
        f.blocks = {p, d};
        SpecFile g;
        QString e;
        QVERIFY2(parseSpecFile(writeSpecFile(f), &g, &e), qPrintable(e));
        QCOMPARE(g.param("NSS").toInt(), 10);
        QCOMPARE(g.param("RES").toDouble(), 4.0);
        QCOMPARE(g.param("AQM").toString(), QString("DD"));
        QCOMPARE(*g.data(specfile::kSampleIfg), d.data);
    }

    // Private data (never in the repository): files saved by the vendor software from Harry, with the vendor software's single channel.
    void matchesVendor() {
        const QString dir = qEnvironmentVariable("LIBREIR_SPEC_FILES");   // set locally; empty: skipped
        QStringList files;
        for (int i = 1; i <= 7; ++i)
            if (QFile::exists(dir + QStringLiteral("/demo_deleteme.%1").arg(i))) files << dir + QStringLiteral("/demo_deleteme.%1").arg(i);
        if (dir.isEmpty() || files.isEmpty()) QSKIP("the private spectrometer files are not on this machine");
        for (const QString& path : files) {
            SpecFile f;
            QString e;
            QVERIFY2(readSpecFile(path, &f, &e), qPrintable(e));
            for (auto [ifgType, scType] : {std::pair<quint32, quint32>{specfile::kSampleIfg, specfile::kSampleSc},
                                           {specfile::kBackgroundIfg, specfile::kBackgroundSc}}) {
                const QVector<float>* ifg = f.data(ifgType);
                const QVector<float>* sc = f.data(scType);
                if (!ifg || !sc) continue;
                FtParams p;
                p.laserWavenumber = f.param("LWN").toDouble();
                p.csf = f.param("CSF", ifgType | 0x10).toDouble();
                const double a = f.param("LFQ", specfile::kFt).toDouble(), b = f.param("HFQ", specfile::kFt).toDouble();
                if (a > 0 && b > 0) { p.low = std::min(a, b); p.high = std::max(a, b); }
                Spectrum s;
                QVERIFY2(singleChannel(*ifg, p, &s, &e), qPrintable(e));
                const double fx = f.param("FXV", scType | 0x10).toDouble();
                QCOMPARE(s.size(), sc->size());
                QVERIFY(std::abs(s.x.first() - fx) < 1e-3);
                double maxv = 0, se = 0, me = 0;
                for (float v : *sc) maxv = std::max(maxv, double(std::abs(v)));
                for (int i = 0; i < s.size(); ++i) {
                    const double d = s.y[i] - (*sc)[i];
                    se += d * d;
                    me = std::max(me, std::abs(d));
                }
                const double rms = std::sqrt(se / s.size()) / maxv;
                qInfo().noquote() << QFileInfo(path).fileName() << QString::number(ifgType, 16) << "rms" << rms << "max" << me / maxv;
                QVERIFY2(rms < 5e-4 && me / maxv < 3e-3, qPrintable(QStringLiteral("%1: rms %2").arg(path).arg(rms)));
                // the other calculations against the same result: ZFF 4 and 8 on the shared points (every 2nd / 4th)
                // must agree as closely; other windows show how far they move the single channel (information)
                QStringList other;
                for (int z : {4, 8}) {
                    FtParams q = p;
                    q.zeroFill = z;
                    Spectrum t;
                    QVERIFY2(singleChannel(*ifg, q, &t, &e), qPrintable(e));
                    double sz = 0;
                    int nz = 0;
                    for (int i = 0; i < s.size(); ++i) {
                        const double xi = s.x[i];
                        const int j = int(std::lround((t.x.first() - xi) / (t.x.first() - t.x[1])));
                        if (j < 0 || j >= t.size() || std::abs(t.x[j] - xi) > 1e-6) continue;
                        sz += std::pow(t.y[j] - (*sc)[i], 2);
                        ++nz;
                    }
                    QVERIFY(nz > s.size() / 2);
                    const double rz = std::sqrt(sz / nz) / maxv;
                    other << QStringLiteral("ZFF%1 %2").arg(z).arg(rz, 0, 'g', 3);
                    QVERIFY2(rz < 5e-4, qPrintable(QStringLiteral("%1 ZFF %2: rms %3").arg(path).arg(z).arg(rz)));
                }
                for (const QString& a : FtOptions::apodizations()) {
                    if (a == "bh3") continue;
                    FtParams q = p;
                    q.apodization = a;
                    Spectrum t;
                    QVERIFY2(singleChannel(*ifg, q, &t, &e), qPrintable(e));
                    double sa = 0;
                    for (int i = 0; i < s.size(); ++i) sa += std::pow(t.y[i] - (*sc)[i], 2);
                    other << QStringLiteral("%1 %2").arg(a).arg(std::sqrt(sa / s.size()) / maxv, 0, 'g', 3);
                }
                qInfo().noquote() << "   " << f.param("APF").toString() << "ZFF" << f.param("ZFF").toString() << "|" << other.join(", ");
            }
        }
    }
};

QTEST_MAIN(TestFt)
#include "test_ft.moc"
