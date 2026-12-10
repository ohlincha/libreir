// Health: the bench's reports mapped to green / yellow / red per part, the pages parsed, the simulators' faults.
#include "core/harry.h"
#include "core/health.h"
#include "core/session.h"

#include <QJsonArray>
#include <QTcpServer>
#include <QTcpSocket>
#include <atomic>
#include <thread>
#include <QtTest>

using namespace ir;
using health::Level;

static QJsonObject partOf(const QJsonObject& h, const QString& id) {
    for (const QJsonValue& v : h["parts"].toArray())
        if (v.toObject()["id"].toString() == id) return v.toObject();
    return {};
}

class TestHealth : public QObject {
    Q_OBJECT
private slots:
    void diagnosticRowCodes() {
        QCOMPARE(health::diagLevel("DIAG_SRC", "OK"), Level::Green);
        QCOMPARE(health::diagLevel("DIAG_LSR", " ok "), Level::Green);
        QCOMPARE(health::diagLevel("DIAG_SRC", "something else"), Level::Yellow);   // not known: yellow, shown as read
        QCOMPARE(health::diagLevel("DIAG_SCN", ""), Level::Yellow);
        QCOMPARE(health::diagLevel("DIAG_RDY", "not ready"), Level::Red);            // the bench is not ready
        QCOMPARE(health::diagLevel("DIAG_NEW", "OK"), Level::Green);
        QCOMPARE(health::diagPart("DIAG_SRC"), QString("source"));
        QCOMPARE(health::diagPart("DIAG_LSR"), QString("laser"));
        QCOMPARE(health::diagPart("DIAG_SCN"), QString("interferometer"));
        QCOMPARE(health::diagPart("DIAG_DTC"), QString("detector"));
        QCOMPARE(health::diagPart("DIAG_AUU"), QString("automation"));
        QCOMPARE(health::diagPart("DIAG_RDY"), QString("ready"));
        QCOMPARE(health::diagPart("DIAG_NEW"), QString());
    }
    void messageAndVacuumCodes() {
        QCOMPARE(health::messageLevel("NOERR", "No error"), Level::Green);
        QCOMPARE(health::messageLevel("", "something"), Level::Yellow);
        for (int c : {1, 2, 0x101, 0x102}) QCOMPARE(health::vacuumLevel(c), Level::Green);
        QCOMPARE(health::vacuumLevel(-1), Level::Grey);
        QCOMPARE(health::vacuumLevel(3), Level::Yellow);
        QCOMPARE(health::vacuumLevel(0x104), Level::Yellow);
    }
    void sallyTexts() {
        QString p;
        QCOMPARE(health::sallyLevel("Laser A missing", &p), Level::Red);
        QCOMPARE(p, QString("laser"));
        QCOMPARE(health::sallyLevel("No pressure", &p), Level::Red);
        QCOMPARE(p, QString("air"));
        QCOMPARE(health::sallyLevel("Optics power failure", &p), Level::Red);
        QCOMPARE(p, QString("electronics"));
        QCOMPARE(health::sallyLevel("Beamsplitter not in position", &p), Level::Red);
        QCOMPARE(p, QString("interferometer"));
        QCOMPARE(health::sallyLevel("Scanner in adjust mode", &p), Level::Yellow);
        QCOMPARE(p, QString("interferometer"));
        QCOMPARE(health::sallyLevel("Signal too large for ADC", &p), Level::Yellow);
        QCOMPARE(p, QString("detector"));
        QCOMPARE(health::sallyLevel("Something new", &p), Level::Yellow);
        QCOMPARE(p, QString("messages"));
    }
    void pages() {   // Harry's structure (synthetic text)
        const QByteArray diag = "<TABLE>\n<TR><TD ID=DIAG_SCN><A HREF=\"/diag_scan.htm\">\nScanner</A></TD>\n"
                                "<TD BGCOLOR=#8FBC8F>OK</TD></TR>\n<TR><TD ID=DIAG_SRC><A HREF=\"/diag_SRC.htm\">\nIR Source"
                                "</A></TD>\n<TD BGCOLOR=#FFFF00>Odd</TD></TR>\n</TABLE>";
        const QJsonArray rows = harry::parseDiagnosticRows(diag);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].toObject()["id"].toString(), QString("DIAG_SCN"));
        QCOMPARE(rows[0].toObject()["name"].toString(), QString("Scanner"));
        QCOMPARE(rows[0].toObject()["result"].toString(), QString("OK"));
        QCOMPARE(rows[1].toObject()["color"].toString(), QString("#FFFF00"));
        const QByteArray msg = "<FIELDSET><LEGEND><B>Messages</B></LEGEND>\n<TABLE BORDER>\n<TR BGCOLOR=#8FBC8F>\n"
                               "<TH ID=NOERR>No error</TH></TR></TABLE></FIELDSET>";
        const QJsonArray m = harry::parseMessages(msg);
        QCOMPARE(m.size(), 1);
        QCOMPARE(m[0].toObject()["id"].toString(), QString("NOERR"));
        QCOMPARE(m[0].toObject()["text"].toString(), QString("No error"));
    }
    void evaluateHarry() {
        BenchStatus st;
        st.vacuumBench = 2;
        st.vacuumSample = 1;
        QJsonObject report{{"diag", QJsonArray{QJsonObject{{"id", "DIAG_SRC"}, {"name", "IR Source"}, {"result", "OK"}},
                                               QJsonObject{{"id", "DIAG_LSR"}, {"name", "HeNe Laser"}, {"result", "OK"}}}},
                           {"messages", QJsonArray{QJsonObject{{"id", "NOERR"}, {"text", "No error"}}}}};
        QJsonObject h = health::evaluate("harry", false, report, st);
        QCOMPARE(h["level"].toString(), QString("grey"));
        h = health::evaluate("harry", true, report, st);
        QCOMPARE(h["level"].toString(), QString("green"));   // a vented sample compartment is no fault
        QVERIFY(!partOf(h, "vacuum").isEmpty());
        QVERIFY(partOf(health::evaluate("selene", true, report, st), "vacuum").isEmpty());
        QJsonArray d = report["diag"].toArray();
        d[0] = QJsonObject{{"id", "DIAG_SRC"}, {"name", "IR Source"}, {"result", "Lifetime"}};
        report["diag"] = d;
        h = health::evaluate("harry", true, report, st);
        QCOMPARE(h["level"].toString(), QString("yellow"));
        QCOMPARE(partOf(h, "source")["state"].toString(), QString("Unknown"));
        QCOMPARE(partOf(h, "source")["values"].toArray()[0].toObject()["value"].toString(), QString("Lifetime"));
        d.append(QJsonObject{{"id", "DIAG_RDY"}, {"name", "Instrument Ready"}, {"result", "Not ready"}});
        report["diag"] = d;
        h = health::evaluate("harry", true, report, st);
        QCOMPARE(h["level"].toString(), QString("red"));
        QCOMPARE(partOf(h, "ready")["level"].toString(), QString("red"));
        st.vacuumBench = 7;
        report["diag"] = QJsonArray{QJsonObject{{"id", "DIAG_SRC"}, {"name", "IR Source"}, {"result", "OK"}}};
        QCOMPARE(health::evaluate("harry", true, report, st)["level"].toString(), QString("yellow"));
    }
    void evaluateSally() {
        QJsonObject h = health::evaluate("sally", true, QJsonObject{{"faults", QJsonArray()}}, BenchStatus());
        QCOMPARE(h["level"].toString(), QString("green"));
        QCOMPARE(h["parts"].toArray().size(), 6);
        h = health::evaluate("sally", true, QJsonObject{{"faults", QJsonArray{"Scanner in adjust mode"}}}, BenchStatus());
        QCOMPARE(h["level"].toString(), QString("yellow"));
        QCOMPARE(partOf(h, "interferometer")["level"].toString(), QString("yellow"));
        h = health::evaluate("sally", true, QJsonObject{{"faults", QJsonArray{"Laser A missing", "Something new"}}}, BenchStatus());
        QCOMPARE(h["level"].toString(), QString("red"));
        QCOMPARE(partOf(h, "messages")["state"].toString(), QString("Unknown"));
    }
    void simulators() {   // every simulator gives each state; diag.htm and msg.htm only (the allowlist)
        for (const char* host : {"sim", "selene-sim", "sally-sim"}) {
            Session s;
            s.setSimTimeScale(0.02);
            s.setPollInterval(0);
            QVERIFY(s.handle({{"cmd", "connect"}, {"host", host}})["ok"].toBool());
            QVERIFY(s.waitIdle(20000));
            QVERIFY2(s.state()["connected"].toBool(), host);
            QCOMPARE(s.state()["health"].toObject()["level"].toString(), QString("green"));
            // a fault again after none (Sally's repeated text was once taken as already said: green)
            const QStringList levels{"yellow", "green", "yellow", "red", "green", "red", "green"};
            const QStringList faults{"warning", "none", "warning", "error", "none", "error", "none"};
            for (int i = 0; i < faults.size(); ++i) {
                const QJsonObject r = s.handle({{"cmd", "sim"}, {"fault", faults[i]}});
                QVERIFY(r["ok"].toBool());
                QVERIFY(r["started"].toBool());   // a job: the API and the CLI wait for it
                QVERIFY(s.waitIdle(20000));
                QCOMPARE(s.state()["last_ok"].toBool(), true);
                QCOMPARE(s.state()["health"].toObject()["level"].toString() + " " + host, levels[i] + " " + host);
            }
            QVERIFY(s.handle({{"cmd", "health"}, {"check", true}})["ok"].toBool());
            QVERIFY(s.waitIdle(20000));
            QVERIFY(s.state()["last_ok"].toBool());
        }
    }
    void simRequestCheckedFirst() {   // a refused sim request changes nothing; nothing while the driver is replaced
        Session s;
        s.setSimTimeScale(0.02);
        s.setPollInterval(0);
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", "sim"}})["ok"].toBool());
        QVERIFY(s.waitIdle(20000));
        QVERIFY(!s.handle({{"cmd", "sim"}, {"sample", true}, {"fault", "bogus"}})["ok"].toBool());
        QCOMPARE(s.handle({{"cmd", "sim"}})["sample"].toBool(), false);
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", "sally-sim"}})["ok"].toBool());
        const QJsonObject r = s.handle({{"cmd", "sim"}, {"sample", true}});
        QVERIFY(!r["ok"].toBool());
        QVERIFY(r["error"].toString().contains("connect"));
        QVERIFY(s.waitIdle(20000));
        QVERIFY(s.state()["connected"].toBool());
    }
    void diagRowsStayInTheirRow() {   // a one-cell row before a result row must not swallow it
        const QByteArray diag = "<TABLE><TR><TD COLSPAN=2>List</TD></TR>\n<TR><TD ID=DIAG_RDY><A HREF=\"/diag_rdy.htm\">\n"
                                "Instrument Ready</A></TD>\n<TD BGCOLOR=#FF0000>Not ready</TD></TR></TABLE>";
        const QJsonArray rows = harry::parseDiagnosticRows(diag);
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows[0].toObject()["id"].toString(), QString("DIAG_RDY"));
        QCOMPARE(rows[0].toObject()["result"].toString(), QString("Not ready"));
    }
    void noMessagesIsNotOk() {   // the page always has a row: none read is unknown, not green
        BenchStatus st;
        const QJsonObject report{{"diag", QJsonArray{QJsonObject{{"id", "DIAG_SRC"}, {"name", "IR Source"}, {"result", "OK"}}}},
                                 {"messages", QJsonArray()}};
        const QJsonObject h = health::evaluate("selene", true, report, st);
        QCOMPARE(h["level"].toString(), QString("yellow"));
        QCOMPARE(partOf(h, "messages")["level"].toString(), QString("yellow"));
    }
    void truncatedAnswerRefused() {   // Content-Length says more than came: an error, never a part of a page
        std::atomic<int> port{0};
        std::thread server([&port] {
            QTcpServer srv;
            srv.listen(QHostAddress::LocalHost, 0);
            port = srv.serverPort();
            if (!srv.waitForNewConnection(10000)) return;
            QTcpSocket* c = srv.nextPendingConnection();
            c->waitForReadyRead(5000);
            c->readAll();
            c->write("HTTP/1.0 200 OK\r\nContent-Type: text/html\r\nContent-Length: 500\r\n\r\n<TR><TD ID=DIAG_SRC>Source</TD>");
            c->waitForBytesWritten(2000);
            c->disconnectFromHost();
            if (c->state() != QAbstractSocket::UnconnectedState) c->waitForDisconnected(2000);
        });
        while (port == 0) QThread::msleep(5);
        TcpHttpTransport t("127.0.0.1", quint16(port.load()));
        QByteArray body;
        QString type, e;
        QVERIFY(!t.get("/diag.htm", &body, &type, 3000, &e));
        QVERIFY2(e.contains("incomplete"), qPrintable(e));
        server.join();
    }
};

QTEST_MAIN(TestHealth)
#include "test_health.moc"
