// Multi-user on the simulator: the bench vacuum needs the administrator (also for agents), methods save and load,
// and the usage log and session log follow a signed-in user.
#include "core/methods.h"
#include "core/session.h"
#include "core/usage.h"
#include "core/users.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

using namespace ir;

static bool connectSim(Session& s) {
    s.setSimTimeScale(0.02);
    s.setPollInterval(0);
    s.handle({{"cmd", "connect"}, {"host", "sim"}});
    return s.waitIdle(20000) && s.isConnected();
}

class TestMultiUser : public QObject {
    Q_OBJECT
private slots:
    void benchVacuumNeedsAdmin() {
        QTemporaryDir dir;
        Session s(dir.path());
        QVERIFY(connectSim(s));
        s.setRequireUser(true);
        QVERIFY(s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}})["error"].toString().contains("signed in"));
        s.setUser("Anna Berg", "anna-berg", false);
        QJsonObject r = s.handle({{"cmd", "vacuum"}, {"part", "bench"}, {"action", "vent"}});
        QVERIFY(!r["ok"].toBool());
        QVERIFY(r["error"].toString().contains("administrator"));
        QVERIFY(!s.isActive());   // nothing started, nothing sent
        bool sent = false;
        for (const auto& en : s.log()->since(0, 100000)) sent |= en.kind == "out" && en.text.contains("VAC");
        QVERIFY(!sent);
        // the sample compartment is the user's
        r = s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(30000));
        // the administrator, by password (as an agent would)
        QVERIFY(!s.handle({{"cmd", "admin"}, {"password", "x"}})["ok"].toBool());   // none set yet
        QString e;
        QVERIFY(admin::setPassword(dir.path(), "lab-admin", &e));
        QVERIFY(!s.handle({{"cmd", "admin"}, {"password", "wrong"}})["ok"].toBool());
        QVERIFY(!s.isAdmin());
        QVERIFY(s.handle({{"cmd", "admin"}, {"password", "lab-admin"}})["ok"].toBool());
        QVERIFY(s.isAdmin());
        r = s.handle({{"cmd", "vacuum"}, {"part", "bench"}, {"action", "vent"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(30000));
        QVERIFY(s.handle({{"cmd", "admin"}, {"off", true}})["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "vacuum"}, {"part", "bench"}, {"action", "evacuate"}})["ok"].toBool());
        // a signed-in user's name can't be changed from outside
        QVERIFY(!s.handle({{"cmd", "operator"}, {"name", "Someone"}})["ok"].toBool());
    }

    void directCommandNeedsAdmin() {   // 0.7.2: the administrator's command line
        QCOMPARE(harry::directRequest("msr56=4"), QStringLiteral("/cmd.htm?WRK=8&UNI=MSR56%3d4"));
        QCOMPARE(harry::directRequest(" MSR56 = 4 "), QStringLiteral("/cmd.htm?WRK=8&UNI=MSR56%3d4"));
        QCOMPARE(harry::directRequest("ITC"), QStringLiteral("/cmd.htm?WRK=8&UNI=ITC"));
        QCOMPARE(harry::directRequest("VAL=1e+5"), QStringLiteral("/cmd.htm?WRK=8&UNI=VAL%3d1e%2b5"));   // + is not a space
        QCOMPARE(harry::directCommandText("msr56 = 4"), QStringLiteral("MSR56=4"));
        for (const char* bad : {"", "=4", "MSR56=4&BRK=1", "a b", "MSR56=4=5", "../x", "X", "MSR56\n=4", "MSR56=4 5"})
            QVERIFY2(harry::directRequest(bad).isEmpty(), bad);
        QTemporaryDir dir;
        Session s(dir.path());
        QVERIFY(connectSim(s));
        s.setRequireUser(true);
        s.setUser("Anna Berg", "anna-berg", false);
        QJsonObject r = s.handle({{"cmd", "direct"}, {"command", "MSR56=4"}});
        QVERIFY(!r["ok"].toBool());
        QVERIFY(r["error"].toString().contains("administrator"));
        QVERIFY(!s.state().contains("direct"));
        bool sent = false;
        for (const auto& en : s.log()->since(0, 100000)) sent |= en.kind == "out" && en.text.contains("UNI=MSR");
        QVERIFY(!sent);
        s.setUser("Admin", "admin", true);
        QVERIFY(!s.handle({{"cmd", "direct"}, {"command", "MSR56=4&BRK=1"}})["ok"].toBool());
        r = s.handle({{"cmd", "direct"}, {"command", "MSR56=4"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(20000));
        const QJsonArray d = s.state()["direct"].toArray();
        QCOMPARE(d.size(), 1);
        QCOMPARE(d[0].toObject()["command"].toString(), QStringLiteral("MSR56=4"));
        QVERIFY(d[0].toObject().contains("answer"));
        for (const auto& en : s.log()->since(0, 100000)) sent |= en.kind == "out" && en.text.contains("UNI=MSR56%3d4");
        QVERIFY(sent);
        QVERIFY(s.state()["capabilities"].toObject()["direct_command"].toBool());
        // past 50 the list keeps the last 50 and the count still grows (the window shows new answers)
        for (int i = 0; i < 51; ++i) {
            QVERIFY(s.handle({{"cmd", "direct"}, {"command", "ITC=1"}})["ok"].toBool());
            QVERIFY(s.waitIdle(20000));
        }
        QCOMPARE(s.state()["direct"].toArray().size(), 50);
        QCOMPARE(s.state()["direct_count"].toInt(), 52);
        // administrator mode off: the history goes, commands are refused; nobody signed in: refused
        QVERIFY(s.handle({{"cmd", "admin"}, {"off", true}})["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "direct"}, {"command", "ITC=1"}})["ok"].toBool());
        s.setUser("Admin", "admin", true);
        QCOMPARE(s.state()["direct"].toArray().size(), 0);
        s.clearUser();
        QVERIFY(s.handle({{"cmd", "direct"}, {"command", "ITC=1"}})["error"].toString().contains("signed in"));
    }

    void defaultsAtSignInAndOut() {   // 0.4.5: every session starts from the defaults, admin-level ones included
        QTemporaryDir dir;
        Session s(dir.path());
        s.setUser("Admin", "admin", true);
        QJsonObject r = s.handle({{"cmd", "set"}, {"resolution", 2}, {"scans", 32}, {"phase_resolution", 16}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.state()["settings"].toObject() != ScanSettings().toJson());
        s.loadDefaults();
        QCOMPARE(s.state()["settings"].toObject(), ScanSettings().toJson());
        QVERIFY(s.state()["method"].toObject().isEmpty() || !s.state()["method"].toObject()["matches_settings"].toBool());
    }

    void methods() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setUser("Anna Berg", "anna-berg", false);
        QJsonObject r = s.handle({{"cmd", "set"}, {"resolution", 2}, {"scans", 32}, {"aperture_mm", 4}, {"low", 600},
                                  {"high", 3800}, {"repeat", 3}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        const QJsonObject want = s.state()["settings"].toObject();
        r = s.handle({{"cmd", "method_save"}, {"name", "Polymer film"}, {"note", "thin films, 4 mm"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        const QString path = dir.path() + "/anna-berg/methods/polymer-film.json";
        QVERIFY(QFile::exists(path));
        QVERIFY(!s.handle({{"cmd", "method_save"}, {"name", "Polymer film"}})["ok"].toBool());   // exists
        Method m;
        QString e;
        QVERIFY(readMethod(path, &m, &e));
        QCOMPARE(m.name, QString("Polymer film"));
        QCOMPARE(m.note, QString("thin films, 4 mm"));
        QJsonObject userWant = want;   // a user's method: the user's settings only
        for (const QString& k : Session::adminSettings()) userWant.remove(k);
        userWant["zero_filling"] = 2;   // and the calculation
        userWant["apodization"] = "bh3";
        userWant["phase"] = "magnitude";
        QCOMPARE(m.settings, userWant);
        // back to the defaults, then load it
        s.handle({{"cmd", "set"}, {"resolution", 4}, {"scans", 10}, {"aperture_mm", 8}, {"low", 400}, {"high", 4000},
                  {"repeat", 1}});
        QVERIFY(s.state()["settings"].toObject() != want);
        QVERIFY(!s.state()["method"].toObject()["matches_settings"].toBool());
        r = s.handle({{"cmd", "method_load"}, {"name", "polymer film"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QCOMPARE(s.state()["settings"].toObject(), want);
        QVERIFY(s.state()["method"].toObject()["matches_settings"].toBool());
        QVERIFY(s.handle({{"cmd", "method_load"}, {"path", path}})["ok"].toBool());
        // a file that isn't a method, or has a value the bench doesn't take
        QVERIFY(!s.handle({{"cmd", "method_load"}, {"path", dir.path() + "/nothing.json"}})["ok"].toBool());
        m.settings["resolution"] = 1;
        QVERIFY(saveMethod(dir.path() + "/odd.json", m, &e));
        QVERIFY(!s.handle({{"cmd", "method_load"}, {"path", dir.path() + "/odd.json"}})["ok"].toBool());
        QCOMPARE(s.state()["settings"].toObject(), want);   // unchanged
        // lab methods: the administrator writes, everyone reads
        QVERIFY(!s.handle({{"cmd", "method_save"}, {"name", "KBr pellet"}, {"lab", true}})["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "method_save"}, {"name", "KBr"}, {"path", dir.path() + "/methods/kbr.json"}})["ok"].toBool());
        QVERIFY(!QFile::exists(dir.path() + "/methods/kbr.json"));
        s.setUser("Admin", "admin", true);
        QVERIFY(s.handle({{"cmd", "method_save"}, {"name", "KBr pellet"}, {"lab", true}})["ok"].toBool());
        s.setUser("Anna Berg", "anna-berg", false);
        const QJsonArray list = s.handle({{"cmd", "methods"}})["methods"].toArray();
        QCOMPARE(list.size(), 2);
        QCOMPARE(list[0].toObject()["name"].toString(), QString("Polymer film"));
        QVERIFY(!list[0].toObject()["lab"].toBool());
        QCOMPARE(list[1].toObject()["name"].toString(), QString("KBr pellet"));
        QVERIFY(list[1].toObject()["lab"].toBool());
        QVERIFY(s.handle({{"cmd", "method_load"}, {"name", "KBr pellet"}})["ok"].toBool());
        QVERIFY(s.state()["method"].toObject()["lab"].toBool());
    }

    void methodsKeepCalculation() {   // zero filling and apodization: saved in and loaded from user and lab methods
        QTemporaryDir dir;
        Session s(dir.path());
        s.setUser("Anna Berg", "anna-berg", false);
        QVERIFY(!s.handle({{"cmd", "set"}, {"phase", "power"}})["ok"].toBool());
        QJsonObject r = s.handle({{"cmd", "set"}, {"zero_filling", 4}, {"apodization", "happ-genzel"}, {"phase", "mertz"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.handle({{"cmd", "method_save"}, {"name", "Fine"}})["ok"].toBool());
        Method m;
        QString e;
        QVERIFY(readMethod(dir.path() + "/anna-berg/methods/fine.json", &m, &e));
        QCOMPARE(m.settings["zero_filling"].toInt(), 4);
        QCOMPARE(m.settings["apodization"].toString(), QString("happ-genzel"));
        QCOMPARE(m.settings["phase"].toString(), QString("mertz"));
        QVERIFY(s.state()["method"].toObject()["matches_settings"].toBool());
        s.handle({{"cmd", "set"}, {"phase", "magnitude"}});
        QVERIFY(!s.state()["method"].toObject()["matches_settings"].toBool());
        s.handle({{"cmd", "set"}, {"zero_filling", 2}, {"apodization", "bh3"}});
        QVERIFY(!s.state()["method"].toObject()["matches_settings"].toBool());
        r = s.handle({{"cmd", "method_load"}, {"name", "Fine"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QCOMPARE(s.state()["calculation"].toObject()["zero_filling"].toInt(), 4);
        QCOMPARE(s.state()["calculation"].toObject()["apodization"].toString(), QString("happ-genzel"));
        QCOMPARE(s.state()["calculation"].toObject()["phase"].toString(), QString("mertz"));
        QVERIFY(s.state()["method"].toObject()["matches_settings"].toBool());
        // a lab method
        s.setUser("Admin", "admin", true);
        s.handle({{"cmd", "set"}, {"zero_filling", 8}, {"apodization", "boxcar"}});
        QVERIFY(s.handle({{"cmd", "method_save"}, {"name", "Lab fine"}, {"lab", true}})["ok"].toBool());
        s.setUser("Anna Berg", "anna-berg", false);
        s.handle({{"cmd", "set"}, {"zero_filling", 2}, {"apodization", "bh3"}});
        QVERIFY(s.handle({{"cmd", "method_load"}, {"name", "Lab fine"}})["ok"].toBool());
        QCOMPARE(s.state()["calculation"].toObject()["zero_filling"].toInt(), 8);
        QCOMPARE(s.state()["calculation"].toObject()["apodization"].toString(), QString("boxcar"));
        // an older method without them: the calculation stays as it is; a bad value is refused
        m.settings.remove("zero_filling");
        m.settings.remove("apodization");
        QVERIFY(saveMethod(dir.path() + "/old.json", m, &e));
        QVERIFY(s.handle({{"cmd", "method_load"}, {"path", dir.path() + "/old.json"}})["ok"].toBool());
        QCOMPARE(s.state()["calculation"].toObject()["zero_filling"].toInt(), 8);
        m.settings["zero_filling"] = 3;
        QVERIFY(saveMethod(dir.path() + "/bad.json", m, &e));
        QVERIFY(!s.handle({{"cmd", "method_load"}, {"path", dir.path() + "/bad.json"}})["ok"].toBool());
    }

    void adminSettings() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setRequireUser(true);
        s.setUser("Anna Berg", "anna-berg", false);
        // a user: the user's settings yes, the administrator's no (the same value is fine)
        QVERIFY(s.handle({{"cmd", "set"}, {"resolution", 2}, {"repeat", 2}, {"delay_measure", 5}})["ok"].toBool());
        const QString vel = s.state()["settings"].toObject()["velocity"].toString();
        QJsonObject r = s.handle({{"cmd", "set"}, {"velocity", 20}});
        QVERIFY(!r["ok"].toBool());
        QVERIFY2(r["error"].toString().contains("administrator"), qPrintable(r["error"].toString()));
        QVERIFY(!s.handle({{"cmd", "set"}, {"gain_sample", 4}, {"resolution", 4}})["ok"].toBool());
        QCOMPARE(s.state()["settings"].toObject()["resolution"].toDouble(), 2.0);   // nothing applied
        QVERIFY(s.handle({{"cmd", "set"}, {"velocity", vel}})["ok"].toBool());
        // the administrator can, and saves a lab method with them
        s.setUser("Admin", "admin", true);
        QVERIFY(s.handle({{"cmd", "set"}, {"velocity", 20}, {"gain_sample", 4}, {"preamp_sample", 2}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "method_save"}, {"name", "ATR"}, {"lab", true}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "set"}, {"velocity", 10}, {"gain_sample", 1}, {"preamp_sample", 0}})["ok"].toBool());
        // a user loading the lab method gets its values, and cannot change them
        s.setUser("Anna Berg", "anna-berg", false);
        QVERIFY(s.handle({{"cmd", "method_load"}, {"name", "ATR"}})["ok"].toBool());
        QJsonObject st = s.state()["settings"].toObject();
        QCOMPARE(st["velocity"].toString(), QString("20.0"));
        QCOMPARE(st["gain_sample"].toInt(), 4);
        QCOMPARE(st["preamp_sample"].toInt(), 2);
        QVERIFY(!s.handle({{"cmd", "set"}, {"gain_sample", 1}})["ok"].toBool());
        // a user's own method keeps the user's settings only; admin values in one are ignored with a note
        QVERIFY(s.handle({{"cmd", "method_save"}, {"name", "Mine"}})["ok"].toBool());
        Method m;
        QString e;
        QVERIFY(readMethod(dir.path() + "/anna-berg/methods/mine.json", &m, &e));
        QVERIFY(m.settings.contains("resolution"));
        QVERIFY(!m.settings.contains("velocity"));
        m.settings["velocity"] = 40;
        QVERIFY(saveMethod(dir.path() + "/anna-berg/methods/mine.json", m, &e));
        r = s.handle({{"cmd", "method_load"}, {"name", "Mine"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QCOMPARE(r["ignored"].toArray(), QJsonArray{"velocity"});
        QCOMPARE(s.state()["settings"].toObject()["velocity"].toString(), QString("20.0"));
    }

    void sessionLogLevels() {
        QTemporaryDir dir;
        QDir().mkpath(usage::sessionsDir(dir.path()));
        const QString log = "2026-12-03T10-00-00-anna-berg.jsonl";
        QFile ev(usage::sessionsDir(dir.path()) + "/" + log);
        QVERIFY(ev.open(QIODevice::WriteOnly));
        ev.write(R"({"t":100,"kind":"sign_in","user":"Anna Berg"})" "\n");
        ev.write(R"({"t":105,"kind":"measurement","type":"sample","name":"a","background_age_min":90})" "\n");
        ev.close();
        QFile tr(usage::sessionsDir(dir.path()) + "/2026-12-03T10-00-00-anna-berg.traffic.jsonl");
        QVERIFY(tr.open(QIODevice::WriteOnly));
        auto data = [&](double t, const char* dir, const QByteArray& b) {
            tr.write(QJsonDocument(QJsonObject{{"t", t}, {"kind", "data"}, {"dir", dir}, {"hex", QString::fromLatin1(b.toHex())}})
                         .toJson(QJsonDocument::Compact) + "\n");
        };
        data(101, "out", "GET /msg.htm HTTP/1.1\r\n\r\n");
        data(102, "in", "HTTP/1.1 200 OK\r\n\r\n<HTML>No error</HTML>");
        data(103, "out", "GET /cmd.htm?CMD=X HTTP/1.1\r\n\r\n");
        data(104, "in", "HTTP/1.1 200 OK\r\n\r\n<HTML>Error 12: command not accepted</HTML>");
        tr.close();
        const QVector<QJsonObject> v = usage::readSession(dir.path(), log);
        QCOMPARE(usage::worstLevel(v), 2);
        int errors = 0, warnings = 0;
        for (const QJsonObject& e : v) {
            const int l = usage::level(e);
            if (l == 2) {
                ++errors;
                QVERIFY2(e["text"].toString().contains("Error 12"), qPrintable(e["text"].toString()));   // the reply is marked
            }
            if (l == 1) ++warnings;
        }
        QCOMPARE(errors, 1);     // "No error" is normal
        QCOMPARE(warnings, 1);   // the old background
        QCOMPARE(usage::level(QJsonObject{{"kind", "error"}, {"job", "measure"}, {"error", "timeout"}}), 2);
        QCOMPARE(usage::level(QJsonObject{{"kind", "problem"}, {"note", "x"}}), 1);
        // the usage row keeps the worst level and the duration
        UsageRow r;
        r.start = QDateTime(QDate(2026, 12, 3), QTime(10, 0));
        r.end = QDateTime(QDate(2026, 12, 3), QTime(11, 25));
        r.user = "Anna Berg";
        r.log = log;
        r.worst = usage::worstLevel(v);
        QVERIFY(usage::upsert(dir.path(), r));
        const UsageRow back = usage::read(dir.path()).first();
        QCOMPARE(back.level(), 2);
        QCOMPARE(back.minutes(), 85);
        QVERIFY(usage::toCsv({back}).contains(",85,"));
    }

    void usageLog() {
        QTemporaryDir dir;
        Session s(dir.path());
        QVERIFY(connectSim(s));
        UsageRecorder rec(&s);
        s.setRequireUser(true);
        s.setUser("Anna Berg", "anna-berg", false);
        QString e;
        QVERIFY2(rec.signIn("Anna Berg", "anna-berg", "Ohlin group", false, &e), qPrintable(e));
        QVERIFY(rec.active());
        QCOMPARE(usage::read(dir.path()).size(), 1);   // the row is there from the start
        s.handle({{"cmd", "background"}});
        QVERIFY(s.waitIdle(30000));
        s.handle({{"cmd", "sim"}, {"sample", true}});
        s.handle({{"cmd", "sample"}, {"name", "film"}});
        s.handle({{"cmd", "measure"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(QFile::exists(dir.path() + "/anna-berg/" + QDate::currentDate().toString("yyyy-MM-dd") + "/film_001.csv"));
        s.handle({{"cmd", "check_signal"}, {"count", 2}});
        QVERIFY(s.waitIdle(30000));
        s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(!s.vacuumNote().isEmpty());   // vented now, background evacuated: a note, measuring still allowed
        rec.problem("Signal low, ATR crystal?");
        QTest::qWait(50);
        rec.signOut("auto sign-out");
        QVERIFY(!rec.active());
        const QVector<UsageRow> rows = usage::read(dir.path());
        QCOMPARE(rows.size(), 1);
        const UsageRow r = rows[0];
        QCOMPARE(r.user, QString("Anna Berg"));
        QCOMPARE(r.group, QString("Ohlin group"));
        QCOMPARE(r.slug, QString("anna-berg"));
        QCOMPARE(r.spectra, 2);   // background and the sample
        QVERIFY(r.signal > 0);
        QCOMPARE(r.problems, QStringList({"Signal low, ATR crystal?"}));
        QCOMPARE(r.ended, QString("auto sign-out"));
        QVERIFY2(r.vacuum.startsWith("sample compartment vent"), qPrintable(r.vacuum));
        QVERIFY(r.flagged());
        QVERIFY(r.end >= r.start);
        // the session log: sign-in, measurements with settings and files, vacuum, Check signal, problem, sign-out,
        // and the traffic
        const QVector<QJsonObject> ev = usage::readSession(dir.path(), r.log);
        QStringList kinds;
        for (const QJsonObject& o : ev) kinds << o["kind"].toString();
        for (const char* k : {"sign_in", "measurement", "check_signal", "vacuum", "vacuum_state", "problem", "sign_out", "traffic"})
            QVERIFY2(kinds.contains(k), k);
        QCOMPARE(kinds.first(), QString("sign_in"));
        bool withSettings = false, statusShown = false;
        for (const QJsonObject& o : ev) {
            if (o["kind"] == "measurement") withSettings |= o["settings"].toObject()["resolution"].toDouble() == 4 &&
                                                            o["file"].toString().endsWith(".0");
            if (o["kind"] == "traffic") statusShown |= o["dir"] == "out" && o["text"].toString() == "/stat.htm";
        }
        QVERIFY(withSettings);
        QVERIFY(!statusShown);   // the idle polling is left out
        QVERIFY(usage::describe(ev.first()).startsWith("Signed in: Anna Berg"));
        // traffic stops going to the file after sign-out
        QVERIFY(s.log()->file().isEmpty());
        // a second session, signed out normally, nothing vented
        s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "evacuate"}});
        QVERIFY(s.waitIdle(30000));
        QTest::qWait(1100);   // another start second
        QVERIFY(rec.signIn("Chen Wei", "chen-wei", "", false, &e));
        rec.signOut("signed out");
        const QVector<UsageRow> rows2 = usage::read(dir.path());
        QCOMPARE(rows2.size(), 2);
        QCOMPARE(rows2[1].user, QString("Chen Wei"));
        QVERIFY2(!rows2[1].vacuum.contains("vent"), qPrintable(rows2[1].vacuum));   // evacuating or evacuated
        QVERIFY(!rows2[1].flagged());
        // CSV with commas and quotes survives
        UsageRow odd = rows2[1];
        odd.log = "x.jsonl";
        odd.problems = QStringList{"a, \"b\""};
        QVERIFY(usage::upsert(dir.path(), odd));
        QCOMPARE(usage::read(dir.path()).last().problems, QStringList{"a, \"b\""});
    }
};

QTEST_MAIN(TestMultiUser)
#include "test_multiuser.moc"
