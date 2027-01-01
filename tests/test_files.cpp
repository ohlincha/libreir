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
    void jcampTransmittance() {
        // written as a fraction (JCAMP-DX: 1 = 100 %), shown as %T; a nearly opaque spectrum (all below 2 %T) too
        Spectrum s;
        s.ordinate = kPercentT;
        for (int i = 0; i < 50; ++i) { s.x << 4000 - 10 * i; s.y << 0.5 + 0.02 * i; }
        const QByteArray j = toJcamp(s);
        QVERIFY(j.contains("\n4000.0000, 0.005\n"));
        Spectrum r;
        QString e;
        QVERIFY2(parseJcamp(j, &r, &e), qPrintable(e));
        QCOMPARE(r.ordinate, kPercentT);
        QVERIFY(std::abs(r.y[0] - 0.5) < 1e-9 && std::abs(r.y[49] - 1.48) < 1e-9);
        QVERIFY(r.meta["note"].toString().isEmpty());
        // LibreIR up to 0.11.7 wrote percent: read as percent by its ORIGIN, also all below 2 %T
        Spectrum pct = s;   // as 0.11.7 wrote it: percent
        QByteArray old;
        for (const QByteArray& l : j.split('\n')) {
            const int c = l.indexOf(", ");
            old += (c > 0 && !l.startsWith("##") ? l.left(c + 2) + QByteArray::number(l.mid(c + 2).toDouble() * 100, 'g', 8) : l) + "\n";
        }
        old.replace("##ORIGIN=LibreIR " LIBREIR_VERSION, "##ORIGIN=LibreIR 0.11.7");
        Spectrum o;
        QVERIFY2(parseJcamp(old, &o, &e), qPrintable(e));
        for (int i = 0; i < 50; ++i) QVERIFY(std::abs(o.y[i] - s.y[i]) < 1e-9);
        // a new file above 200 %T (not a guess: the version decides)
        Spectrum hi = s;
        for (double& y : hi.y) y += 250;
        Spectrum h;
        QVERIFY2(parseJcamp(toJcamp(hi), &h, &e), qPrintable(e));
        QVERIFY(std::abs(h.y[0] - 250.5) < 1e-9);
        // an origin that only begins like LibreIR's: guessed, with the note
        QByteArray odd = j;
        odd.replace("##ORIGIN=LibreIR " LIBREIR_VERSION, "##ORIGIN=LibreIR 0.11.7-custom");
        Spectrum d;
        QVERIFY2(parseJcamp(odd, &d, &e), qPrintable(e));
        QVERIFY(std::abs(d.y[0] - 0.5) < 1e-9 && d.meta["note"].toString().contains("fraction"));
        // another writer: guessed from the values, and said so
        QByteArray other = "##TITLE=t\n##JCAMP-DX=4.24\n##ORIGIN=other\n##XUNITS=1/CM\n##YUNITS=TRANSMITTANCE\n##XYPOINTS=(XY..XY)\n"
                           "4000, 0.9\n3990, 0.8\n3980, 0.7\n##END=\n";
        Spectrum f;
        QVERIFY2(parseJcamp(other, &f, &e), qPrintable(e));
        QVERIFY(std::abs(f.y[0] - 90) < 1e-9);
        QVERIFY(f.meta["note"].toString().contains("fraction"));
        QVERIFY(f.meta["scale_guessed"].toString().contains("fraction"));   // Compare marks it with a dagger
        QVERIFY(!r.meta.contains("scale_guessed"));
        other.replace("0.9\n", "90\n").replace("0.8\n", "80\n").replace("0.7\n", "70\n");
        QVERIFY2(parseJcamp(other, &f, &e), qPrintable(e));
        QVERIFY(std::abs(f.y[0] - 90) < 1e-9 && f.meta["note"].toString().contains("percent"));
        // the note goes with the spectrum into LibreIR's own file, and comes back
        Spectrum back;
        QVERIFY2(parseJcamp(toJcamp(f), &back, &e), qPrintable(e));
        QVERIFY(back.meta["note"].toString().contains("percent"));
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
