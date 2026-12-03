// Multi-user on the simulator: the bench vacuum needs the administrator (also for agents), methods save and load,
// and the usage log and session log follow a signed-in user.
#include "core/methods.h"
#include "core/session.h"
#include "core/usage.h"
#include "core/users.h"

#include <QJsonArray>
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

    void methods() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setUser("Anna Berg", "anna-berg", false);
        QJsonObject r = s.handle({{"cmd", "set"}, {"resolution", 2}, {"scans", 32}, {"aperture_mm", 4}, {"low", 600},
                                  {"high", 3800}, {"velocity", 20}, {"gain_background", -1}, {"repeat", 3}});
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
        QCOMPARE(m.settings, want);
        // back to the defaults, then load it
        s.handle({{"cmd", "set"}, {"resolution", 4}, {"scans", 10}, {"aperture_mm", 8}, {"low", 400}, {"high", 4000},
                  {"velocity", 10}, {"gain_background", 1}, {"repeat", 1}});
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
        const QJsonObject r0 = s.handle({{"cmd", "measure"}});   // vented: refused
        QCOMPARE(r0["error"].toString(), QString(Session::kVentedMessage));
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
                                                            o["file"].toString().endsWith(".opus");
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
