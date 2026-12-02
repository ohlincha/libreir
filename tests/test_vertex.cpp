// The VERTEX 80v driver: allowlist, status page, and full measurements against the simulator.
#include "core/vertex.h"

#include <QtTest>
#include <cmath>

using namespace ir;

class TestVertex : public QObject {
    Q_OBJECT
private slots:
    void diagnosticsPage() {   // Harry's structure (synthetic text): names inside links, multi-line cells
        const QByteArray html = "<TABLE>\n<TR><TD ID=DIAG_SCN><A HREF=\"/diag_scan.htm\">\nScanner</A></TD>\n"
                                "<TD BGCOLOR=#8FBC8F>OK</TD></TR>\n<TR><TD ID=DIAG_SRC><A HREF=\"/diag_SRC.htm\">\nIR Source"
                                "</A></TD>\n<TD BGCOLOR=#FF0000>not OK</TD></TR>\n</TABLE>";
        const QJsonObject d = ir::vertex::parseDiagnostics(html);
        QCOMPARE(d.size(), 2);
        QCOMPARE(d["Scanner"].toString(), QStringLiteral("OK"));
        QCOMPARE(d["IR Source"].toString(), QStringLiteral("not OK"));
    }
    void allowlist() {
        QString why;
        // OPUS's own requests (2026-12-01)
        const QString recorded = "/cmd.htm?WRK=1&AMD=7&UWN=1&ITC=1&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=103"
                                 "&LPF=10.0&HPF=1&BMS=1&APT=0x1F40&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000&LFW=0.000000"
                                 "&PHR=32.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=10&RDX=0"
                                 "&FSS=0&TSR=256&GNS=1&REP=1&DDM=0&DLR=0";
        ScanSettings s;
        QCOMPARE(vertex::measureRequest(s), recorded);
        QVERIFY2(vertex::checkRequest(recorded, &why), qPrintable(why));
        s.resolution = 2; s.apertureUm = 4000; s.scans = 20;
        QVERIFY(vertex::checkRequest(vertex::measureRequest(s), &why));
        for (const char* ok : {"/stat.htm", "/opuslinks.htm", "/cmd.htm?WRK=8&BRK=2", "/cmd.htm?WRK=8&UNI=VAC%3d4",
                               "/cfg.htm?UTC=1796112536&TIZ=3600&DAL=0&IAM=DCG9YQ4J", "/w3860269.0", "/cmd.htm?WRK=8&UNI=ITC%3d1"})
            QVERIFY2(vertex::checkRequest(ok, &why), ok);
        for (const char* no : {"/cmd.htm?WRK=8&BRK=1" /* Abort: crashed OPUS */, "/cmd.htm?WRK=8&UNI=VAC%3d3", "/rep.htm",
                               "/cmd.htm?WRK=1&RES=1.000000", "/../etc/passwd", "/w1.0x"})
            QVERIFY2(!vertex::checkRequest(no, &why), no);
        s.resolution = 1;
        QVERIFY(!vertex::checkRequest(vertex::measureRequest(s), &why));   // not seen from OPUS
    }

    void statusPage() {
        const QByteArray recorded = "<TR><TD>IStatus</TD><TD ID=MSTCO>SCN</TD></TR><TR><TD>#Rest Scans</TD><TD ID=SRSC>7</TD></TR>"
                                    "<TR><TD>#Pressure Sample Comp</TD><TD ID=PRESSM>1010</TD></TR>"
                                    "<TR><TD>#Status Sample Comp</TD><TD ID=STPRESSM>257</TD></TR>";
        const auto m = vertex::parseStatus(recorded);
        QCOMPARE(m.value("MSTCO"), QString("SCN"));
        QCOMPARE(m.value("SRSC"), QString("7"));
        QCOMPARE(vacuumText(257), QString("venting"));
        QCOMPARE(vacuumText(2), QString("evacuated"));
    }

    void measureOnSimulator() {
        auto sim = std::make_shared<VertexSimulator>();
        sim->setTimeScale(0.02);
        SimHttpTransport io(sim);
        VertexDriver d(&io);
        QJsonObject id;
        QString e;
        QVERIFY2(d.connectBench(&id, &e), qPrintable(e));
        QCOMPARE(id["instrument"].toString(), QString("VERTEX 80V"));
        ScanSettings s;
        std::atomic_bool stop{false};
        QByteArray file;
        Spectrum bg, smp, ab;
        int lastDone = -1;
        QVERIFY2(d.measure(s, [&](int done, int, const BenchStatus&) { lastDone = done; }, stop, &file, &bg, &e), qPrintable(e));
        QVERIFY(lastDone >= 0);
        QCOMPARE(bg.size(), 1866);   // 399.24 .. 3996.24 cm-1 at 4 cm-1, as OPUS
        sim->setSample(true);
        QVERIFY2(d.measure(s, nullptr, stop, &file, &smp, &e), qPrintable(e));
        QVERIFY2(ratio(smp, bg, kAbs, &ab, &e), qPrintable(e));
        // the film's strongest bands come out where they were put
        double x, y;
        QVERIFY(strongestBand(ab, &x, &y, 650, 750));
        QVERIFY2(std::abs(x - 698) < 4 && std::abs(y - 0.97) < 0.1, qPrintable(QStringLiteral("%1 %2").arg(x).arg(y)));
        QVERIFY(strongestBand(ab, &x, &y, 1400, 1550));
        QVERIFY2(std::abs(x - 1493) < 4, qPrintable(QString::number(x)));
        // vacuum: vent the sample room
        QVERIFY(d.vacuum(5, &e));
        BenchStatus st;
        QVERIFY(d.status(&st, &e));
        QCOMPARE(vacuumText(st.vacuumSample), QString("venting"));
        QVERIFY(!d.vacuum(3, &e));
    }
};

QTEST_MAIN(TestVertex)
#include "test_vertex.moc"
