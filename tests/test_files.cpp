#include <QFile>
#include <QDir>
// Reading spectra: JCAMP-DX (our own files and compressed X++(Y..Y)), the vendor software's single channels.
#include "core/specfile.h"
#include "core/spectrum.h"
#include "core/usage.h"
#include "core/session.h"

#include <QStringEncoder>
#include <QTemporaryDir>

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
    // a CSV with several data columns: each its own spectrum, in the first one's quantity; SD left out; %T converted;
    // another quantity listed, not shown
    void severalColumns() {
        QTemporaryDir d;
        const QString path = d.filePath("mix.csv");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("wavenumber_cm-1,Absorbance,SD,Film B (%T),Reflectance\n"
                "4000,0.10,0.01,10,50\n3990,0.20,0.01,100,51\n3980,0.30,0.02,0,52\n3970,0.40,0.02,1,53\n");
        f.close();
        OpenedSpectra o;
        QString e;
        QVERIFY2(openSpectra(path, &o, &e), qPrintable(e));
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[0].title, QString("Absorbance"));
        QCOMPARE(o.shown[0].ordinate, kAbs);
        QCOMPARE(o.shown[1].title, QString("Film B (%T)"));
        QCOMPARE(o.shown[1].ordinate, kAbs);
        QCOMPARE(o.shown[1].size(), 3);   // %T 0: no absorbance, left out
        QVERIFY(std::abs(o.shown[1].y[0] - 1.0) < 1e-12 && std::abs(o.shown[1].y[1]) < 1e-12 && std::abs(o.shown[1].y[2] - 2.0) < 1e-12);
        QCOMPARE(o.listed, QStringList{"Reflectance (reflectance)"});
        QCOMPARE(o.message, QString("Opened 3 spectra from mix.csv, 2 shown."));
        const QString t = o.text();
        QVERIFY2(t.contains("Left out, not spectra: SD.") && t.contains("Converted to absorbance (A = 2 − log10 %T): Film B (%T).") &&
                 t.contains("Left out (%T ≤ 0 has no absorbance): 1 point of Film B (%T).") &&
                 t.contains("Listed, not shown (one plot, one quantity: absorbance): Reflectance (reflectance)."), qPrintable(t));
        QCOMPARE(displayName(o.shown[1]), QString("Film B (%T) (mix.csv)"));
        // the first column %T: absorbance converted into it
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("cm-1;%T;A\n4000;50;1\n3990;25;2\n");
        f.close();
        QVERIFY2(openSpectra(path, &o, &e), qPrintable(e));
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[1].ordinate, kPercentT);
        QVERIFY(std::abs(o.shown[1].y[0] - 10) < 1e-9 && std::abs(o.shown[1].y[1] - 1) < 1e-9);
        QVERIFY(o.text().contains("Converted to %T"));
        // two columns only: one spectrum, nothing said; readCsv keeps the first of several
        QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("wavenumber,absorbance\n4000,0.1\n3990,0.2\n");
        f.close();
        QVERIFY2(openSpectra(path, &o, &e), qPrintable(e));
        QCOMPARE(o.shown.size(), 1);
        QVERIFY(o.text().isEmpty());
        QCOMPARE(o.shown[0].title, QString("mix"));
    }
    static OpenedSpectra opened(QTemporaryDir& d, const QByteArray& text, const QString& into = QString()) {
        OpenedSpectra o;
        QString e;
        const bool ok = openSpectra(put(d, "mix.csv", text), &o, &e, nullptr, into);
        if (!ok) qWarning() << e;
        return o;
    }
    static bool same9(double a, double b) { return std::abs(a - b) < 1e-9; }
    // codex 01-02 (2): an uncertainty column is never the axis; the columns after it keep the wavenumbers
    void uncertaintyIsNoAxis() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "cm-1,A,SD (cm-1),B\n4000,0.1,0.01,0.2\n3990,0.2,0.02,0.3\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[1].title, QString("B"));
        QVERIFY(same9(o.shown[1].x[0], 4000) && same9(o.shown[1].x[1], 3990));
        QVERIFY2(o.text().contains("Left out, not spectra: SD (cm-1)."), qPrintable(o.text()));
        // an SD column first: the axis is the first column that is one
        const OpenedSpectra p = opened(d, "SD,cm-1,A\n0.01,4000,0.1\n0.02,3990,0.2\n");
        QCOMPARE(p.shown.size(), 1);
        QVERIFY(same9(p.shown[0].x[0], 4000) && same9(p.shown[0].y[1], 0.2));
    }
    // codex 01-02 (4): quoted headings keep their commas, doubled quotes and line breaks, and their unit
    void quotedHeadings() {
        QTemporaryDir d;
        OpenedSpectra o = opened(d, "cm-1,A,\"film, dry (%T)\"\n4000,0.1,10\n3990,0.2,100\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[1].title, QString("film, dry (%T)"));
        QVERIFY(same9(o.shown[1].y[0], 1) && same9(o.shown[1].y[1], 0));
        o = opened(d, "cm-1,A,\"film \"\"x\"\"\nsecond line (%T)\"\n4000,0.1,10\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[1].title, QString("film \"x\"\nsecond line (%T)"));
        QVERIFY(same9(o.shown[1].y[0], 1));
        // written and read again: a title with a line break, a heading with a comma
        Spectrum s;
        s.title = "two\nlines, \"quoted\"";
        s.meta["y_column"] = "film, dry (A)";
        s.x = {4000, 3990};
        s.y = {0.1, 0.2};
        const QByteArray b = toCsv(s);
        QVERIFY2(b.contains("wavenumber_cm-1,\"film, dry (A)\"\n"), b.constData());
        QString e;
        OpenedSpectra r;
        QVERIFY2(openSpectra(put(d, "own.csv", b), &r, &e), qPrintable(e));
        QCOMPARE(r.shown.size(), 1);
        QCOMPARE(r.shown[0].title, s.title);
        QVERIFY(same9(r.shown[0].y[1], 0.2) && r.shown[0].ordinate == kAbs);
        QCOMPARE(csvField("a, \"b\""), QString("\"a, \"\"b\"\"\""));
    }
    // codex 01-02 (5): one reading of units for every column; a column without one takes the first one's quantity only
    // when the first's came from its heading and the values fit
    void columnsWithoutUnit() {
        QTemporaryDir d;
        OpenedSpectra o = opened(d, "cm-1,Film (%T),Film B\n4000,50,25\n3990,40,20\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[1].ordinate, kPercentT);
        QVERIFY(same9(o.shown[1].y[0], 25));
        o = opened(d, "cm-1,Sample,Film B\n4000,0.1,0.2\n3990,0.2,0.3\n");   // the first's unit not said
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.listed, QStringList{"Film B"});
        QVERIFY2(o.text().contains("Listed, not shown (the heading names no absorbance or %T unit): Film B."), qPrintable(o.text()));
        o = opened(d, "cm-1,Absorbance,Film B\n4000,0.1,300\n3990,0.2,310\n");   // 300 is no absorbance
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.listed, QStringList{"Film B"});
    }
    // codex 01-02 (6): other physical quantities are listed, never plotted as absorbance
    void otherQuantitiesListed() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "cm-1,Absorbance,Temperature (K),Wavelength (nm)\n4000,0.1,300,2500\n3990,0.2,301,2506\n");
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.shown[0].title, QString("Absorbance"));
        QCOMPARE(o.listed, (QStringList{"Temperature (K)", "Wavelength (nm)"}));
        QVERIFY2(o.text().contains("Listed, not shown (not a spectrum's quantity): Temperature (K), Wavelength (nm)."), qPrintable(o.text()));
    }
    // codex 01-02 (7): two reflectance spectra of different films are one quantity
    void reflectanceOfTwoFilms() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "cm-1,Film 1 Reflectance,Film 2 Reflectance\n4000,0.1,0.2\n3990,0.2,0.3\n");
        QCOMPARE(o.shown.size(), 2);
        QVERIFY(o.listed.isEmpty());
        QVERIFY(same9(o.shown[1].y[0], 0.2));
    }
    // codex 01-02 (8): a spectrum with no point left after the conversion is listed, not shown
    void nothingLeftIsListed() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "cm-1,A,%T\n4000,0.1,0\n3990,0.2,\n");
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.listed, QStringList{"%T (%T)"});
        const QString t = o.text();
        QVERIFY2(t.contains("Left out (%T ≤ 0 has no absorbance): 1 point of %T.") &&
                 t.contains("Listed, not shown (no point converts to absorbance): %T (%T)."), qPrintable(t));
    }
    // codex 01-02 (1): a comparison's unit is the one after the name, never a "(%T)" inside the title
    void comparisonUnitIsAuthoritative() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "# LibreIR 0.11.11 comparison\nA (mix.csv) cm-1,A (mix.csv) A,Film (%T) (mix.csv) cm-1,Film (%T) (mix.csv) A\n"
                                          "4000,0.1,4000,1\n3990,0.2,3990,0.5\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[1].title, QString("Film (%T) (mix.csv)"));
        QCOMPARE(o.shown[1].ordinate, kAbs);
        QVERIFY(same9(o.shown[1].y[0], 1) && same9(o.shown[1].y[1], 0.5));
        QVERIFY(o.notes.isEmpty());
    }
    // codex 01-02 (3): one conversion, in openSpectra: into the window's ordinate when given
    void openedIntoTheWindowsOrdinate() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "cm-1,%T,A\n4000,50,1\n3990,10,2\n", kAbs);
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[0].ordinate, kAbs);
        QVERIFY(std::abs(o.shown[0].y[0] - (2 - std::log10(50.0))) < 1e-12 && same9(o.shown[0].y[1], 1));
        QVERIFY(same9(o.shown[1].y[0], 1));
        QVERIFY2(o.text().contains("Converted to absorbance (A = 2 − log10 %T): %T."), qPrintable(o.text()));
    }
    // agy 01-02 (1): a heading of underscores only has no words and no unit
    void underscoreHeading() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "cm-1,_\n4000,0.5\n3990,0.4\n");
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.shown[0].ordinate, kAbs);
        QCOMPARE(opened(d, "cm-1,A,___\n4000,0.5,0.1\n3990,0.4,0.2\n").shown.size(), 2);   // no unit: the first one's
    }
    // agy 01-02 (2): an inch mark in a text line above the table never takes the numbers with it
    void inchMarkInPreamble() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "Sample: 2\" Si wafer\nWavenumber (cm-1),Absorbance\n4000,0.5\n3996,0.4\n");
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.shown[0].size(), 2);
        QVERIFY(same9(o.shown[0].y[1], 0.4));
        // a vendor file read exactly as before: the preamble, then the heading, then the numbers
        Spectrum s = csv(d, "Title,\"2\" window\nResolution,4\nWavenumber (cm-1),%T\n4000,90\n3996,80\n");
        QCOMPARE(s.size(), 2);
        QCOMPARE(s.ordinate, kPercentT);
        QVERIFY(same9(s.y[1], 80));
        s = csv(d, "\"unclosed heading\nwavenumber,absorbance\n4000,0.5\n3996,0.4\n");   // a quote opened, never closed
        QCOMPARE(s.size(), 2);
        QCOMPARE(s.ordinate, kAbs);
    }
    // agy 01-02 (3): an SD or label column first, empty or text on the first row: the rows are data, the heading stays
    void textOrEmptyFirstCell() {
        QTemporaryDir d;
        OpenedSpectra o = opened(d, "SD,cm-1,Film A\n,4000,0.5\n0.01,3996,0.4\n");
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.shown[0].size(), 2);
        QVERIFY(same9(o.shown[0].x[0], 4000) && same9(o.shown[0].y[0], 0.5));
        QVERIFY2(o.text().contains("Left out, not spectra: SD."), qPrintable(o.text()));
        o = opened(d, "Point,cm-1,Film A\np1,4000,0.5\np2,3996,0.4\n");
        QVERIFY(!o.shown.isEmpty());
        QCOMPARE(o.shown[0].size(), 2);
        QVERIFY(same9(o.shown[0].y[1], 0.4));
        o = opened(d, "Err,X,Film A\n,4000,0.5\n,3996,0.4\n");   // no axis named: a row of numbers under the heading
        QVERIFY(!o.shown.isEmpty());
        QVERIFY(same9(o.shown[0].x[1], 3996) && same9(o.shown[0].y[1], 0.4));
    }
    // agy 01-02 (4), (5): a comparison's title may say "4 cm-1" or "std": only the unit after it is read
    void comparisonTitlesWithUnitWords() {
        QTemporaryDir d;
        OpenedSpectra o = opened(d, "# LibreIR 1.0 comparison\nPolystyrene 4 cm-1 cm-1,Polystyrene 4 cm-1 A,Polystyrene 2 cm-1 cm-1,Polystyrene 2 cm-1 A\n"
                                    "4000,0.1,4000,0.2\n3990,0.2,3990,0.3\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[0].title, QString("Polystyrene 4 cm-1"));
        QCOMPARE(o.shown[1].title, QString("Polystyrene 2 cm-1"));
        QVERIFY(same9(o.shown[1].y[1], 0.3));
        o = opened(d, "# LibreIR 1.0 comparison\nPolystyrene std cm-1,Polystyrene std A,Sample cm-1,Sample A\n4000,0.1,4000,0.2\n3990,0.2,3990,0.3\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[0].title, QString("Polystyrene std"));
        QVERIFY(same9(o.shown[0].y[0], 0.1));
        QVERIFY2(o.notes.isEmpty(), qPrintable(o.text()));
    }
    // agy 01-02 (6): "%T(sample)" and the other forms read before are %T
    void legacyTransmittanceHeadings() {
        QTemporaryDir d;
        for (const char* h : {"%T(sample)", "%T", "T%", "%T sample", "%t(film 1)", "transmittance_percent", "Transmittance (%)"}) {
            const Spectrum s = csv(d, QByteArray("cm-1,") + h + "\n4000,95.0\n3996,94.0\n");
            QVERIFY2(s.ordinate == kPercentT, h);
            QVERIFY2(same9(s.y[0], 95), h);
        }
        for (const char* h : {"%R(sample)", "R%"}) QVERIFY2(csv(d, QByteArray("cm-1,") + h + "\n4000,95.0\n3996,94.0\n").ordinate == kProcessed, h);
    }
    // agy 01-02 (7): processed spectra in a comparison keep their label and are shown
    void comparisonProcessedKeepsLabel() {
        QTemporaryDir d;
        OpenedSpectra o = opened(d, "# LibreIR 1.0 comparison\nfilm cm-1,film dA/d(cm-1),ref cm-1,ref A\n4000,0.01,4000,0.2\n3990,0.02,3990,0.3\n");
        QVERIFY(!o.shown.isEmpty());
        QCOMPARE(o.shown[0].title, QString("film"));
        QCOMPARE(o.shown[0].ordinate, kProcessed);
        QCOMPARE(o.shown[0].meta["y_label"].toString(), QString("dA/d(cm-1)"));
        o = opened(d, "# LibreIR 1.0 comparison\nfilm cm-1,film Absorbance (smoothed),ref cm-1,ref Absorbance (smoothed)\n4000,0.01,4000,0.2\n");
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[1].ordinate, kProcessed);
        QCOMPARE(o.shown[1].meta["y_label"].toString(), QString("Absorbance (smoothed)"));
        QVERIFY2(o.notes.isEmpty(), qPrintable(o.text()));
    }
    // agy 01-02 (8): a wavelength axis stays recorded when the ordinate is converted as well
    void wavelengthProvenanceKept() {
        QTemporaryDir d;
        const OpenedSpectra o = opened(d, "Wavelength (nm),Film (%T)\n2500,50.0\n5000,80.0\n", kAbs);
        QCOMPARE(o.shown.size(), 1);
        QCOMPARE(o.shown[0].ordinate, kAbs);
        QCOMPARE(o.shown[0].meta["converted_from"].toString(), QString("nm"));
        QCOMPARE(o.shown[0].meta["converted_ordinate_from"].toString(), kPercentT);
        QVERIFY(same9(o.shown[0].x[0], 4000));
    }
    // LibreIR's comparison file: each spectrum on its own axis, named as it was
    void comparisonFileReadBack() {
        QTemporaryDir d;
        const QString path = d.filePath("comparison.csv");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("# LibreIR 0.11.11 comparison\nfilm (a.csv) cm-1,film (a.csv) A,film (b.csv) cm-1,film (b.csv) A\n"
                "4000,0.1,4001,0.2\n3990,0.2,3991,0.3\n,,3981,0.4\n");
        f.close();
        OpenedSpectra o;
        QString e;
        QVERIFY2(openSpectra(path, &o, &e), qPrintable(e));
        QCOMPARE(o.shown.size(), 2);
        QCOMPARE(o.shown[0].title, QString("film (a.csv)"));
        QCOMPARE(o.shown[1].title, QString("film (b.csv)"));
        QCOMPARE(o.shown[0].size(), 2);
        QCOMPARE(o.shown[1].size(), 3);
        QCOMPARE(o.shown[1].x[0], 4001.0);
        QVERIFY(o.notes.isEmpty());
    }
    // LibreIR's own CSV comes back as measured: title, time, every setting (objects too), a number-like text stays text
    void ownCsvRoundTrip() {
        Spectrum s;
        s.title = "film";
        s.ordinate = kAbs;
        s.time = QDateTime(QDate(2027, 1, 2), QTime(9, 30, 15));
        for (int i = 0; i < 20; ++i) { s.x << 4000 - 4 * i; s.y << 0.01 * i; }
        s.meta["resolution"] = 4.0;
        s.meta["scans"] = 32;
        s.meta["zero_filling"] = 2;
        s.meta["apodization"] = "Blackman-Harris 3-term";
        s.meta["phase_correction"] = "power spectrum (magnitude)";
        s.meta["srn"] = "12345";
        s.meta["live"] = true;
        s.meta["settings"] = QJsonObject{{"resolution", 4}, {"aperture_mm", 6}, {"detector", "0x4040"}};
        s.meta["source"] = "computed by LibreIR from the interferogram";
        QTemporaryDir d;
        const QString path = d.filePath("film_001.csv");
        QString e;
        QVERIFY2(writeCsv(s, path, &e), qPrintable(e));
        OpenedSpectra o;
        QVERIFY2(openSpectra(path, &o, &e), qPrintable(e));
        const Spectrum& r = o.shown.first();
        QCOMPARE(r.title, QString("film"));
        QCOMPARE(r.time, s.time);
        QCOMPARE(r.meta["resolution"].toDouble(), 4.0);
        QCOMPARE(r.meta["scans"].toInt(), 32);
        QCOMPARE(r.meta["zero_filling"].toInt(), 2);
        QCOMPARE(r.meta["apodization"].toString(), QString("Blackman-Harris 3-term"));
        QCOMPARE(r.meta["phase_correction"].toString(), QString("power spectrum (magnitude)"));
        QVERIFY(r.meta["srn"].isString() && r.meta["srn"].toString() == "12345");
        QCOMPARE(r.meta["live"].toBool(), true);
        QCOMPARE(r.meta["settings"].toObject(), s.meta["settings"].toObject());
        QVERIFY(!r.meta.contains("source"));   // (a CSV is never computed again as a spectrometer file)
        QCOMPARE(displayName(r), QString("film (film_001.csv)"));
        QVERIFY(o.text().isEmpty());
        // saved again: the same header, not the file name
        const QByteArray again = toCsv(r);
        QVERIFY(!again.contains("file_name") && again.contains("# title: film\n") && again.contains("# srn: \"12345\"\n"));
    }
    // JCAMP-DX: the measurement time in ##LONGDATE, written and read
    void jcampLongdate() {
        Spectrum s;
        s.title = "film";
        s.time = QDateTime(QDate(2027, 1, 2), QTime(14, 5, 9));
        for (int i = 0; i < 10; ++i) { s.x << 4000 - 4 * i; s.y << 0.1; }
        const QByteArray j = toJcamp(s);
        QVERIFY(j.contains("##LONGDATE=2027/01/02 14:05:09\n"));
        Spectrum r;
        QString e;
        QVERIFY2(parseJcamp(j, &r, &e), qPrintable(e));
        QCOMPARE(r.time, s.time);
        QByteArray frac = j;
        frac.replace("14:05:09", "14:05:09.25");
        QVERIFY2(parseJcamp(frac, &r, &e), qPrintable(e));
        QCOMPARE(r.time, s.time);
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

    // ---- files check 2027-01-02: synthetic files in every layout (made-up values; polystyrene names only)
    static QString put(QTemporaryDir& d, const QString& name, const QByteArray& bytes) {
        const QString path = d.filePath(name);
        QFile f(path);
        if (f.open(QIODevice::WriteOnly)) f.write(bytes);
        return path;
    }
    static QByteArray utf16(const QString& t, bool be, bool bom) {
        QStringEncoder enc(be ? QStringEncoder::Utf16BE : QStringEncoder::Utf16LE);
        QByteArray b = enc.encode(t);
        if (bom) b.prepend(be ? QByteArray("\xFE\xFF", 2) : QByteArray("\xFF\xFE", 2));
        return b;
    }
    static const char* kJdx() {
        return "##TITLE=polystyrene film\n##JCAMP-DX=4.24\n##XUNITS=1/CM\n##YUNITS=TRANSMITTANCE\n##NPOINTS=3\n"
               "##XYPOINTS=(XY..XY)\n3000, 0.9\n2900, 0.5\n2800, 0.8\n##END=\n";
    }
    static void checkJdx(const Spectrum& s) {
        QCOMPARE(s.size(), 3);
        QCOMPARE(s.ordinate, kPercentT);
        QVERIFY(std::abs(s.y[1] - 50) < 1e-9 && std::abs(s.x[2] - 2800) < 1e-9);
        QCOMPARE(s.title, QString("polystyrene film"));
    }
    void jcampEncodingsAndLineEnds() {
        QTemporaryDir d;
        const QString t = QString::fromLatin1(kJdx());
        const QList<QPair<QString, QByteArray>> files{
            {"bom.jdx", "\xEF\xBB\xBF" + t.toUtf8()},
            {"le.jdx", utf16(t, false, true)},
            {"be.jdx", utf16(t, true, true)},
            {"le-nobom.jdx", utf16(t, false, false)},
            {"be-nobom.jdx", utf16(t, true, false)},
            {"crlf.jdx", QByteArray(kJdx()).replace("\n", "\r\n")},
            {"cr.jdx", QByteArray(kJdx()).replace("\n", "\r")},
        };
        for (const auto& f : files) {
            Spectrum s;
            QString e;
            QVERIFY2(readSpectrumFile(put(d, f.first, f.second), &s, &e), qPrintable(f.first + ": " + e));
            checkJdx(s);
        }
    }
    void jcampLatin1AndOwnTitle() {
        // our own file (UTF-8 title) and a Latin-1 one from another writer: the same title
        Spectrum s;
        s.ordinate = kAbs;
        s.title = QString::fromUtf8("polystyrene 25 µm");
        for (int i = 0; i < 5; ++i) { s.x << 3000 - i; s.y << 0.1 * i; }
        Spectrum r;
        QString e;
        QVERIFY2(parseJcamp(toJcamp(s), &r, &e), qPrintable(e));
        QCOMPARE(r.title, s.title);
        QByteArray lat = QByteArray(kJdx()).replace("polystyrene film", "polystyrene 25 \xB5m");
        QVERIFY2(parseJcamp(lat, &r, &e), qPrintable(e));
        QCOMPARE(r.title, s.title);
    }
    void jcampPointCount() {   // NPOINTS and the data disagree: refused, not cut or stretched
        const QByteArray head = "##TITLE=t\n##XUNITS=1/CM\n##YUNITS=ABSORBANCE\n##FIRSTX=1000\n##LASTX=996\n##NPOINTS=5\n"
                                "##XYDATA=(X++(Y..Y))\n";
        Spectrum r;
        QString e;
        QVERIFY(!parseJcamp(head + "1000 1 2 3 4\n##END=\n", &r, &e));
        QVERIFY2(e.contains('5') && e.contains('4'), qPrintable(e));
        QVERIFY(!parseJcamp(head + "1000 1 2 3 4 5 6\n##END=\n", &r, &e));
        QVERIFY2(parseJcamp(head + "1000 1 2 3 4 5\n##END=\n", &r, &e), qPrintable(e));
        QCOMPARE(r.size(), 5);
        QVERIFY(!parseJcamp(QByteArray(kJdx()).replace("##NPOINTS=3", "##NPOINTS=4"), &r, &e));
    }
    void jcampUnits() {
        Spectrum r;
        QString e;
        // an abscissa that is not a wavenumber or wavelength: refused with the unit
        QVERIFY(!parseJcamp(QByteArray(kJdx()).replace("1/CM", "SECONDS"), &r, &e));
        QVERIFY2(e.contains("SECONDS"), qPrintable(e));
        QVERIFY2(parseJcamp(QByteArray(kJdx()).replace("1/CM", "MICROMETERS").replace("3000,", "3.0,").replace("2900,", "4.0,")
                                .replace("2800,", "5.0,"), &r, &e), qPrintable(e));
        QVERIFY(std::abs(r.x[1] - 2500) < 1e-9);
        // reflectance is shown as it is, labelled, never as a single channel or absorbance
        QVERIFY2(parseJcamp(QByteArray(kJdx()).replace("TRANSMITTANCE", "REFLECTANCE"), &r, &e), qPrintable(e));
        QCOMPARE(r.ordinate, kProcessed);
        QVERIFY(r.meta["y_label"].toString().contains("Reflectance"));
        QVERIFY(std::abs(r.y[1] - 0.5) < 1e-9);
        QVERIFY2(parseJcamp(QByteArray(kJdx()).replace("TRANSMITTANCE", "KUBELKA-MUNK"), &r, &e), qPrintable(e));
        QCOMPARE(r.ordinate, kProcessed);
    }
    void jcampSeveralBlocks() {   // the first spectrum, and a note that there are more
        const QByteArray two = "##TITLE=set\n##JCAMP-DX=5.01\n##DATA TYPE=LINK\n##BLOCKS=2\n" + QByteArray(kJdx()) +
                               QByteArray(kJdx()).replace("polystyrene film", "second") + "##END=\n";
        Spectrum r;
        QString e;
        QVERIFY2(parseJcamp(two, &r, &e), qPrintable(e));
        QCOMPARE(r.size(), 3);
        QVERIFY2(r.meta["note"].toString().contains("2 spectra"), qPrintable(r.meta["note"].toString()));
        QVERIFY2(parseJcamp(kJdx(), &r, &e), qPrintable(e));
        QVERIFY(!r.meta["note"].toString().contains("spectra"));
    }
    static Spectrum csv(QTemporaryDir& d, const QByteArray& text, bool* okOut = nullptr, QString* err = nullptr) {
        Spectrum s;
        QString e;
        const bool ok = readSpectrumFile(put(d, "t.csv", text), &s, &e);
        if (okOut) *okOut = ok;
        if (err) *err = e;
        return s;
    }
    void csvDecimalCommaAndEmptyCells() {
        QTemporaryDir d;
        for (const QByteArray& t : {QByteArray("wavenumber;absorbance\n3000,5;0,25\n2900,5;0,5\n"),
                                    QByteArray("wavenumber\tabsorbance\n3000,5\t0,25\n2900,5\t0,5\n")}) {
            const Spectrum s = csv(d, t);
            QCOMPARE(s.size(), 2);
            QVERIFY2(std::abs(s.x[0] - 3000.5) < 1e-9 && std::abs(s.y[0] - 0.25) < 1e-9, qPrintable(QString(t)));
        }
        // an empty cell: that value is missing; the next column is not taken instead
        const Spectrum s = csv(d, "wavenumber,absorbance,other\n3000,,7\n2900,0.5,8\n");
        QCOMPARE(s.size(), 2);
        QVERIFY(std::isnan(s.y[0]) && std::abs(s.y[1] - 0.5) < 1e-9);
    }
    void csvEncodings() {
        QTemporaryDir d;
        const QString t = "wavenumber_cm-1,transmittance_percent\n3000,90\n2900,50\n\n\n";
        for (const QByteArray& b : {utf16(t, false, false), utf16(t, true, false), utf16(t, false, true),
                                    "\xEF\xBB\xBF" + t.toUtf8(), t.toUtf8().replace("\n", "\r"), t.toUtf8().replace("\n", "\r\n")}) {
            bool ok = false;
            QString e;
            const Spectrum s = csv(d, b, &ok, &e);
            QVERIFY2(ok, qPrintable(e));
            QCOMPARE(s.size(), 2);
            QCOMPARE(s.ordinate, kPercentT);
            QVERIFY(std::abs(s.y[1] - 50) < 1e-9);
        }
    }
    void csvUnits() {
        QTemporaryDir d;
        Spectrum s = csv(d, "Wavelength (nm),Absorbance\n2500,0.1\n5000,0.2\n");
        QCOMPARE(s.size(), 2);
        QVERIFY2(std::abs(s.x[0] - 4000) < 1e-9 && std::abs(s.x[1] - 2000) < 1e-9, qPrintable(QString::number(s.x[0])));
        s = csv(d, QString::fromUtf8("Wavelength (µm);Absorbance\n2,5;0,1\n5;0,2\n").toUtf8());
        QVERIFY(std::abs(s.x[0] - 4000) < 1e-9 && std::abs(s.x[1] - 2000) < 1e-9);
        s = csv(d, "wavelength_um,absorbance\n2.5,0.1\n5,0.2\n");
        QVERIFY(std::abs(s.x[0] - 4000) < 1e-9);
        bool ok = true;
        QString e;
        csv(d, "Wavelength,Absorbance\n2500,0.1\n5000,0.2\n", &ok, &e);   // which unit? refused
        QVERIFY(!ok);
        QVERIFY2(e.contains("unit"), qPrintable(e));
        s = csv(d, "Wavenumber (cm-1),Absorbance\n3000,0.1\n2900,0.2\n");   // as before
        QVERIFY(std::abs(s.x[0] - 3000) < 1e-9);
    }
    void csvOrdinates() {
        QTemporaryDir d;
        Spectrum s = csv(d, "Wavenumber (cm-1),Transmittance (%)\n3000,90\n2900,50\n");
        QCOMPARE(s.ordinate, kPercentT);
        QVERIFY(std::abs(s.y[1] - 50) < 1e-9 && !s.meta.contains("scale_guessed"));
        s = csv(d, "cm-1,%T\n3000,90\n2900,50\n");
        QCOMPARE(s.ordinate, kPercentT);
        s = csv(d, "Wavenumber,Transmittance\n3000,0.9\n2900,0.5\n");   // a fraction: shown as %, and said so
        QCOMPARE(s.ordinate, kPercentT);
        QVERIFY(std::abs(s.y[1] - 50) < 1e-9);
        QVERIFY(s.meta["scale_guessed"].toString().contains("fraction"));
        s = csv(d, "Wavenumber,Reflectance\n3000,0.9\n2900,0.5\n");
        QCOMPARE(s.ordinate, kProcessed);
        QVERIFY(s.meta["y_label"].toString().contains("Reflectance") && std::abs(s.y[1] - 0.5) < 1e-9);
        // a text line above the table says "transmission": the column header decides
        s = csv(d, "Sample: polystyrene, transmission cell\nwavenumber_cm-1,absorbance\n3000,0.1\n2900,0.2\n");
        QCOMPARE(s.ordinate, kAbs);
        // codex 01-02
        s = csv(d, "wavenumber,transmittance\n3000,0.5\n2900,1.2\n");   // above 1: percent, as before
        QVERIFY(std::abs(s.y[0] - 0.5) < 1e-9);
        s = csv(d, "Wavenumber,Reflectance,Absorbance\n3000,0.8,0.1\n2900,0.7,0.2\n");   // the second column's name decides
        QCOMPARE(s.ordinate, kProcessed);
        s = csv(d, "wavenumber,absorbance,notes\n3000,0.25,film;dry\n2900,0.50,film\n");   // ';' in a text cell
        QCOMPARE(s.size(), 2);
        QVERIFY(std::abs(s.y[0] - 0.25) < 1e-9);
        s = csv(d, "wavenumber\tabsorbance\n3000,5\t\n2900,5\t0,25\n");   // an empty last cell
        for (int i = 0; i < s.size(); ++i)   // no point (3000, 5) made up; 2900.5 read
            QVERIFY2(std::abs(s.x[i] - 3000.5) < 1e-9 || std::abs(s.x[i] - 2900.5) < 1e-9, qPrintable(QString::number(s.x[i])));
        QVERIFY(std::any_of(s.x.begin(), s.x.end(), [](double v) { return std::abs(v - 2900.5) < 1e-9; }));
        {
            Spectrum j;
            QString e;
            QVERIFY(!readJcamp(put(d, "us.jdx", "##TITLE=t\n##JCAMP-DX=4.24\n##XUNITS=MICROSECONDS\n##YUNITS=ABSORBANCE\n##XYPOINTS=(XY..XY)\n2500,0.1\n2600,0.2\n##END=\n"), &j, &e));
            QVERIFY(!readJcamp(put(d, "cm.jdx", "##TITLE=t\n##JCAMP-DX=4.24\n##XUNITS=CM\n##YUNITS=ABSORBANCE\n##XYPOINTS=(XY..XY)\n2500,0.1\n2600,0.2\n##END=\n"), &j, &e));
            QByteArray u;
            for (QChar c : QString::fromUtf8("##TITLE=\u8A66\u6599\n##JCAMP-DX=4.24\n##XUNITS=1/CM\n##YUNITS=ABSORBANCE\n##XYPOINTS=(XY..XY)\n2500,0.1\n2600,0.2\n##END=\n"))
                u.append(char(c.unicode() & 0xFF)).append(char(c.unicode() >> 8));
            QVERIFY2(readJcamp(put(d, "u16.jdx", u), &j, &e), qPrintable(e));
            QCOMPARE(j.size(), 2);
            // agy 01-02
            QVERIFY2(readJcamp(put(d, "t2.jdx", "##TITLE=t\n##JCAMP-DX=4.24\n##XUNITS=1/CM\n##YUNITS=TRANSMITTANCE\n##XYPOINTS=(XY..XY)\n2500,0.5\n2600,1.02\n##END=\n"), &j, &e), qPrintable(e));
            QVERIFY(std::abs(j.y[0] - 50) < 1e-9 || std::abs(j.y[1] - 50) < 1e-9);   // a fraction up to 2, as before
            QVERIFY2(readJcamp(put(d, "wl.jdx", "##TITLE=t\n##JCAMP-DX=4.24\n##XUNITS=WAVELENGTH (MICROMETERS)\n##YUNITS=ABSORBANCE\n##XYPOINTS=(XY..XY)\n2.5,0.1\n4.0,0.2\n##END=\n"), &j, &e), qPrintable(e));
            QVERIFY2(readJcamp(put(d, "two.jdx", "##TITLE=link\n##JCAMP-DX=4.24\n##NPOINTS=5\n##END=\n##TITLE=s\n##JCAMP-DX=4.24\n##XUNITS=1/CM\n##YUNITS=ABSORBANCE\n##NPOINTS=2\n##XYPOINTS=(XY..XY)\n2500,0.1\n2600,0.2\n##END=\n"), &j, &e), qPrintable(e));
        }
        s = csv(d, "\"Wavenumber (cm-1)\",\"%T\"\n3000,90\n2900,50\n");   // quoted names
        QCOMPARE(s.ordinate, kPercentT);
        s = csv(d, "wavenumber,absorbance\n4000,12 %\n3900,13 %\n");   // a comma table with a unit after the value
        QVERIFY(std::abs(s.x[0] - 4000) < 1e-9 || std::abs(s.x[1] - 4000) < 1e-9);
    }
    void csvOwnRoundTrip() {
        QTemporaryDir d;
        for (const QString& ord : {kAbs, kPercentT, kSingleChannel}) {
            Spectrum s;
            s.ordinate = ord;
            s.title = "polystyrene";
            s.meta["note"] = "stopped after 3 of 16 scans";
            s.meta["phase_correction"] = "mertz";
            for (int i = 0; i < 20; ++i) { s.x << 4000 - 1.928 * i; s.y << (i == 7 ? NAN : 0.123456789 * (i + 1)); }
            const QString path = d.filePath("own.csv");
            QString e;
            QVERIFY(writeCsv(s, path, &e));
            Spectrum r;
            QVERIFY2(readSpectrumFile(path, &r, &e), qPrintable(e));
            QCOMPARE(r.ordinate, ord);
            QCOMPARE(r.size(), s.size());
            for (int i = 0; i < 20; ++i) {
                QVERIFY(std::abs(r.x[i] - s.x[i]) < 1e-4);
                QVERIFY(i == 7 ? std::isnan(r.y[i]) : std::abs(r.y[i] / s.y[i] - 1) < 1e-7);
            }
            QCOMPARE(r.meta["note"].toString(), s.meta["note"].toString());
            QCOMPARE(r.meta["phase_correction"].toString(), QString("mertz"));
        }
    }
    void usageLogFromSpreadsheet() {
        QTemporaryDir d;
        QDir().mkpath(usage::logsDir(d.path()));
        UsageRow a;
        a.start = QDateTime(QDate(2026, 12, 1), QTime(9, 0));
        a.end = a.start.addSecs(3600);
        a.user = "user one";
        a.log = "a.jsonl";
        a.notes = {"bench vented", "bench evacuated"};
        put(d, "logs/usage.csv", "\xEF\xBB\xBF" + usage::toCsv({a}).replace("\n", "\r\n"));   // saved again with a BOM
        QVector<UsageRow> v = usage::read(d.path());
        QCOMPARE(v.size(), 1);
        QCOMPARE(v[0].user, QString("user one"));
        QCOMPARE(v[0].notes.size(), 2);
        // a log the program can't read (not its columns): not overwritten with the new row alone
        const QByteArray semi = "Date;Who\n02/01/2027;X\n";
        put(d, "logs/usage.csv", semi);
        UsageRow b = a;
        b.log = "b.jsonl";
        QString e;
        QVERIFY(!usage::upsert(d.path(), b, &e));
        QVERIFY(!e.isEmpty());
        QFile f(usage::csvFile(d.path()));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), semi);
        f.close();   // (Windows: an open file can't be removed)
        // an empty or missing log is simply started
        QVERIFY(QFile::remove(usage::csvFile(d.path())));
        QVERIFY2(usage::upsert(d.path(), b, &e), qPrintable(e));
        QCOMPARE(usage::read(d.path()).size(), 1);
        // a date a spreadsheet rewrote: the file is kept, the row refused
        const QByteArray us = "start,user,log\n02/01/2027 09:00,user one,a.jsonl\n";
        put(d, "logs/usage.csv", us);
        QVERIFY(!usage::upsert(d.path(), b, &e));
        QFile g(usage::csvFile(d.path()));
        QVERIFY(g.open(QIODevice::ReadOnly));
        QCOMPARE(g.readAll(), us);
        g.close();
        const QByteArray blank = "start,user,log\n,user one,a.jsonl\n";   // a row without its start
        put(d, "logs/usage.csv", blank);
        QVERIFY(!usage::upsert(d.path(), b, &e));
    }

    void savedMeasurementAndDayLog() {   // a measurement on the simulator: its files read back; the day log keeps its columns
        QTemporaryDir dir;
        Session s(dir.path());
        s.setSimTimeScale(0.01);
        s.setPollInterval(0);
        auto job = [&](const QJsonObject& r) {
            const QJsonObject a = s.handle(r);
            return a["ok"].toBool() && s.waitIdle(60000) && s.state()["last_ok"].toBool();
        };
        QVERIFY(s.handle({{"cmd", "operator"}, {"name", "lab, course"}})["ok"].toBool());
        QVERIFY(job({{"cmd", "connect"}, {"host", "sim"}}));
        QVERIFY(job({{"cmd", "background"}}));
        QVERIFY(job({{"cmd", "measure"}, {"name", "polystyrene, 25 um"}}));
        const Spectrum res = s.result();
        QString folder;
        for (const QFileInfo& fi : QDir(dir.path()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
            for (const QFileInfo& day : QDir(fi.absoluteFilePath()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
                if (QFile::exists(day.absoluteFilePath() + "/log.csv")) folder = day.absoluteFilePath();
        QVERIFY(!folder.isEmpty());
        QFile log(folder + "/log.csv");
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = log.readAll().trimmed().split('\n');
        QVERIFY(lines.size() >= 3);
        for (const QByteArray& l : lines) {   // nine columns, commas inside quotes
            int cols = 1;
            bool q = false;
            for (char c : l) {
                if (c == '"') q = !q;
                else if (c == ',' && !q) ++cols;
            }
            QVERIFY2(cols == 9, l.constData());
        }
        QVERIFY(lines.last().contains(",\"polystyrene,_25_um"));
        for (const QString& ext : {".csv", ".jdx"}) {
            const QStringList f = QDir(folder).entryList({"polystyrene*" + ext});
            QVERIFY(!f.isEmpty());
            Spectrum r;
            QString e;
            QVERIFY2(readSpectrumFile(folder + "/" + f.first(), &r, &e), qPrintable(e));
            QCOMPARE(r.size(), res.size());
            QCOMPARE(r.ordinate, res.ordinate);
            for (int i = 0; i < r.size(); i += 97) {
                QVERIFY(std::abs(r.x[i] - res.x[i]) < 1e-4);
                QVERIFY(std::isnan(res.y[i]) ? std::isnan(r.y[i]) : std::abs(r.y[i] - res.y[i]) <= 1e-7 * std::max(1.0, std::abs(res.y[i])));
            }
        }
    }
    void usageLogSemicolons() {   // saved again by a spreadsheet: ';', Windows-1252, dates with a space; read, and the next row added
        QTemporaryDir tmp;
        QDir().mkpath(ir::usage::logsDir(tmp.path()));
        QFile f(ir::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start;end;user;folder;group;errors;ended;log\r\n"
                "2027-01-02 09:00;2027-01-02 10:00;G\xf6ran;goran;\"lab; a\";0;signed out;a.jsonl\r\n");
        f.close();
        bool readable = false;
        QVector<ir::UsageRow> r = ir::usage::read(tmp.path(), &readable);
        QVERIFY(readable);
        QCOMPARE(int(r.size()), 1);
        QCOMPARE(r[0].user, QStringLiteral("G\u00f6ran"));
        QCOMPARE(r[0].group, QStringLiteral("lab; a"));
        QCOMPARE(r[0].start, QDateTime(QDate(2027, 1, 2), QTime(9, 0)));
        ir::UsageRow b = r[0];
        b.log = "b.jsonl";
        QVERIFY(ir::usage::upsert(tmp.path(), b));
        QCOMPARE(int(ir::usage::read(tmp.path()).size()), 2);
    }
    void usageLogUnreadableKept() {   // a log that can't be read is never overwritten
        QTemporaryDir tmp;
        QDir().mkpath(ir::usage::logsDir(tmp.path()));
        const QList<QByteArray> bad = {"Date;Who\n02/01/2027;X\n",
                                       "start,end,user,folder,log\n02/01/2027 09:00,,X,x,a.jsonl\n"};
        for (const QByteArray& b : bad) {
            QFile f(ir::usage::csvFile(tmp.path()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(b);
            f.close();
            ir::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QString e;
            QVERIFY(!ir::usage::upsert(tmp.path(), n, &e));
            QVERIFY(e.contains("kept as it is"));
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), b);
            f.close();
            bool readable = true;
            ir::usage::read(tmp.path(), &readable);
            QVERIFY(!readable);
        }
    }
    void usageLogKeptWhenUnsure() {   // review: open quote, short or shifted row, a column added, a name twice: kept as it is
        QTemporaryDir tmp;
        QDir().mkpath(ir::usage::logsDir(tmp.path()));
        const QList<QByteArray> bad = {"start,user,log\n2027-01-02 09:00,\"Alice,a.jsonl\n2027-01-02 10:00,Bob,b.jsonl\n",
                                       "start;user;log\n2027-01-02 09:00;Alice\n",
                                       "start;user;log\n2027-01-02 09:00;Alice;Smith;a.jsonl\n",
                                       "start;log;invoice\n2027-01-02 09:00;a.jsonl;4711\n",
                                       "start;log;log\n2027-01-02 09:00;a.jsonl;b\n"};
        for (const QByteArray& b : bad) {
            QFile f(ir::usage::csvFile(tmp.path()));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(b);
            f.close();
            ir::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QVERIFY2(!ir::usage::upsert(tmp.path(), n), b.constData());
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), b);
            f.close();
        }
        // Windows-1252 punctuation; a ';' header whose names are not split by commas
        QFile f(ir::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start;user;log\n2027-01-02 09:00;O\x92" "Brien \x80" ";a.jsonl\n");
        f.close();
        const QVector<ir::UsageRow> r = ir::usage::read(tmp.path());
        QCOMPARE(int(r.size()), 1);
        QCOMPARE(r[0].user, QStringLiteral("O\u2019Brien \u20ac"));
    }
    void usageLogReviewTwo() {   // review: BOM with ';', a lone quote, a bad date keeps no rows, Windows-1252 beside U+FFFD text
        QTemporaryDir tmp;
        QDir().mkpath(ir::usage::logsDir(tmp.path()));
        QFile f(ir::usage::csvFile(tmp.path()));
        auto put = [&](const QByteArray& b) { QVERIFY(f.open(QIODevice::WriteOnly)); f.write(b); f.close(); };
        put("\xEF\xBB\xBFstart;user;log\r\n2027-01-02 09:00;Alice;a.jsonl\r\n");
        bool readable = false;
        QCOMPARE(int(ir::usage::read(tmp.path(), &readable).size()), 1);
        QVERIFY(readable);
        for (const QByteArray& b : {QByteArray("\""), QByteArray("\"\n")}) {
            put(b);
            ir::UsageRow n;
            n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
            n.log = "n.jsonl";
            QVERIFY(!ir::usage::upsert(tmp.path(), n));
        }
        put("start,end,log\n2027-01-02T09:00:00,,a.jsonl\n02/01/2027 09:00,,b.jsonl\n");
        QVERIFY(ir::usage::read(tmp.path(), &readable).isEmpty());
        QVERIFY(!readable);
        put("start;user;log\n2027-01-02 09:00;M\xFC" "ller \xEF\xBF\xBD;a.jsonl\n");
        QCOMPARE(ir::usage::read(tmp.path()).value(0).user, QStringLiteral("M\u00fcller \u00ef\u00bf\u00bd"));
    }
    void usageLogQuoteInsideACell() {   // review: a quote inside an unquoted cell is a character, not the start of a quoted cell
        QTemporaryDir tmp;
        QDir().mkpath(ir::usage::logsDir(tmp.path()));
        QFile f(ir::usage::csvFile(tmp.path()));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("start,user,log\n2027-01-02 09:00,Al\"ice,a.jsonl\n2027-01-02 10:00,Bo\"b,b.jsonl\n");
        f.close();
        const QVector<ir::UsageRow> r = ir::usage::read(tmp.path());
        QCOMPARE(int(r.size()), 2);
        QCOMPARE(r[0].user, QStringLiteral("Al\"ice"));
        QCOMPARE(r[1].log, QStringLiteral("b.jsonl"));
    }
    void usageLogEndUnreadableKept() {   // review: an end time that can't be read keeps the file as it is
        QTemporaryDir tmp;
        QDir().mkpath(ir::usage::logsDir(tmp.path()));
        QFile f(ir::usage::csvFile(tmp.path()));
        const QByteArray b = "start,end,log\n2027-01-02 09:00,02/01/2027 10:00,a.jsonl\n";
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(b);
        f.close();
        ir::UsageRow n;
        n.start = n.end = QDateTime(QDate(2027, 1, 3), QTime(8, 0));
        n.log = "n.jsonl";
        QVERIFY(!ir::usage::upsert(tmp.path(), n));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), b);
    }
};

QTEST_MAIN(TestFiles)
#include "test_files.moc"
