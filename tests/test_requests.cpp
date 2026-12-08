// The requests LibreIR builds for each setting, against what the vendor software sent for the same settings (golden data: parameter
// strings only, from the vendor software 6.5 and 7.0 run against LibreIR's emulated bench on 2026-12-02, and Harry's capture of
// 2026-12-01). The vendor software's head (ITC, operator, sample name and form) is LibreIR's fixed one from Harry's capture:
//   ITC=1&CNM=Administrator&SNM=&SFM=   (the vendor software, emulated, sent ITC=0&CNM=Default&SNM=Sample%20name&SFM=...)
// Everything after it is compared character for character.
#include "core/harry.h"

#include <QJsonDocument>
#include <QtTest>

using namespace ir;

static const QString kHead = "AMD=7&UWN=1&ITC=1&CNM=Administrator&SNM=&SFM=&";

struct Golden {
    const char* source;     // where the vendor software sent it
    const char* settings;   // LibreIR's settings (the JSON of `set`)
    bool sample;
    int rep;
    const char* tail;       // The vendor software's request after SFM=
};

static const Golden kGolden[] = {
    {"Harry 2026-12-01 (the vendor software on the lab PC)", "{}", false, 1,
     "DLY=0&DEL=0&RES=4.000000&SRC=103&LPF=10.0&HPF=1&BMS=1&APT=0x1F40&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000"
     "&LFW=0.000000&PHR=32.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=10&RDX=0&FSS=0&TSR=256"
     "&GNS=1&REP=1&DDM=0&DLR=0"},
    {"The vendor software 6.5, MIR-DTGS.XPM as it came", R"({"aperture_um":6000,"high_pass":0,"wanted_high":15000,"phase_resolution":16,
       "scans":16,"gain_background":-1})", false, 1,
     "DLY=0&DEL=0&RES=4.000000&SRC=103&LPF=10.0&HPF=0&BMS=1&APT=0x1770&DTC=0x4020&VEL=10.0&AQM=DD&HFW=15000.000000"
     "&LFW=0.000000&PHR=16.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=16&RDX=0&FSS=0&TSR=256"
     "&GNS=-1&REP=1&DDM=0&DLR=0"},
    {"The vendor software 6.5, many settings changed (sample)", R"({"delay_device":3,"delay_measure":2,"resolution":2,"velocity":20,
       "wanted_high":7000,"wanted_low":500,"phase_resolution":16,"filter":2,"correlation":512,"scans":200,"wait_ready":8,
       "gain_sample":4})", true, 1,
     "DLY=2&DEL=3&RES=2.000000&SRC=103&LPF=10.0&HPF=1&BMS=1&APT=0x1F40&DTC=0x4020&VEL=20.0&AQM=DD&HFW=7000.000000"
     "&LFW=500.000000&PHR=16.000000&SON=0&PGN=3&OPF=2&CMA=512&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=200&RDX=8&FSS=0"
     "&TSR=256&GNS=4&REP=1&DDM=0&DLR=0"},
    {"The vendor software 6.5, 2 mm, 300 scans", R"({"aperture_mm":2,"high_pass":false,"wanted_high":15000,"phase_resolution":16,
       "scans":300,"gain_background":-1})", false, 1,
     "DLY=0&DEL=0&RES=4.000000&SRC=103&LPF=10.0&HPF=0&BMS=1&APT=0x07D0&DTC=0x4020&VEL=10.0&AQM=DD&HFW=15000.000000"
     "&LFW=0.000000&PHR=16.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=300&RDX=0&FSS=0&TSR=256"
     "&GNS=-1&REP=1&DDM=0&DLR=0"},
    {"The vendor software 7.0, source/detector/filter/velocity/preamp/gain/delays/ready (background)", R"({"delay_device":3,
       "delay_measure":2,"source":101,"aperture_um":2000,"detector":"0x4040","velocity":"20.0","phase_resolution":16,
       "preamp_background":2,"preamp_sample":1,"filter":3,"wait_ready":16,"gain_background":8,"gain_sample":4,
       "live_view":true})", false, 1,
     "DLY=2&DEL=3&RES=4.000000&SRC=101&LPF=10.0&HPF=1&BMS=1&APT=0x07D0&DTC=0x4040&VEL=20.0&AQM=DD&HFW=8000.000000"
     "&LFW=0.000000&PHR=16.000000&SON=0&PGN=2&OPF=3&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=10&RDX=16&FSS=0&TSR=256"
     "&GNS=8&REP=1&DDM=0&DLR=0"},
    {"The vendor software 7.0, the same (sample: its own preamp and gain; display during measurement)", R"({"delay_device":3,
       "delay_measure":2,"source":101,"aperture_um":2000,"detector":16448,"velocity":20,"phase_resolution":16,
       "preamp_background":2,"preamp_sample":1,"filter":3,"wait_ready":16,"gain_background":8,"gain_sample":4,
       "live_view":true})", true, 1,
     "DLY=2&DEL=3&RES=4.000000&SRC=101&LPF=10.0&HPF=1&BMS=1&APT=0x07D0&DTC=0x4040&VEL=20.0&AQM=DD&HFW=8000.000000"
     "&LFW=0.000000&PHR=16.000000&SON=0&PGN=1&OPF=3&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=10&RDX=16&FSS=0&TSR=256"
     "&GNS=4&REP=1&DDM=1&DLR=0"},
    {"The vendor software 7.0, minutes, DN, LPF 40, correlation Vel", R"({"delay_device":3,"delay_measure":2,"resolution":2,
       "source":101,"low_pass":40,"high_pass":0,"aperture_um":2000,"detector":"0x4040","velocity":20,"acquisition":"DN",
       "wanted_high":7000,"wanted_low":500,"phase_resolution":32,"preamp_background":2,"filter":3,"correlation":8,
       "minutes":1,"wait_ready":16,"gain_background":8})", false, 1,
     "DLY=2&DEL=3&RES=2.000000&SRC=101&LPF=40.0&HPF=0&BMS=1&APT=0x07D0&DTC=0x4040&VEL=20.0&AQM=DN&HFW=7000.000000"
     "&LFW=500.000000&PHR=32.000000&SON=0&PGN=2&OPF=3&CMA=8&COR=1&LCL=0&LCH=32768&CHN=1&SOT=1&MIN=1.000000&RDX=16"
     "&FSS=0&TSR=256&GNS=8&REP=1&DDM=0&DLR=0"},
    {"The vendor software 7.0, SD, correlation on", R"({"delay_device":3,"delay_measure":2,"resolution":2,"source":101,
       "high_pass":0,"aperture_um":2000,"detector":"0x4040","velocity":20,"acquisition":"sd","wanted_high":7000,
       "wanted_low":500,"preamp_background":2,"filter":3,"correlation":44,"minutes":1,"wait_ready":16,
       "gain_background":8})", false, 1,
     "DLY=2&DEL=3&RES=2.000000&SRC=101&LPF=10.0&HPF=0&BMS=1&APT=0x07D0&DTC=0x4040&VEL=20.0&AQM=SD&HFW=7000.000000"
     "&LFW=500.000000&PHR=32.000000&SON=0&PGN=2&OPF=3&CMA=44&COR=1&LCL=0&LCH=32768&CHN=1&SOT=1&MIN=1.000000&RDX=16"
     "&FSS=0&TSR=256&GNS=8&REP=1&DDM=0&DLR=0"},
    {"The vendor software 7.0, external trigger", R"({"phase_resolution":16,"trigger":4,"preamp_background":2,"scans":4,
       "gain_background":8})", false, 1,
     "DLY=0&DEL=0&RES=4.000000&SRC=103&LPF=10.0&HPF=1&BMS=1&APT=0x1F40&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000"
     "&LFW=0.000000&PHR=16.000000&SON=4&PGN=2&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=4&RDX=0&FSS=0&TSR=256"
     "&GNS=8&REP=1&DDM=0&DLR=0"},
};

// repeated measurements (the vendor software 7.0): REP counts down, one request each
static const char* kRepeat = R"({"phase_resolution":16,"scans":100,"gain_sample":-1,"repeat":3,"repeat_delay":2,"live_view":true})";
static const char* kRepeatTail =
    "DLY=0&DEL=0&RES=4.000000&SRC=103&LPF=10.0&HPF=1&BMS=1&APT=0x1F40&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000"
    "&LFW=0.000000&PHR=16.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=100&RDX=0&FSS=0&TSR=256"
    "&GNS=-1&REP=%1&DDM=1&DLR=2";

// The vendor software 6.5's Check Signal with MIR-DTGS.XPM (6 mm, high-pass open, PHR 16)
static const char* kCheckSignalTail =
    "DLY=0&DEL=0&RES=14.217618&SRC=103&LPF=10.0&HPF=0&BMS=1&APT=0x1770&DTC=0x4020&VEL=10.0&AQM=0x4e44"
    "&HFW=15789.797586&LFW=10.000000&PHR=16.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=1"
    "&RDX=0&FSS=0&TSR=0&GNS=1&REP=1&DLR=0";

static ScanSettings settingsFrom(const char* json) {
    ScanSettings base;   // the recordings' experiment (2026-12-01): gain x1, no display during measurement
    base.gainSample = base.gainBackground = 1;
    base.liveView = false;
    return ScanSettings::fromJson(QJsonDocument::fromJson(json).object(), base);
}

class TestRequests : public QObject {
    Q_OBJECT
private slots:
    void measureRequestsAsVendor() {
        for (const Golden& g : kGolden) {
            const ScanSettings s = settingsFrom(g.settings);
            QString why;
            QVERIFY2(harry::validate(s, &why), qPrintable(QString(g.source) + ": " + why));
            const QString want = "/cmd.htm?WRK=1&" + kHead + g.tail;
            QCOMPARE(harry::measureRequest(s, g.sample, g.rep), want);
            QVERIFY2(harry::checkRequest(want, &why), qPrintable(QString(g.source) + ": " + why));
            // and back: the request read into settings builds the same request
            ScanSettings back;
            bool sample = false, preview = true;
            int rep = 0;
            QVERIFY(harry::parseMeasureRequest(want, &back, &sample, &rep, &preview));
            QVERIFY(!preview);
            QCOMPARE(harry::measureRequest(back, sample, rep), want);
        }
    }

    void repeatsCountDown() {
        const ScanSettings s = settingsFrom(kRepeat);
        QString why;
        for (int rep = 3; rep >= 1; --rep) {
            const QString want = "/cmd.htm?WRK=1&" + kHead + QString(kRepeatTail).arg(rep);
            QCOMPARE(harry::measureRequest(s, true, rep), want);
            QVERIFY2(harry::checkRequest(want, &why), qPrintable(why));
        }
        // the vendor software 6.5 (2026-12-08): later repeats carry the rest of the interval as DEL, DLR the interval
        ScanSettings r = s;
        r.scans = 5;
        r.phaseResolution = 32;
        r.repeat = 5;
        r.repeatDelay = 30;
        const QString later = harry::measureRequest(r, true, 4, 22);
        QVERIFY(later.contains("&DLY=0&DEL=22&") && later.contains("&GNS=-1&REP=4&DDM=1&DLR=30"));
        QVERIFY2(harry::checkRequest(later, &why), qPrintable(why));
        // a background never shows progress (DDM=0), whatever the live view
        QVERIFY(harry::measureRequest(s, false, 1).contains("&DDM=0&"));
    }

    void checkSignalAsVendor65() {
        const ScanSettings s = settingsFrom(R"({"aperture_um":6000,"high_pass":0,"phase_resolution":16,"scans":16,
                                               "gain_background":-1,"delay_device":2,"trigger":4})");
        const QString want = "/cmd.htm?WRK=3&" + kHead + kCheckSignalTail;
        QCOMPARE(harry::checkSignalRequest(s), want);
        QString why;
        QVERIFY2(harry::checkRequest(want, &why), qPrintable(why));
        // The vendor software 7.0's form (COR=0, no LCL/LCH) is not the one LibreIR sends
        QVERIFY(!harry::checkRequest(QString(want).replace("&COR=1&LCL=0&LCH=32768&", "&COR=0&"), &why));
    }

    void defaultsAreHarrys() {
        // Harry's own request (2026-12-01), complete; that experiment had gain x1 and no display during measurement
        ScanSettings d;
        d.gainSample = d.gainBackground = 1;
        d.liveView = false;
        QCOMPARE(harry::measureRequest(d),
                 QString("/cmd.htm?WRK=1&AMD=7&UWN=1&ITC=1&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=103"
                         "&LPF=10.0&HPF=1&BMS=1&APT=0x1F40&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000&LFW=0.000000"
                         "&PHR=32.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=10&RDX=0"
                         "&FSS=0&TSR=256&GNS=1&REP=1&DDM=0&DLR=0"));
    }

    void refused() {
        QString why;
        const QString ok = harry::measureRequest(ScanSettings());
        QVERIFY(harry::checkRequest(ok, &why));
        const QList<QPair<QString, QString>> edits = {
            {"AQM=DD", "AQM=SN"},             // never sent by the vendor software
            {"RES=4.000000", "RES=1.000000"}, // not seen
            {"APT=0x1F40", "APT=0x1F41"},     // not in the bench's list
            {"LPF=10.0", "LPF=10"},           // not the bench's code
            {"VEL=10.0", "VEL=10.00"},
            {"CMA=0", "CMA=4"},               // a bit the vendor software did not offer
            {"PHR=32.000000", "PHR=8.000000"},
            {"REP=1", "REP=0"},
            {"&DLR=0", "&DLR=0&XYZ=1"},       // an extra parameter
            {"DLY=0&DEL=0", "DEL=0&DLY=0"},   // another order
            {"ITC=1", "ITC=0"},
            {"CNM=Administrator", "CNM=Someone"},
            {"&NSS=10", "&MIN=1.000000"},     // minutes without SOT=1
            {"AMD=7&", "AMD=7&IM0=64&"},      // The vendor software's alignment steps
        };
        for (const auto& [a, b] : edits) {
            QString bad = ok;
            bad.replace(a, b);
            QVERIFY2(!harry::checkRequest(bad, &why), qPrintable(bad));
        }
        for (const char* no : {"/cmd.htm?WRK=8&BRK=1", "/cmd.htm?WRK=8&ABP=55217", "/cmd.htm?WRK=8&ABP=-55142",
                               "/cmd.htm?WRK=8&UNI=DIAG", "/cmd.htm?WRK=8&UNI=DIAG%20RESET%20APT", "/cmd.htm?WRK=8&UNI=VAC%3d3",
                               "/cmd.htm?WRK=8&UNI=VAC%3d0", "/DCntrl01.htm", "/diag_HeNe.htm", "/rep.htm",
                               "/cmd.htm?WRK=8&BRK=4", "/cmd.htm?WRK=8&BRK=32"})
            QVERIFY2(!harry::checkRequest(no, &why), no);
        // Abort only as the operator's explicit action
        QVERIFY(harry::checkRequest("/cmd.htm?WRK=8&BRK=1", &why, true));
        QVERIFY(harry::checkRequest("/cmd.htm?WRK=8&ABP=-1", &why));   // leaving Check Signal (the vendor software 6.5)
    }

    void settingsValidated() {
        QString why;
        for (const char* bad : {R"({"resolution":8})", R"({"aperture_mm":7})", R"({"source":102})", R"({"detector":"0x4240"})",
                                R"({"velocity":15})", R"({"acquisition":"SN"})", R"({"phase_resolution":64})",
                                R"({"gain_sample":3})", R"({"preamp_background":4})", R"({"filter":7})", R"({"correlation":32})",
                                R"({"wait_ready":4})", R"({"trigger":2})", R"({"low_pass":"15.0"})", R"({"repeat":0})",
                                R"({"wanted_low":9000})", R"({"minutes":0.01})", R"({"scans":0})"})
            QVERIFY2(!harry::validate(settingsFrom(bad), &why), bad);
        QVERIFY(harry::validate(settingsFrom(R"({"velocity":120,"low_pass":"80.0","gain_sample":-1})"), &why));
        QCOMPARE(settingsFrom(R"({"velocity":120})").velocity, QString("120."));
        // the background must match all but the sample's own settings
        ScanSettings a, b;
        b.gainSample = 4;
        b.preampSample = 1;
        b.repeat = 3;
        b.liveView = true;
        b.scans = a.scans + 50;   // more or fewer scans: the same background
        b.minutes = 2;
        QCOMPARE(a.backgroundKey(), b.backgroundKey());
        ScanSettings c;
        c.low = a.low + 100;   // the spectral axis: a new one
        QVERIFY(a.backgroundKey() != c.backgroundKey());
        b.gainBackground = 4;
        QVERIFY(a.backgroundKey() != b.backgroundKey());
    }

    void benchLists() {
        // the lists in cfg.htm's form (as Harry's): LibreIR offers those within the allowed ones
        const QByteArray cfg = "<TR><TD>AQM</TD><TD ID=AQM>*!DD=Double Sided,Forward-Backward@*!SD=Single Sided,Forward-"
                               "Backward@*!DN=Double sided@*!SN=Single sided@</TD></TR>\n<TR><TD>DTC</TD><TD ID=DTC>*!16416="
                               "RT-DLaTGS [Internal Pos.1]@</TD></TR>\n<TR><TD>CHK</TD><TD ID=CHK>*!1=mcdaq.status@*!2="
                               "mcdaq.status &amp; =0;@</TD></TR>\n<TD ID=AAR_DTC>*!IDC=DTR4403@*!LOC=0x4020@</TD>";
        const Choices c = harry::parseChoices(cfg);
        QCOMPARE(c.value("AQM").size(), 4);
        QCOMPARE(c.value("CHK")[1].name, QString("mcdaq.status & =0;"));
        QVERIFY(!c.contains("AAR_DTC"));
        const Choices o = harry::offeredChoices(c);
        QCOMPARE(o.value("AQM").size(), 3);   // no SN
        QCOMPARE(o.value("DTC").size(), 1);   // only what this bench lists
        QCOMPARE(o.value("APT").size(), 12);  // not listed by this bench: the allowed list
        QCOMPARE(harry::parseChoices(harry::simulatedConfigPage()).value("VEL").size(), 12);
    }
};

QTEST_MAIN(TestRequests)
#include "test_requests.moc"
