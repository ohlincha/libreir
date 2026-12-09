// Selene: the HTTP driver with Selene's lists, its measure request as the vendor software sent it (VM, 2026-12-09), no
// vacuum, the microscope's channel and detector, the microscope switches; and a session on the simulated Selene.
#include "core/bench.h"
#include "core/harry.h"
#include "core/session.h"

#include <QJsonArray>
#include <QTemporaryDir>
#include <QtTest>

using namespace ir;
using M = BenchModel;

class TestSelene : public QObject {
    Q_OBJECT
private slots:
    void requestAsRecorded() {
        ScanSettings s = harry::defaults(M::Selene);
        s.resolution = 2;
        s.scans = 16;
        s.delayMeasure = 5;
        QVERIFY(harry::validate(s, nullptr, M::Selene));
        // the vendor software's background on the bench (operator and form fields as LibreIR sends them)
        const QString bench =
            "/cmd.htm?WRK=1&AMD=7&UWN=1&ITC=0&CNM=Administrator&SNM=&SFM=&DLY=5&DEL=0&RES=2.000000&SRC=101&LPF=10.0&HPF=0"
            "&BMS=1&APT=0x1770&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000&LFW=0.000000&PHR=32.000000&SON=0&PGN=0&OPF=1"
            "&CMA=0&COR=1&LCL=0&LCH=32768&CHN=0&SOT=0&NSS=16&RDX=0&FSS=0&TSR=256&GNS=-1&REP=1&DDM=0&DLR=0";
        QCOMPARE(harry::measureRequest(s, false, 1, -1, M::Selene), bench);
        QVERIFY(harry::checkRequest(bench, nullptr, false, M::Selene));
        QVERIFY(!harry::checkRequest(bench, nullptr, false, M::Harry));   // Harry: CHN 1, ITC 1
        // the microscope: only the detector and the channel change
        s.channel = 1;
        s.detector = 0x4060;
        QString scope = bench;
        scope.replace("DTC=0x4020", "DTC=0x4060").replace("CHN=0", "CHN=1");
        QCOMPARE(harry::measureRequest(s, false, 1, -1, M::Selene), scope);
        QVERIFY(harry::checkRequest(scope, nullptr, false, M::Selene));
        // a channel without its detector is refused
        s.detector = 0x4020;
        QString why;
        QVERIFY(!harry::validate(s, &why, M::Selene));
        QVERIFY(why.contains("microscope"));
    }

    void allowlist() {
        QString why;
        for (const char* v : {"1", "2", "4", "5"})
            QVERIFY(!harry::checkRequest(QString("/cmd.htm?WRK=8&UNI=VAC%3d") + v, &why, false, M::Selene));   // no vacuum
        QVERIFY(harry::checkRequest("/cmd.htm?WRK=8&UNI=VAC%3d4", &why, false, M::Harry));
        for (const char* w : {"ir", "vis", "refl", "trans", "panel", "light"}) {
            QVERIFY(harry::checkRequest(harry::microscopeRequest(w), &why, false, M::Selene));
            QVERIFY(!harry::checkRequest(harry::microscopeRequest(w), &why, false, M::Harry));
        }
        QVERIFY(harry::microscopeRequest("illumination=44").isEmpty());   // setting the light: not before it is seen on Selene
        QCOMPARE(harry::microscopeRequest("vis"), QString("/cmd.htm?WRK=8&UNI=MOT56%3d2"));
        // Check Signal: Harry's form only
        QVERIFY(!harry::checkRequest(harry::checkSignalRequest(harry::defaults(M::Selene)), &why, false, M::Selene));
        // Selene's own limits
        ScanSettings s = harry::defaults(M::Selene);
        s.velocity = "80.0";
        QVERIFY(!harry::validate(s, &why, M::Selene));
        s = harry::defaults(M::Selene);
        s.apertureUm = 12000;
        QVERIFY(harry::validate(s, &why, M::Selene));
        QVERIFY(!harry::validate(s, &why, M::Harry));
        s = harry::defaults(M::Selene);
        s.source = 103;
        QVERIFY(!harry::validate(s, &why, M::Selene));
        // Harry is unchanged: its default request passes, with CHN=1
        QVERIFY(harry::measureRequest(ScanSettings()).contains("&CHN=1&"));
        QVERIFY(harry::checkRequest(harry::measureRequest(ScanSettings()), &why));
    }

    void sessionOnSimulator() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setSimTimeScale(0.02);
        s.setPollInterval(0);
        QJsonObject r = s.handle({{"cmd", "connect"}, {"host", "selene-sim"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(20000));
        QVERIFY2(s.isConnected(), qPrintable(s.state()["last_error"].toString()));
        const QJsonObject st = s.state();
        QCOMPARE(st["instrument"].toString(), QString("selene"));
        const QJsonObject cap = st["capabilities"].toObject();
        QVERIFY(!cap["vacuum"].toBool());
        QVERIFY(!cap["check_signal"].toBool());
        QVERIFY(cap["microscope"].toBool());
        QCOMPARE(cap["choices"].toObject()["CHN"].toArray().size(), 2);
        QCOMPARE(st["settings"].toObject()["source"].toInt(), 101);
        QVERIFY(!s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}})["ok"].toBool() ||
                (s.waitIdle(5000) && !s.state()["last_ok"].toBool()));
        // bench background and sample
        QVERIFY(s.waitIdle(5000));
        QVERIFY(s.handle({{"cmd", "background"}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        s.handle({{"cmd", "sim"}, {"sample", true}});
        QVERIFY(s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        // the microscope: channel and detector together; a new background is needed
        r = s.handle({{"cmd", "set"}, {"channel", 1}});
        QVERIFY(!r["ok"].toBool());
        r = s.handle({{"cmd", "set"}, {"channel", 1}, {"detector", 0x4060}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.handle({{"cmd", "measure"}})["error"].toString().contains("background"));
        // switches and the panel read
        QVERIFY(s.handle({{"cmd", "microscope"}, {"set", "vis"}})["ok"].toBool());
        QVERIFY(s.waitIdle(5000));
        QVERIFY(s.handle({{"cmd", "microscope"}, {"set", "trans"}})["ok"].toBool());
        QVERIFY(s.waitIdle(5000));
        QVERIFY(s.handle({{"cmd", "microscope"}, {"read", "panel"}})["ok"].toBool());
        QVERIFY(s.waitIdle(5000));
        const QJsonObject scope = s.state()["microscope"].toObject();
        QCOMPARE(scope["view"].toString(), QString("vis"));
        QCOMPARE(scope["mode"].toString(), QString("trans"));
        QCOMPARE(scope["panel"].toString(), QString("00001010"));
        QVERIFY(!s.handle({{"cmd", "microscope"}, {"set", "uv"}})["ok"].toBool());
    }
};

QTEST_MAIN(TestSelene)
#include "test_selene.moc"
