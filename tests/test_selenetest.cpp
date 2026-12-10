// The Selene test on the simulator: every step runs and passes, the report is written and readable.
#include "core/selenetest.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>

using namespace ir;

class TestSeleneTest : public QObject {
    Q_OBJECT
private slots:
    void simulator() {
        QTemporaryDir d;
        SeleneTestOptions o;
        o.host = "selene-sim";
        o.stageMoves = true;
        o.cooled = true;
        o.outDir = d.path();
        SeleneTest t(o);
        QVERIFY(t.run());
        QFile f(t.reportPath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QJsonObject r = QJsonDocument::fromJson(f.readAll()).object();
        const QJsonArray steps = r["steps"].toArray();
        QVERIFY(steps.size() >= 10);
        for (const QJsonValue& s : steps) QVERIFY2(s.toObject()["ok"].toBool(), qPrintable(s.toObject()["name"].toString()));
        QVERIFY(!r["traffic"].toArray().isEmpty());
        QVERIFY(QFile::exists(QString(t.reportPath()).replace(".json", ".txt")));
    }
};

QTEST_MAIN(TestSeleneTest)
#include "test_selenetest.moc"
