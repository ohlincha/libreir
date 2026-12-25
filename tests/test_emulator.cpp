// The emulated bench on a real TCP port: LibreIR's driver measures through it as through Harry; the answers have the
// bench's HTTP/1.0 form; the vendor software's preview (WRK=3) and progress files (DDM=1) are simulated; pages can come from a folder.
#include "core/emulator.h"

#include <QTemporaryDir>
#include <QTcpSocket>
#include <QtTest>
#include <thread>

using namespace ir;

class TestEmulator : public QObject {
    Q_OBJECT
    // run blocking client code on another thread while this one serves
    template <class F> void runClient(F f) {
        bool done = false;
        std::thread th([&] { f(); done = true; });
        QTRY_VERIFY_WITH_TIMEOUT(done, 240000);   // (88 s on a slow computer)
        th.join();
    }
private slots:
    void measureOverTcp() {
        auto sim = std::make_shared<HarrySimulator>();
        sim->setTimeScale(0.02);
        HttpEmulator emu(sim);
        QStringList seen;
        emu.onExchange = [&](const QJsonObject& o) { seen << o["request"].toString(); };
        QString e;
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &e), qPrintable(e));
        bool ok = false;
        Spectrum bg;
        runClient([&] {
            TcpHttpTransport io("127.0.0.1", emu.port());
            HarryDriver d(&io);
            QJsonObject id;
            std::atomic_bool stop{false};
            QByteArray file;
            ok = d.connectBench(&id, &e) && d.measure(ScanSettings(), nullptr, stop, &file, &bg, &e);
        });
        QVERIFY2(ok, qPrintable(e));
        QCOMPARE(bg.size(), 1866);
        QVERIFY(seen.contains("GET /opuslinks.htm HTTP/1.1"));
        QVERIFY(seen.last().startsWith("GET /w"));
    }

    void vendorFeatures() {
        auto sim = std::make_shared<HarrySimulator>();
        sim->setTimeScale(0.1);   // slow enough that a poll of a busy computer sees each state
        sim->setSampleFollowsDdm(true);
        QTemporaryDir pages;
        QFile f(pages.filePath("cfg.htm"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("<HTML>from a file</HTML>");
        f.close();
        HttpEmulator emu(sim);
        emu.setPagesDir(pages.path());
        QString e;
        QVERIFY(emu.listen(QHostAddress::LocalHost, 0, &e));
        QMap<QString, QByteArray> got;
        runClient([&] {
            auto get = [&](const QString& pq) {
                QTcpSocket s;
                s.connectToHost("127.0.0.1", emu.port());
                s.waitForConnected(3000);
                s.write("GET " + pq.toLatin1() + " HTTP/1.1\r\nHost: x\r\n\r\n");
                QByteArray all;
                while (s.waitForReadyRead(3000)) all += s.readAll();   // until the server closes
                return all;
            };
            got["cfg"] = get("/cfg.htm?UTC=1&TIZ=0&DAL=0&IAM=X");
            got["preview"] = get("/cmd.htm?WRK=3&RES=4.000000&APT=0x1F40&NSS=1&DDM=0");
            QThread::msleep(200);
            got["stat1"] = get("/stat.htm");
            got["sample"] = get("/cmd.htm?WRK=1&RES=4.000000&APT=0x1F40&NSS=10&DDM=1");
            QByteArray all;
            for (int i = 0; i < 2000 && !(all.contains("ID=IMDAFI>d") && all.contains("ID=MSTCO>SFW")); ++i) {
                QThread::msleep(5);   // poll until both states were seen (slow CI machines need longer)
                all += get("/stat.htm");
            }
            got["stats"] = all;
            got["unknown"] = get("/nothing.htm");
        });
        QVERIFY(got["cfg"].startsWith("HTTP/1.0 200 OK\r\n"));
        QVERIFY(got["cfg"].contains("Server: MicroWeb/1.0"));
        QVERIFY(got["cfg"].endsWith("\r\n\r\n<HTML>from a file</HTML>"));
        QVERIFY(got["preview"].contains("Call stat.htm"));
        QVERIFY(got["stat1"].contains("ID=DAFI>a3457.0"));
        QVERIFY(got["stats"].contains("ID=IMDAFI>d"));
        QVERIFY(got["stats"].contains("ID=MSTCO>SFW"));
        QVERIFY(got["unknown"].startsWith("HTTP/1.0 404"));
        QVERIFY(sim->sampleIn());
    }
};

QTEST_MAIN(TestEmulator)
#include "test_emulator.moc"
