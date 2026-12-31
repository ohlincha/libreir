// The microscope stage: the command bytes and the start-up sequence as the vendor software sent them (VM, 2026-12-09),
// the allowlist, moves on the simulator, the ini file, and the session's stage command.
#include "core/mclstage.h"
#include "core/session.h"
#include "core/emulator.h"
#include "core/harry.h"
#include <QHostAddress>

#include <QJsonArray>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

using namespace ir;
using namespace ir::mcl;

// a port that records what is sent and answers like the stand-in controller used in the VM
class RecPort : public Port {
public:
    QByteArrayList sent;
    QByteArray reply;
    bool open(QString*) override { return true; }
    bool send(const QByteArray& b, QString*) override {
        sent << b;
        reply.clear();
        if (b.size() > 2 && b[0] == 'U' && quint8(b[1]) >= 0x40) {
            const QByteArray v = b.mid(2, b.size() - 3);
            reply = (v.isEmpty() ? QByteArray("0") : v) + '\r';
        }
        return true;
    }
    bool receive(int n, QByteArray* out, int) override {
        *out = reply;
        reply.clear();
        return n < 0 ? out->endsWith('\r') : out->size() >= n;
    }
    QString describe() const override { return "rec"; }
};

class TestMcl : public QObject {
    Q_OBJECT
private slots:
    void bytes() {
        QCOMPARE(writeRegister(Ramp, 10), QByteArray("U\x08" "10\r"));
        QCOMPARE(verifyRegister(Ramp, 10), QByteArray("UH10\r"));
        QCOMPARE(writeRegister(SpindleX, 10000), QByteArray("U\r10000\r"));   // register 13 is the CR byte itself
        QCOMPARE(verifyRegister(Resolution, 10), QByteArray("UO10\r"));
        QCOMPARE(readRegister(PosX), QByteArray("UC\r"));
        QCOMPARE(readRegister(PosY), QByteArray("UD\r"));
        QCOMPARE(modeCommand('r'), QByteArray("U\x07r\r"));
        QCOMPARE(statusCommand(), QByteArray("j\r"));
    }

    void startUpAsRecorded() {
        auto* p = new RecPort;
        Stage st{std::unique_ptr<Port>(p), Config()};
        QString e;
        QVERIFY2(st.open(&e), qPrintable(e));
        const QByteArrayList want{"j\r",
                                  QByteArray("U\x08" "10\r"), "UH10\r",
                                  QByteArray("U\x09" "50\r"), "UI50\r",
                                  "U\r10000\r", "UM10000\r",
                                  QByteArray("U\x0e" "10000\r"), "UN10000\r",
                                  QByteArray("U\x0f" "10\r"), "UO10\r",
                                  "UC\r", "UD\r"};
        QCOMPARE(p->sent, want);
    }

    void allowlist() {
        QString why;
        QVERIFY(checkCommand(writeRegister(TargetX, 12345), &why));
        QVERIFY(checkCommand(verifyRegister(TargetY, 0), &why));
        QVERIFY(!checkCommand(writeRegister(2, 5), &why));            // unknown register
        QVERIFY(!checkCommand(writeRegister(PosX, 5), &why));         // positions are read, never written
        QVERIFY(!checkCommand(modeCommand('c'), &why));               // a mode not used
        QVERIFY(!checkCommand(QByteArray("U\x08" "abc\r"), &why));
        QVERIFY(!checkCommand(writeRegister(Speed, 0), &why));
        QVERIFY(!checkCommand(writeRegister(TargetX, -1), &why));
        QVERIFY(!checkCommand("UE\r", &why));
    }

    void moveOnSimulator() {
        Stage st{simulatorPort(0.05), Config()};
        QString e;
        QVERIFY2(st.open(&e), qPrintable(e));
        double x = -1, y = -1;
        QVERIFY(st.where(&x, &y, &e));
        QCOMPARE(x, 0.0);
        QVERIFY(!st.moveTo(80000, 10, &e));   // outside the travel
        QVERIFY(e.contains("travel"));
        QVERIFY(st.moveTo(20000, 1500, &e));
        QVERIFY(st.moving());
        QTRY_VERIFY_WITH_TIMEOUT((st.where(&x, &y, &e), !st.moving()), 5000);
        QCOMPARE(x, 20000.0);
        QCOMPARE(y, 1500.0);
        QVERIFY(st.setJoystick(true, &e));
        QVERIFY(st.joystick());
        QVERIFY(st.setJoystick(false, &e));
        QVERIFY(st.where(&x, &y, &e));
        QCOMPARE(x, 20000.0);   // back to remote without moving
    }

    void resolutionAndIni() {
        QTemporaryDir d;
        QFile f(d.filePath("stage.ini"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("<sections><MCL><PORT>COM2:BAUD=9600 PARITY=n DATA=8 STOP=2</PORT><RAMP>12</RAMP><RES>5</RES>"
                "<SPEED>40</SPEED><SP_X>10000</SP_X><SP_Y>10000</SP_Y><MAX_X>70000.000000</MAX_X></MCL></sections>");
        f.close();
        const Config c = Stage::fromIni(f.fileName());
        QCOMPARE(c.port, QString("COM2"));
        QCOMPARE(c.ramp, 12);
        QCOMPARE(c.resolution, 5);
        QCOMPARE(c.maxX, 70000.0);
        QCOMPARE(c.maxY, 49000.0);
        auto* p = new RecPort;
        Stage st{std::unique_ptr<Port>(p), c};
        QString e;
        QVERIFY(st.open(&e));
        p->sent.clear();
        QVERIFY(st.moveTo(100, 50, &e));   // 0.5 µm per step
        QCOMPARE(p->sent.first(), QByteArray("U\x00" "200\r", 6));
        QVERIFY(p->sent.contains(QByteArray("U\x01" "100\r")));
        QCOMPARE(p->sent.last(), modeCommand('r'));
    }

    void session() {
        QTemporaryDir d;
        Session s(d.path());
        s.setSimTimeScale(0.05);
        QVERIFY(!s.handle({{"cmd", "stage"}, {"x", 10}})["ok"].toBool());
        QJsonObject r = s.handle({{"cmd", "stage"}, {"connect", "sim"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QCOMPARE(r["stage"].toObject()["x"].toDouble(), 0.0);
        r = s.handle({{"cmd", "stage"}, {"x", 1000}, {"y", 2000}});
        QVERIFY(r["ok"].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!s.handle({{"cmd", "stage"}})["stage"].toObject()["moving"].toBool(), 5000);
        r = s.handle({{"cmd", "stage"}, {"dx", -500}});
        QTRY_VERIFY_WITH_TIMEOUT(!s.handle({{"cmd", "stage"}})["stage"].toObject()["moving"].toBool(), 5000);
        r = s.handle({{"cmd", "stage"}});
        QCOMPARE(r["stage"].toObject()["x"].toDouble(), 500.0);
        QCOMPARE(r["stage"].toObject()["y"].toDouble(), 2000.0);
        QVERIFY(!s.handle({{"cmd", "stage"}, {"dx", -1000}})["ok"].toBool());   // below 0
        QVERIFY(s.state()["stage"].toObject()["connected"].toBool());
        QVERIFY(s.handle({{"cmd", "stage"}, {"disconnect", true}})["ok"].toBool());
        QVERIFY(!s.state().contains("stage"));
    }
    // Real and simulated never mix: a stage of the other kind goes when a bench connects, and is refused beside one.
    void stageNeverMixes() {
        QTemporaryDir d;
        Session s(d.path());
        s.setSimTimeScale(0.05);
        s.setPollInterval(0);
        QVERIFY(s.handle({{"cmd", "stage"}, {"connect", "sim"}})["ok"].toBool());
        auto sim = std::make_shared<HarrySimulator>(BenchModel::Harry);   // over HTTP, as a real Harry
        auto emu = std::make_unique<HttpEmulator>(sim);
        QString e;
        QVERIFY(emu->listen(QHostAddress::LocalHost, 0, &e));
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", "127.0.0.1:" + QString::number(emu->port())}})["ok"].toBool());
        QVERIFY(!s.state()["stage"].toObject()["connected"].toBool());   // the simulator's stage went at once
        QVERIFY(s.isActive());
        QVERIFY(!s.handle({{"cmd", "stage"}, {"connect", "sim"}})["ok"].toBool());   // nor while the bench is being connected
        QVERIFY(s.waitIdle(60000));
        QVERIFY2(s.isConnected() && !s.simulated(), qPrintable(s.state()["last_error"].toString()));
        QVERIFY(!s.handle({{"cmd", "stage"}, {"connect", "sim"}})["ok"].toBool());   // beside a real bench
        QVERIFY(s.handle({{"cmd", "disconnect"}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", "selene-sim"}})["ok"].toBool());
        QVERIFY(s.waitIdle(60000) && s.simulated());
        const QJsonObject r = s.handle({{"cmd", "stage"}, {"connect", "nosuchport0"}});   // a real port beside the simulator
        QVERIFY(!r["ok"].toBool());
        QVERIFY2(r["error"].toString().contains("simulator"), qPrintable(r["error"].toString()));
        QVERIFY(s.handle({{"cmd", "stage"}, {"connect", "sim"}})["ok"].toBool());
        s.handle({{"cmd", "disconnect"}});
    }
};

QTEST_MAIN(TestMcl)
#include "test_mcl.moc"
