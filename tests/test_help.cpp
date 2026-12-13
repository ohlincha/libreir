// Help ▸ Instructions and Methods and references (resources/help/*.html): every reference cited in the text is in
// the list and every entry is cited, each carries a DOI link except the book-less ones, and no vendor names.
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QtTest>

static QString read(const QString& name) {
    QFile f(QDir::cleanPath(QStringLiteral(TEST_DATA "/../../resources/help/") + name));   // tests/data may not exist
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

class TestHelp : public QObject {
    Q_OBJECT
private slots:
    void pagesExist() {
        QVERIFY(read("instructions.html").contains("File ▸ Open"));
        QVERIFY(read("methods.html").contains("<h3>References</h3>"));
    }
    void referencesComplete() {
        const QString m = read("methods.html");
        const int refs = int(m.indexOf("<h3>References</h3>"));
        QVERIFY(refs > 0);
        QSet<int> cited;
        static const QRegularExpression cite(R"(\[(\d+(?:, \d+)*)\])");
        for (auto it = cite.globalMatch(m.left(refs)); it.hasNext();)
            for (const QString& n : it.next().captured(1).split(", ")) cited.insert(n.toInt());
        const int entries = int(m.mid(refs).count("<li>"));
        QSet<int> listed;
        for (int i = 1; i <= entries; ++i) listed.insert(i);
        QCOMPARE(cited, listed);
        QCOMPARE(int(m.mid(refs).count("href=\"https://doi.org/10.")), entries);
    }
    void noVendorNames() {
        for (const char* page : {"instructions.html", "methods.html"}) {
            const QString t = read(page);
            QVERIFY(!t.isEmpty());
            QVERIFY(!t.contains("Bruker", Qt::CaseInsensitive));
            QVERIFY(!t.contains("OPUS"));
        }
    }
};

QTEST_MAIN(TestHelp)
#include "test_help.moc"
