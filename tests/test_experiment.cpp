// Experiment files (.xpm) read as methods: the bench's codes from the names the vendor software stores, values the
// bench does not offer left out. Synthetic files with the parameters of real ones (Harry's and Sally's, 2026-12-08);
// LIBREIR_XPM_DIR=<folder> also reads every real file there (private, not in the repository).
#include "core/experiment.h"
#include "core/specfile.h"

#include <QDir>
#include <QtTest>

using namespace ir;

static QByteArray xpm(const QMap<QString, QVariant>& acq, const QMap<QString, QVariant>& optics,
                      const QMap<QString, QVariant>& ft, const QString& sample) {
    SpecFile f;
    auto block = [&](quint32 type, const QMap<QString, QVariant>& p) {
        SpecBlock b;
        b.type = type;
        b.isParams = true;
        b.params = p;
        f.blocks.append(b);
    };
    block(0xa0, {{"EXP", "x.xpm"}, {"NAM", sample}});
    block(0x40, ft);
    block(0x30, acq);
    block(0x60, optics);
    return writeSpecFile(f);
}

class TestExperiment : public QObject {
    Q_OBJECT
private slots:
    void harrysFile() {   // Andras_ATR_Demo.xpm's values
        const QByteArray b = xpm({{"AQM", "DD"}, {"DEL", 0}, {"DLY", 0}, {"HFW", 8000.0}, {"LFW", 0.0}, {"NSS", 50},
                                  {"RES", 4.0}, {"RGN", "-1"}, {"SGN", "1"}, {"SOT", "0"}, {"MIN", 1.0}, {"REP", 10}},
                                 {{"APT", "8 mm"}, {"BMS", "KBr"}, {"DTC", "RT-DLaTGS [Internal Pos.1]"}, {"HPF", "1"},
                                  {"LPF", "10.0"}, {"OPF", "Open"}, {"PGN", "3"}, {"RDX", "0"}, {"SON", "Off"},
                                  {"SRC", "MIR"}, {"VEL", "10.0"}},
                                 {{"HFQ", 550.0}, {"LFQ", 4000.0}, {"PHR", 32.0}}, "demo_acetone");
        Method m;
        QStringList left;
        QString e;
        QVERIFY2(experimentToMethod(b, "Andras_ATR_Demo", harry::allowedChoices(), &m, &left, &e), qPrintable(e));
        QVERIFY2(left.isEmpty(), qPrintable(left.join(", ")));
        const QJsonObject s = m.settings;
        QCOMPARE(s["resolution"].toDouble(), 4.0);
        QCOMPARE(s["scans"].toInt(), 50);
        QVERIFY(!s.contains("minutes"));
        QVERIFY(!s.contains("repeat"));   // repeats are the operator's choice per run
        QCOMPARE(s["aperture_um"].toInt(), 8000);
        QCOMPARE(s["source"].toInt(), 103);
        QCOMPARE(s["detector"].toInt(), 0x4020);
        QCOMPARE(s["filter"].toInt(), 1);
        QCOMPARE(s["trigger"].toInt(), 0);
        QCOMPARE(s["gain_sample"].toInt(), 1);
        QCOMPARE(s["gain_background"].toInt(), -1);
        QCOMPARE(s["preamp_sample"].toInt(), 3);
        QCOMPARE(s["velocity"].toString(), QStringLiteral("10.0"));
        QCOMPARE(s["low"].toDouble(), 550.0);
        QCOMPARE(s["high"].toDouble(), 4000.0);
        QVERIFY(m.note.contains("demo_acetone"));
        QVERIFY(!s.contains("zero_filling") && !s.contains("apodization"));   // not in this file: LibreIR's defaults
        QString why;
        QVERIFY2(harry::validate(ScanSettings::fromJson(s, ScanSettings()), &why), qPrintable(why));
    }

    void calculation() {   // ZFF and APF: B3 (the only code seen in the files) is LibreIR's bh3; others left out
        Method m;
        QStringList left;
        QString e;
        QVERIFY(experimentToMethod(xpm({{"NSS", 16}, {"RES", 4.0}}, {}, {{"ZFF", "4"}, {"APF", "B3"}}, "x"), "a",
                                   harry::allowedChoices(), &m, &left, &e));
        QVERIFY2(left.isEmpty(), qPrintable(left.join(", ")));
        QCOMPARE(m.settings["zero_filling"].toInt(), 4);
        QCOMPARE(m.settings["apodization"].toString(), QString("bh3"));
        QVERIFY(experimentToMethod(xpm({{"NSS", 16}, {"RES", 4.0}}, {}, {{"ZFF", "16"}, {"APF", "NG"}}, "x"), "b",
                                   harry::allowedChoices(), &m, &left, &e));
        QVERIFY(!m.settings.contains("zero_filling") && !m.settings.contains("apodization"));
        QCOMPARE(left, QStringList({"zero filling 16", "apodization NG"}));
    }

    void otherInstrumentLeftOut() {   // Sally's DTGS.XPM: another bench's detector, aperture, velocity
        const QByteArray b = xpm({{"AQM", "DD"}, {"NSS", 6}, {"RES", 4.0}, {"SOT", "1"}, {"MIN", 2.0}},
                                 {{"APT", "12 mm"}, {"BMS", "KBr"}, {"DTC", "DTGS"}, {"LPF", "1"}, {"SRC", "MIR-Source"},
                                  {"VEL", "6"}},
                                 {{"HFQ", 370.0}, {"LFQ", 7500.0}, {"PHR", 32.0}}, "Sensitivity");
        Method m;
        QStringList left;
        QString e;
        QVERIFY(experimentToMethod(b, "DTGS", harry::allowedChoices(), &m, &left, &e));
        QCOMPARE(m.settings["minutes"].toDouble(), 2.0);
        QCOMPARE(m.settings["beamsplitter"].toInt(), 1);
        for (const char* k : {"aperture_um", "detector", "low_pass", "source", "velocity"}) QVERIFY2(!m.settings.contains(k), k);
        QCOMPARE(left.size(), 5);
        QVERIFY(left.contains("detector DTGS"));
    }

    void notAnExperiment() {
        Method m;
        QString e;
        QVERIFY(!experimentToMethod("hello", "x", harry::allowedChoices(), &m, nullptr, &e));
        SpecFile f;
        SpecBlock b;
        b.type = 0x0807;
        b.data = {1, 2, 3};
        f.blocks.append(b);
        QVERIFY(!experimentToMethod(writeSpecFile(f), "x", harry::allowedChoices(), &m, nullptr, &e));
        QVERIFY(isExperimentFile("a/B.XPM") && !isExperimentFile("a.json"));
    }

    void realFiles() {
        const QString dir = qEnvironmentVariable("LIBREIR_XPM_DIR");
        if (dir.isEmpty()) QSKIP("LIBREIR_XPM_DIR not set");
        int n = 0;
        QDirIterator it(dir, {"*.xpm", "*.XPM"}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString p = it.next();
            Method m;
            QStringList left;
            QString e;
            QVERIFY2(readExperimentFile(p, harry::allowedChoices(), &m, &left, &e), qPrintable(p + ": " + e));
            QString why;
            QVERIFY2(harry::validate(ScanSettings::fromJson(m.settings, ScanSettings()), &why), qPrintable(p + ": " + why));
            qInfo("%s: %d settings; left out: %s", qPrintable(QFileInfo(p).fileName()), int(m.settings.size()),
                  qPrintable(left.join(", ")));
            ++n;
        }
        QVERIFY(n > 0);
    }
};

QTEST_GUILESS_MAIN(TestExperiment)
#include "test_experiment.moc"
