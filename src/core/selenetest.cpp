#include "core/selenetest.h"

#include "core/mclstage.h"
#include "core/session.h"

#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QSysInfo>
#include <QTcpSocket>
#include <QTimer>
#include <cmath>

namespace ir {

SeleneTest::SeleneTest(const SeleneTestOptions& o, QObject* parent) : QObject(parent), m_o(o) {}
SeleneTest::~SeleneTest() { delete m_s; }

void SeleneTest::pause(int ms) {
    QEventLoop l;
    QTimer::singleShot(ms, &l, &QEventLoop::quit);
    l.exec();
}

QJsonObject SeleneTest::cmd(const QJsonObject& r, bool wait) {
    QJsonObject a = m_s->handle(r);
    if (wait && a["ok"].toBool() && a["started"].toBool()) {
        m_s->waitIdle(300000);
        const QJsonObject st = m_s->state();
        a["job_ok"] = st["last_ok"];
        if (!st["last_ok"].toBool()) a["job_error"] = st["last_error"];
    }
    return a;
}

void SeleneTest::save() {
    m_report["steps"] = m_steps;
    m_report["finished"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (m_s) {   // the traffic log: every byte both ways (the idle status polls only the first 30 times)
        QJsonArray t;
        int polls = 0;
        for (const auto& e : m_s->log()->since(0, 200000)) {
            if (e.kind != "note" && e.text.contains("stat.htm") && ++polls > 30) continue;
            t.append(e.toJson());
        }
        m_report["traffic"] = t;
    }
    QFile f(m_path);
    if (f.open(QIODevice::WriteOnly)) f.write(QJsonDocument(m_report).toJson(QJsonDocument::Indented));
    QFile s(QString(m_path).replace(".json", ".txt"));
    if (s.open(QIODevice::WriteOnly)) s.write(summary().toUtf8());
}

QString SeleneTest::summary() const {
    QStringList l{QStringLiteral("LibreIR %1 Selene test, %2").arg(LIBREIR_VERSION, m_report["started"].toString())};
    for (const QJsonValue& v : m_steps) {
        const QJsonObject s = v.toObject();
        l << QStringLiteral("%1  %2%3").arg(s["ok"].toBool() ? "OK  " : "FAIL", s["name"].toString(),
                                             s["detail"].toString().isEmpty() ? QString() : ": " + s["detail"].toString());
    }
    return l.join('\n') + '\n';
}

bool SeleneTest::step(const QString& name, const Step& f) {
    if (m_cancel) return false;
    emit line(name + " …");
    QJsonObject data;
    QString detail;
    QElapsedTimer t;
    t.start();
    bool ok = false;
    try {
        ok = f(&data, &detail);
    } catch (...) {
        detail = "exception";
    }
    m_steps.append(QJsonObject{{"name", name}, {"ok", ok}, {"detail", detail}, {"seconds", t.elapsed() / 1000.0},
                               {"time", QDateTime::currentDateTime().toString(Qt::ISODate)}, {"data", data}});
    emit line(QStringLiteral("  %1%2").arg(ok ? "OK" : "FAILED", detail.isEmpty() ? QString() : ": " + detail));
    save();
    return ok;
}

bool SeleneTest::run() {
    const QString stamp = QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
    QDir().mkpath(m_o.outDir);
    m_path = QDir(m_o.outDir).filePath("LibreIR-Selene-test-" + stamp + ".json");
    const bool sim = m_o.host == "selene-sim";
    m_report = {{"version", LIBREIR_VERSION}, {"started", QDateTime::currentDateTime().toString(Qt::ISODate)},
                {"options", QJsonObject{{"host", m_o.host}, {"stage_port", m_o.stagePort}, {"stage_moves", m_o.stageMoves},
                                        {"step_um", m_o.stepUm}, {"cooled", m_o.cooled}, {"buttons", m_o.buttons}}}};
    m_s = new Session(QDir(m_o.outDir).filePath("LibreIR-Selene-test-" + stamp + "-data"));
    if (sim) m_s->setSimTimeScale(0.05);

    step("This computer", [](QJsonObject* d, QString* detail) {
        (*d)["os"] = QSysInfo::prettyProductName();
        (*d)["kernel"] = QSysInfo::kernelVersion();
        (*d)["cpu"] = QSysInfo::currentCpuArchitecture();
        QJsonArray nets;
        for (const QNetworkInterface& i : QNetworkInterface::allInterfaces()) {
            QJsonArray ad;
            for (const QNetworkAddressEntry& e : i.addressEntries())
                ad.append(e.ip().toString() + "/" + QString::number(e.prefixLength()));
            nets.append(QJsonObject{{"name", i.humanReadableName()}, {"up", bool(i.flags() & QNetworkInterface::IsUp)},
                                    {"addresses", ad}});
        }
        (*d)["network"] = nets;
        QJsonArray ports;
        for (const QSerialPortInfo& p : QSerialPortInfo::availablePorts())
            ports.append(QJsonObject{{"name", p.portName()}, {"description", p.description()},
                                     {"manufacturer", p.manufacturer()}, {"serial", p.serialNumber()},
                                     {"vid", p.hasVendorIdentifier() ? QString::number(p.vendorIdentifier(), 16) : QString()},
                                     {"pid", p.hasProductIdentifier() ? QString::number(p.productIdentifier(), 16) : QString()}});
        (*d)["serial_ports"] = ports;
        *detail = QStringLiteral("%1, %2 serial port(s)").arg(QSysInfo::prettyProductName()).arg(ports.size());
        return true;
    });

    m_bench = benchSteps();
    if (m_bench) {
        microscopeSteps();
        if (m_o.buttons) buttonSteps();
        measureStep("Background, sample compartment", 0, 0x4020);
        if (m_o.cooled) measureStep("Background, microscope detector", 1, 0x4060);
        cmd({{"cmd", "set"}, {"channel", 0}, {"detector", 0x4020}});
    }

    if (m_o.stagePort != "none") {
        QString port = sim ? QStringLiteral("sim") : m_o.stagePort;
        if (port.isEmpty())
            step("Find the stage's serial port", [this, &port](QJsonObject* d, QString* detail) {
                port = findStagePort(d);
                *detail = port.isEmpty() ? QStringLiteral("no port answered as the stage") : "the stage is on " + port;
                return !port.isEmpty();
            });
        if (!port.isEmpty()) stageSteps(port);
    }

    if (camera && !sim) {   // the simulator has no camera to test (and the cameras of this computer are not Selene's)
        if (m_bench) cmd({{"cmd", "microscope"}, {"set", "vis"}});   // the camera sees through the visible path
        step("Camera", [this](QJsonObject* d, QString* detail) {
            const QJsonArray cams = camera(m_o.outDir);
            (*d)["cameras"] = cams;
            int pics = 0;
            for (const QJsonValue& c : cams) pics += c.toObject().contains("picture");
            *detail = QStringLiteral("%1 camera(s), %2 picture(s)").arg(cams.size()).arg(pics);
            return pics > 0;
        });
        if (m_bench) cmd({{"cmd", "microscope"}, {"set", "ir"}});
    }

    if (m_bench) cmd({{"cmd", "disconnect"}});
    m_report["cancelled"] = m_cancel;
    save();
    emit line(m_cancel ? "Stopped." : "Finished.");
    return !m_cancel;
}

bool SeleneTest::benchSteps() {
    const bool sim = m_o.host == "selene-sim";
    if (!sim)
        step("Network: Selene answers at " + m_o.host, [this](QJsonObject* d, QString* detail) {
            QTcpSocket s;
            s.connectToHost(m_o.host, 80);
            const bool ok = s.waitForConnected(5000);
            (*d)["tcp_80"] = ok;
            if (!ok) (*d)["error"] = s.errorString();
            *detail = ok ? QString() : s.errorString() + " (check the cable and this computer's address, 10.10.0.100)";
            return ok;
        });
    return step("Connect", [this, sim](QJsonObject* d, QString* detail) {
        const QJsonObject r = cmd({{"cmd", "connect"}, {"host", sim ? QStringLiteral("selene-sim") : "selene@" + m_o.host}});
        const QJsonObject st = m_s->state();
        (*d)["answer"] = r;
        (*d)["state"] = st;
        if (!st["connected"].toBool()) {
            *detail = r["job_error"].toString(r["error"].toString("not connected"));
            return false;
        }
        pause(3000);   // a few idle status polls
        (*d)["status"] = m_s->state()["status"];
        *detail = st["identity"].toObject()["instrument"].toString();
        return true;
    });
}

bool SeleneTest::microscopeSteps() {
    return step("Microscope switches and panel", [this](QJsonObject* d, QString* detail) {
        QJsonArray runs;
        int bad = 0;
        auto read = [&](QJsonObject* o) {
            for (const char* w : {"panel", "light"}) {
                const QJsonObject r = cmd({{"cmd", "microscope"}, {"read", w}});
                (*o)[w] = m_s->state()["microscope"].toObject()[w];
                if (!r["job_ok"].toBool()) (*o)[QString(w) + "_error"] = r["job_error"].toString(r["error"].toString());
            }
        };
        QJsonObject before;
        read(&before);
        runs.append(QJsonObject{{"set", "(before)"}, {"after", before}});
        for (const char* s : {"vis", "ir", "trans", "refl", "vis", "ir"}) {
            const QJsonObject r = cmd({{"cmd", "microscope"}, {"set", s}});
            pause(1500);
            QJsonObject after;
            read(&after);
            after["answer"] = m_s->state()["microscope"].toObject()["answer"];
            if (!r["job_ok"].toBool()) {
                ++bad;
                after["error"] = r["job_error"].toString(r["error"].toString());
            }
            runs.append(QJsonObject{{"set", s}, {"after", after}});
        }
        (*d)["runs"] = runs;
        *detail = bad ? QStringLiteral("%1 of 6 switches failed").arg(bad) : QString();
        return bad == 0;
    });
}

bool SeleneTest::buttonSteps() {
    return step("Microscope buttons (operator)", [this](QJsonObject* d, QString*) {
        QJsonArray asks;
        for (const QString& b : {QStringLiteral("Press the IR/VIS button on the microscope, twice, slowly"),
                                 QStringLiteral("Press the reflection/transmission button on the microscope, twice, slowly")}) {
            emit prompt(b, 20);
            QJsonArray reads;
            QElapsedTimer t;
            t.start();
            while (t.elapsed() < 20000 && !m_cancel) {
                cmd({{"cmd", "microscope"}, {"read", "panel"}});
                reads.append(QJsonObject{{"t", t.elapsed() / 1000.0}, {"panel", m_s->state()["microscope"].toObject()["panel"]}});
                pause(500);
            }
            asks.append(QJsonObject{{"asked", b}, {"reads", reads}});
        }
        emit prompt({}, 0);
        (*d)["asks"] = asks;
        return true;
    });
}

bool SeleneTest::measureStep(const QString& name, int channel, int detector) {
    return step(name, [=](QJsonObject* d, QString* detail) {
        const QJsonObject set = cmd({{"cmd", "set"}, {"channel", channel}, {"detector", detector}, {"scans", 4}, {"resolution", "4"}});
        (*d)["set"] = set;
        if (!set["ok"].toBool()) {
            *detail = set["error"].toString();
            return false;
        }
        const QJsonObject r = cmd({{"cmd", "background"}, {"name", channel ? "test_microscope" : "test_compartment"}});
        (*d)["answer"] = r;
        (*d)["status"] = m_s->state()["status"];
        if (!r["job_ok"].toBool()) {
            *detail = r["job_error"].toString(r["error"].toString());
            return false;
        }
        const Spectrum b = m_s->background();
        double peak = 0, at = 0;
        for (int i = 0; i < b.size(); ++i)
            if (b.y[i] > peak) peak = b.y[i], at = b.x[i];
        (*d)["points"] = b.size();
        (*d)["peak"] = peak;
        (*d)["peak_at"] = at;
        (*d)["meta"] = b.meta;
        *detail = QStringLiteral("%1 points, highest %2 at %3 cm-1").arg(b.size()).arg(peak, 0, 'g', 4).arg(at, 0, 'f', 0);
        return b.size() > 0;
    });
}

// Each serial port: listen for 2 s (anything the device sends by itself), the control lines, then the stage's
// read-only position request (U C). A number back = the stage.
QString SeleneTest::findStagePort(QJsonObject* d) {
    QJsonArray ports;
    QString found;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
        if (m_cancel) break;
        emit line("  " + info.portName());
        QJsonObject o{{"name", info.portName()}};
        QSerialPort p(info);
        p.setBaudRate(9600);
        p.setDataBits(QSerialPort::Data8);
        p.setParity(QSerialPort::NoParity);
        p.setStopBits(QSerialPort::TwoStop);
        p.setFlowControl(QSerialPort::NoFlowControl);
        if (!p.open(QIODevice::ReadWrite)) {
            o["error"] = p.errorString();
            ports.append(o);
            continue;
        }
        p.setRequestToSend(false);
        p.setDataTerminalReady(false);
        QByteArray heard;
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < 2000)
            if (p.waitForReadyRead(100)) heard += p.readAll();
        const auto pins = p.pinoutSignals();
        o["heard_hex"] = QString::fromLatin1(heard.left(512).toHex(' '));
        o["cts"] = bool(pins & QSerialPort::ClearToSendSignal);
        o["dsr"] = bool(pins & QSerialPort::DataSetReadySignal);
        o["dcd"] = bool(pins & QSerialPort::DataCarrierDetectSignal);
        o["ri"] = bool(pins & QSerialPort::RingIndicatorSignal);
        const QByteArray ask = mcl::readRegister(mcl::PosX);
        QString why;
        if (mcl::checkCommand(ask, &why)) {
            p.clear(QSerialPort::Input);
            p.write(ask);
            p.waitForBytesWritten(1000);
            QByteArray ans;
            t.restart();
            while (t.elapsed() < 1500 && !ans.contains('\r'))
                if (p.waitForReadyRead(100)) ans += p.readAll();
            o["position_answer_hex"] = QString::fromLatin1(ans.left(256).toHex(' '));
            bool num = false;
            ans.trimmed().toLongLong(&num);
            o["stage"] = num;
            if (num && found.isEmpty()) found = info.portName();
        }
        p.close();
        ports.append(o);
    }
    (*d)["ports"] = ports;
    return found;
}

bool SeleneTest::waitStage(double x, double y, int timeoutMs, double* seconds) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs && !m_cancel) {
        const QJsonObject s = m_s->handle({{"cmd", "stage"}})["stage"].toObject();
        if (!s["moving"].toBool() && std::abs(s["x"].toDouble() - x) < 2 && std::abs(s["y"].toDouble() - y) < 2) {
            *seconds = t.elapsed() / 1000.0;
            return true;
        }
        pause(200);
    }
    *seconds = t.elapsed() / 1000.0;
    return false;
}

bool SeleneTest::stageSteps(const QString& port) {
    if (!step("Stage: connect on " + port, [&](QJsonObject* d, QString* detail) {
            const QJsonObject r = m_s->handle({{"cmd", "stage"}, {"connect", port}});
            (*d)["answer"] = r;
            if (!r["ok"].toBool()) *detail = r["error"].toString();
            else *detail = QStringLiteral("at X %1, Y %2 µm").arg(r["stage"].toObject()["x"].toDouble()).arg(r["stage"].toObject()["y"].toDouble());
            return r["ok"].toBool();
        }))
        return false;
    step("Stage: position, 10 reads", [this](QJsonObject* d, QString*) {
        QJsonArray a;
        for (int i = 0; i < 10; ++i) {
            a.append(m_s->handle({{"cmd", "stage"}})["stage"].toObject());
            pause(500);
        }
        (*d)["reads"] = a;
        return true;
    });
    if (!m_o.stageMoves) return true;
    const QJsonObject s0 = m_s->handle({{"cmd", "stage"}})["stage"].toObject();
    const double x0 = s0["x"].toDouble(), y0 = s0["y"].toDouble();
    const QJsonObject tr = s0["travel"].toObject();
    auto moveAndBack = [&](const QString& name, double dx, double dy) {
        step(name, [&](QJsonObject* d, QString* detail) {
            // away from the nearer end of the travel
            const double sx = x0 + dx > tr["x"].toArray()[1].toDouble() ? -dx : dx;
            const double sy = y0 + dy > tr["y"].toArray()[1].toDouble() ? -dy : dy;
            QJsonArray legs;
            bool ok = true;
            for (const auto& [tx, ty] : {std::pair{x0 + sx, y0 + sy}, std::pair{x0, y0}}) {
                const QJsonObject r = m_s->handle({{"cmd", "stage"}, {"x", tx}, {"y", ty}});
                double secs = 0;
                const bool arrived = r["ok"].toBool() && waitStage(tx, ty, 30000, &secs);
                const QJsonObject at = m_s->handle({{"cmd", "stage"}})["stage"].toObject();
                legs.append(QJsonObject{{"to", QJsonArray{tx, ty}}, {"answer", r}, {"arrived", arrived}, {"seconds", secs},
                                        {"at", at}});
                if (!arrived) {
                    ok = false;
                    *detail = r["ok"].toBool() ? QStringLiteral("did not arrive (at X %1, Y %2)").arg(at["x"].toDouble()).arg(at["y"].toDouble())
                                               : r["error"].toString();
                    break;
                }
                *detail += QStringLiteral("%1%2 s").arg(detail->isEmpty() ? "" : ", ").arg(secs, 0, 'f', 1);
            }
            (*d)["legs"] = legs;
            return ok;
        });
    };
    moveAndBack(QStringLiteral("Stage: X by %1 µm and back").arg(m_o.stepUm), m_o.stepUm, 0);
    moveAndBack(QStringLiteral("Stage: Y by %1 µm and back").arg(m_o.stepUm), 0, m_o.stepUm);
    moveAndBack("Stage: X and Y by 10 µm and back", 10, 10);
    step("Stage: joystick on, 5 s, off", [this](QJsonObject* d, QString* detail) {
        const QJsonObject on = m_s->handle({{"cmd", "stage"}, {"joystick", true}});
        pause(5000);
        const QJsonObject off = m_s->handle({{"cmd", "stage"}, {"joystick", false}});
        pause(1000);
        (*d)["on"] = on;
        (*d)["off"] = off;
        (*d)["after"] = m_s->handle({{"cmd", "stage"}})["stage"].toObject();
        if (!on["ok"].toBool() || !off["ok"].toBool()) *detail = on["error"].toString(off["error"].toString());
        return on["ok"].toBool() && off["ok"].toBool();
    });
    return true;
}

}  // namespace ir
