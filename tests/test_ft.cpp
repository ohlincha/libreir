// The FT against synthetic data, and (when the private files are on this machine) against the vendor software's own results.
#include "core/ft.h"
#include "core/specfile.h"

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
        const QString dir = qEnvironmentVariable("LIBREIR_SPEC_FILES",
            QDir::homePath() + "/LibreTap-from-laptop/20261201-laptop-tarballs/x-instruments-laptop-20261201-1159/opus-saved-harry");
        QStringList files;
        for (int i = 1; i <= 7; ++i)
            if (QFile::exists(dir + QStringLiteral("/demo_deleteme.%1").arg(i))) files << dir + QStringLiteral("/demo_deleteme.%1").arg(i);
        if (files.isEmpty()) QSKIP("the private spectrometer files are not on this machine");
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
            }
        }
    }
};

QTEST_MAIN(TestFt)
#include "test_ft.moc"
