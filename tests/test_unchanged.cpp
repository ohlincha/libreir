// What LibreIR sends to Harry and Selene, held byte for byte: every request of a wide sweep of settings (all of a
// bench's codes, one at a time and in pairs with sample/background and repeats) and the whole order of a connect, a
// background, a sample and a stop, as one checksum each. The checksums were made with LibreIR 0.9.10. A change here
// means a bench gets something it did not get before: only on purpose. (Sally: test_sally, test_sallywire.)
#include "core/bench.h"
#include "core/harry.h"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QtTest>

using namespace ir;
using M = BenchModel;

class Recorder : public SimHttpTransport {
public:
    using SimHttpTransport::SimHttpTransport;
    bool get(const QString& pq, QByteArray* body, QString* type, int timeoutMs, QString* error) override {
        QString q = pq;
        q.replace(QRegularExpression("UTC=\\d+&TIZ=-?\\d+"), "UTC=0&TIZ=0");
        if (q != "/stat.htm") sent << q;   // (how often it is polled depends on the computer)
        return SimHttpTransport::get(pq, body, type, timeoutMs, error);
    }
    QStringList sent;
};

class TestUnchanged : public QObject {
    Q_OBJECT
    static QByteArray sweep(M m, int* n) {
        QCryptographicHash h(QCryptographicHash::Sha256);
        const ScanSettings def = harry::defaults(m);
        QList<ScanSettings> all{def};
        const Choices c = harry::allowedChoices(m);
        for (auto it = c.begin(); it != c.end(); ++it)
            for (const Choice& x : it.value()) {
                ScanSettings s = def;
                const QString k = it.key(), v = x.code;
                if (k == "OPF") s.filter = v.toInt();
                if (k == "SRC") s.source = v.toInt();
                if (k == "APT") s.apertureUm = v.toInt();
                if (k == "DTC") s.detector = v.toInt();
                if (k == "PGN") s.preampSample = v.toInt();
                if (k == "LPF") s.lowPass = v;
                if (k == "RDX") s.waitReady = v.toInt();
                if (k == "VEL") s.velocity = v;
                if (k == "AQM") s.acquisition = v;
                if (k == "CMA") s.correlation = v.toInt();
                if (k == "GNS") s.gainSample = v.toInt();
                if (k == "HPF") s.highPass = v.toInt();
                if (k == "SON") s.trigger = v.toInt();
                if (k == "CHN") s.channel = v.toInt();
                all << s;
            }
        *n = 0;
        for (ScanSettings s : std::as_const(all))
            for (double res : {4.0, 2.0})
                for (double min : {0.0, 1.5})
                    for (bool sample : {false, true})
                        for (int rep : {1, 3}) {
                            s.resolution = res;
                            s.minutes = min;
                            s.repeat = rep;
                            s.repeatDelay = rep > 1 ? 30 : 0;
                            const QString q = harry::measureRequest(s, sample, rep, rep > 1 ? 22 : -1, m);
                            QString why;
                            const bool pass = harry::checkRequest(q, &why, false, m);
                            h.addData((q + (pass ? " yes\n" : " no\n")).toLatin1());
                            ++*n;
                        }
        return h.result().toHex();
    }
private slots:
    void requests_data() {
        QTest::addColumn<int>("model");
        QTest::addColumn<int>("count");
        QTest::addColumn<QByteArray>("sum");
        QTest::newRow("harry") << int(M::Harry) << 1152 << QByteArray("088b8712d865be97b6285774ed2a3e54916d08391a55ec91e2b8e1f02d9081ad");
        QTest::newRow("selene") << int(M::Selene) << 880 << QByteArray("d3c2c4eb843a17a3a887b5ffa7a29b8c33cadc0df7aab3080fd8e07496476ffb");
    }
    void requests() {
        QFETCH(int, model);
        QFETCH(int, count);
        QFETCH(QByteArray, sum);
        int n = 0;
        const QByteArray got = sweep(M(model), &n);
        QCOMPARE(n, count);
        QCOMPARE(got, sum);
    }
    void order_data() {
        QTest::addColumn<int>("model");
        QTest::addColumn<QByteArray>("sum");
        QTest::newRow("harry") << int(M::Harry) << QByteArray("806318717ca3de95e5a408fc6933563b473f51ab0a68b3b74e1eb566427c3876");
        QTest::newRow("selene") << int(M::Selene) << QByteArray("65b9634e9b82f57316e08a9041f32b506030deb5fc4dc67666c33599989ce481");
    }
    void order() {
        QFETCH(int, model);
        QFETCH(QByteArray, sum);
        auto sim = std::make_shared<HarrySimulator>(M(model));
        sim->setTimeScale(0.01);
        Recorder io(sim);
        HarryDriver d(&io, M(model));
        QJsonObject id;
        QString e;
        QVERIFY2(d.connectBench(&id, &e), qPrintable(e));
        ScanSettings s = harry::defaults(M(model));
        s.liveView = false;   // (progress files depend on the timing)
        std::atomic_bool stop{false};
        QByteArray file;
        Spectrum sc;
        HarryDriver::Run run;
        QVERIFY2(d.measure(s, run, nullptr, stop, &file, &sc, &e), qPrintable(e));
        run.sample = true;
        QVERIFY2(d.measure(s, run, nullptr, stop, &file, &sc, &e), qPrintable(e));
        QVERIFY(d.stopScan(&e) && d.abortScan(&e) && d.checkHealth(&e));
        const QByteArray got = QCryptographicHash::hash(io.sent.join('\n').toLatin1(), QCryptographicHash::Sha256).toHex();
        if (got != sum) qWarning().noquote() << io.sent.join('\n');
        QCOMPARE(got, sum);
    }
};

QTEST_MAIN(TestUnchanged)
#include "test_unchanged.moc"
