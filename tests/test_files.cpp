// Reading spectra: JCAMP-DX (our own files and compressed X++(Y..Y)), the vendor software's single channels.
#include "core/specfile.h"
#include "core/spectrum.h"

#include <QtTest>
#include <cmath>

using namespace ir;

class TestFiles : public QObject {
    Q_OBJECT
private slots:
    // a file whose result was saved as transmittance (1 = 100 %), next to its single channels
    void transmittance() {
        SpecFile f;
        SpecBlock t, tp, sc, scp;
        t.type = specfile::kTransmittance;
        t.data = {0.5f, 0.25f, 1.0f};
        tp.type = specfile::kTransmittance | 0x10;
        sc.type = specfile::kSampleSc;
        sc.data = {3.0f, 3.0f, 3.0f};
        scp.type = specfile::kSampleSc | 0x10;
        tp.isParams = scp.isParams = true;
        tp.params = scp.params = {{"NPT", 3}, {"FXV", 4000.0}, {"LXV", 2000.0}};
        f.blocks = {sc, scp, t, tp};
        Spectrum s;
        QString e;
        QVERIFY2(specFileSpectrum(writeSpecFile(f), "x.0", &s, &e), qPrintable(e));
        QCOMPARE(s.ordinate, kPercentT);
        QCOMPARE(s.y[1], 25.0);
        QCOMPARE(s.x[1], 3000.0);
    }
    void jcampRoundTrip() {
        Spectrum s;
        s.ordinate = kAbs;
        s.title = "film";
        for (int i = 0; i < 50; ++i) { s.x << 4000 - 10 * i; s.y << 0.01 * i; }
        Spectrum r;
        QString e;
        QVERIFY2(parseJcamp(toJcamp(s), &r, &e), qPrintable(e));
        QCOMPARE(r.size(), 50);
        QCOMPARE(r.ordinate, kAbs);
        QCOMPARE(r.title, QString("film"));
        QVERIFY(std::abs(r.y[49] - 0.49) < 1e-9 && std::abs(r.x[49] - 3510) < 1e-9);
    }
    void jcampCompressed() {   // SQZ, DIF, DUP and the Y check at the start of the next line
        const QByteArray j = "##TITLE=t\n##JCAMP-DX=5.01\n##XUNITS=1/CM\n##YUNITS=TRANSMITTANCE\n##XFACTOR=1\n"
                             "##YFACTOR=0.01\n##FIRSTX=4000\n##LASTX=3988\n##NPOINTS=7\n##XYDATA=(X++(Y..Y))\n"
                             "4000 A0K%TLm\n3990 A1J\n##END=\n";
        Spectrum r;
        QString e;
        QVERIFY2(parseJcamp(j, &r, &e), qPrintable(e));
        const QVector<double> want{10, 12, 12, 12, 15, 11, 12};   // * 0.01 = fractions -> % (x100)
        QCOMPARE(r.size(), 7);
        for (int i = 0; i < 7; ++i) QVERIFY(std::abs(r.y[i] - want[i]) < 1e-9);
        QCOMPARE(r.ordinate, kPercentT);
        QVERIFY(std::abs(r.x[6] - 3988) < 1e-9);
    }
    void jcampAffnWithExponents() {
        const QByteArray j = "##TITLE=t\n##YUNITS=ABSORBANCE\n##FIRSTX=1000\n##LASTX=997\n##NPOINTS=4\n"
                             "##XYDATA=(X++(Y..Y))\n1000 1.5E-02 -2.0E-03 3 4\n##END=\n";
        Spectrum r;
        QString e;
        QVERIFY2(parseJcamp(j, &r, &e), qPrintable(e));
        QCOMPARE(r.size(), 4);
        QVERIFY(std::abs(r.y[0] - 0.015) < 1e-12 && std::abs(r.y[1] + 0.002) < 1e-12 && r.y[3] == 4);
    }
    void specFileSingleChannelOnly() {
        SpecFile f;
        SpecBlock p;
        p.type = specfile::kSampleSc | 0x10;
        p.isParams = true;
        p.params = {{"NPT", 3}, {"FXV", 4000.0}, {"LXV", 400.0}};
        SpecBlock d;
        d.type = specfile::kSampleSc;
        d.data = {1, 2, 3};
        f.blocks = {p, d};
        const QString path = QDir::temp().filePath("libreir_test_sc.0");
        QFile out(path);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(writeSpecFile(f));
        out.close();
        Spectrum s;
        QString e;
        QVERIFY2(readSpectrumFile(path, &s, &e), qPrintable(e));
        QCOMPARE(s.ordinate, kSingleChannel);
        QCOMPARE(s.size(), 3);
        QFile::remove(path);
    }
};

QTEST_MAIN(TestFiles)
#include "test_files.moc"
