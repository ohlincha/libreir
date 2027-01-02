#include "core/usage.h"

#include "core/session.h"
#include "core/trafficlog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace ir {

static double nowEpoch() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

namespace usage {

QString logsDir(const QString& root) { return root + "/logs"; }
QString sessionsDir(const QString& root) { return root + "/logs/sessions"; }
QString csvFile(const QString& root) { return root + "/logs/usage.csv"; }

static const QStringList kColumns = {"start", "end", "user", "folder", "group", "spectra", "vacuum", "signal",
                                     "problems", "errors", "notes", "ended", "log", "duration_min",
                                     "warnings", "level"};

static QString field(QString s) {
    s.replace('\n', ' ').replace('\r', ' ');
    if (s.contains(',') || s.contains('"')) s = '"' + s.replace('"', "\"\"") + '"';
    return s;
}

static QVector<QStringList> parseCsv(const QString& text, QChar sep, bool* closed);

// The separator: ',' as written; ';' or a tab when a spreadsheet saved the file again: the one whose header has start and log
static QChar separatorOf(const QString& text) {
    const QString first = text.left(text.indexOf('\n') < 0 ? text.size() : text.indexOf('\n'));
    for (const QChar sep : {QChar(','), QChar(';'), QChar('\t')}) {
        bool closed = true;
        QStringList head = parseCsv(first, sep, &closed).value(0);
        for (QString& h : head) h = h.trimmed();
        if (head.contains("start") && head.contains("log")) return sep;
    }
    return ',';
}

// Text of the file: UTF-8 (as written); Windows-1252 when a spreadsheet saved it so (not valid UTF-8)
static QString decodeLog(const QByteArray& all) {
    const QByteArray raw = all.startsWith("\xEF\xBB\xBF") ? all.mid(3) : all;   // (a BOM from a spreadsheet)
    const QString s = QString::fromUtf8(raw);
    if (s.toUtf8() == raw) return s;   // valid UTF-8
    static const ushort k80[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160, 0x2039, 0x152, 0x8D, 0x17D, 0x8F,
                                   0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
    QString out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const uchar b = uchar(ch);
        out += b >= 0x80 && b < 0xA0 ? QChar(k80[b - 0x80]) : QChar(b);
    }
    return out;
}

// A time as written (ISO) or as a spreadsheet writes it back ("2027-01-02 09:00"); invalid otherwise
static QDateTime timeOf(const QString& s) {
    QDateTime t = QDateTime::fromString(s.trimmed(), Qt::ISODate);
    if (!t.isValid()) t = QDateTime::fromString(QString(s.trimmed()).replace(' ', 'T'), Qt::ISODate);
    return t;
}

static QVector<QStringList> parseCsv(const QString& text, QChar sep = ',', bool* closed = nullptr) {
    QVector<QStringList> rows;
    QStringList row;
    QString cur;
    bool quoted = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') cur += '"', ++i;
            else if (c == '"') quoted = false;
            else cur += c;
        } else if (c == '"' && cur.isEmpty()) quoted = true;   // a quote opens a cell only at its start
        else if (c == sep) row << cur, cur.clear();
        else if (c == '\n') {
            row << cur;
            cur.clear();
            rows << row;
            row.clear();
        } else if (c != '\r') cur += c;
    }
    if (!cur.isEmpty() || !row.isEmpty()) rows << (row << cur);
    if (closed) *closed = !quoted;   // false: a quote left open at the end
    return rows;
}

QByteArray toCsv(const QVector<UsageRow>& rows) {
    QString out = kColumns.join(',') + "\n";
    for (const UsageRow& r : rows) {
        const QStringList f = {r.start.toString(Qt::ISODate), r.end.toString(Qt::ISODate), r.user, r.slug, r.group,
                               QString::number(r.spectra), r.vacuum, r.signal < 0 ? QString() : QString::number(r.signal, 'f', 0),
                               r.problems.join(" | "), QString::number(r.errors), r.notes.join("; "), r.ended, r.log,
                               QString::number(r.minutes()), QString::number(r.warnings), QString::number(r.level())};
        QStringList q;
        for (const QString& s : f) q << field(s);
        out += q.join(',') + "\n";
    }
    return out.toUtf8();
}

// *readable: false when the file has rows but not the program's columns (saved again by a spreadsheet with semicolons ...)
static QVector<UsageRow> readRows(const QString& root, bool* readable) {
    QVector<UsageRow> v;
    *readable = true;
    QFile f(csvFile(root));
    if (!f.exists()) return v;
    if (!f.open(QIODevice::ReadOnly)) { *readable = false; return v; }   // there, but not readable: never overwritten
    const QByteArray raw = f.readAll();
    if (raw.size() != f.size() || f.error() != QFileDevice::NoError) { *readable = false; return v; }   // read in part
    const QString text = decodeLog(raw);
    bool closed = true;
    const QVector<QStringList> rows = parseCsv(text, separatorOf(text), &closed);
    if (!closed) { *readable = false; return v; }   // a quote left open at the end
    if (rows.isEmpty()) return v;
    QStringList head = rows[0];
    for (QString& h : head) h = h.trimmed();
    if (!head.contains("start") || !head.contains("log")) {   // not the usage log's columns: kept as it is
        *readable = rows.size() == 1 && head.join(QString()).isEmpty();
        return v;
    }
    // only the log's own columns, each once, every row as wide as the header, no quote left open: else kept as it is
    // (a column a spreadsheet added would be lost, a shifted row would get another row's log name)
    QStringList once = head;
    once.removeDuplicates();
    if (once.size() != head.size()) { *readable = false; return v; }
    for (const QString& h : head)
        if (!kColumns.contains(h)) { *readable = false; return v; }
    for (int i = 1; i < rows.size(); ++i)
        if (rows[i].size() != head.size() && !rows[i].join(QString()).trimmed().isEmpty()) { *readable = false; return v; }
    for (int i = 1; i < rows.size(); ++i) {
        auto get = [&](const char* k) {
            const int c = head.indexOf(k);
            return c >= 0 && c < rows[i].size() ? rows[i][c] : QString();
        };
        UsageRow r;
        r.start = timeOf(get("start"));
        r.end = timeOf(get("end"));
        if (!r.end.isValid() && !get("end").trimmed().isEmpty()) *readable = false;   // an end time rewritten: keep the file
        r.user = get("user");
        r.slug = get("folder");
        r.group = get("group");
        r.spectra = get("spectra").toInt();
        r.vacuum = get("vacuum");
        bool ok = false;
        r.signal = get("signal").toDouble(&ok);
        if (!ok) r.signal = -1;
        if (!get("problems").isEmpty()) r.problems = get("problems").split(" | ");
        r.errors = get("errors").toInt();
        if (!get("notes").isEmpty()) r.notes = get("notes").split("; ");
        r.ended = get("ended");
        r.log = get("log");
        r.warnings = get("warnings").toInt();
        r.worst = get("level").toInt();
        if (r.start.isValid()) v << r;
        else if (!rows[i].join(QString()).trimmed().isEmpty()) *readable = false;   // a date a spreadsheet rewrote ("02/01/2027 09:00"): keep the file
    }
    if (!*readable) v.clear();   // not a part of it either
    return v;
}

QVector<UsageRow> read(const QString& root, bool* readable) {
    bool dummy = true;
    return readRows(root, readable ? readable : &dummy);
}

QString unreadableText(const QString& root) {
    return QDir::toNativeSeparators(csvFile(root)) +
           " could not be read (changed by another program?). It is kept as it is and this session is not added to it: "
           "save it again as CSV with its columns (start, ..., log), or move it away to start a new log.";
}

bool upsert(const QString& root, const UsageRow& row, QString* error) {
    bool readable = true;
    QVector<UsageRow> rows = readRows(root, &readable);
    if (!readable) {   // never replace a log that can't be read with the one new row
        if (error) *error = unreadableText(root);
        return false;
    }
    bool found = false;
    for (UsageRow& r : rows)
        if (!row.log.isEmpty() && r.log == row.log) {
            r = row;
            found = true;
        }
    if (!found) rows << row;
    QDir().mkpath(logsDir(root));
    QSaveFile f(csvFile(root));
    if (!f.open(QIODevice::WriteOnly) || f.write(toCsv(rows)) < 0 || !f.commit()) {
        if (error) *error = "can't write " + csvFile(root);
        return false;
    }
    return true;
}

static QString settingsText(const QJsonObject& s) {
    QStringList parts;
    parts << QStringLiteral("resolution %1 cm-1").arg(s["resolution"].toDouble());
    if (s["minutes"].toDouble() > 0) parts << QStringLiteral("%1 min").arg(s["minutes"].toDouble());
    else parts << QStringLiteral("%1 scans").arg(s["scans"].toInt());
    if (s["aperture_um"].toInt() > 0) parts << QStringLiteral("aperture %1 mm").arg(s["aperture_um"].toInt() / 1000.0);
    parts << QStringLiteral("range %1-%2 cm-1").arg(s["low"].toDouble()).arg(s["high"].toDouble());
    static const QSet<QString> shown = {"resolution", "minutes", "scans", "aperture_um", "low", "high"};
    for (auto it = s.begin(); it != s.end(); ++it)
        if (!shown.contains(it.key()))
            parts << it.key() + " " + (it.value().isString() ? it.value().toString()
                                       : it.value().isBool() ? QString(it.value().toBool() ? "on" : "off")
                                                             : QString::number(it.value().toDouble()));
    return parts.join(", ");
}

QString describe(const QJsonObject& e) {
    const QString k = e["kind"].toString();
    if (k == "sign_in")
        return "Signed in: " + e["user"].toString() + (e["group"].toString().isEmpty() ? QString() : " (" + e["group"].toString() + ")") +
               (e["admin"].toBool() ? " as administrator" : QString());
    if (k == "direct_command")
        return "Bench command " + e["command"].toString() + ": " +
               (e.contains("error") ? "failed, " + e["error"].toString() : e["answer"].toString().simplified().left(200));
    if (k == "sign_out") return e["how"].toString().left(1).toUpper() + e["how"].toString().mid(1) + "; vacuum: " + e["vacuum"].toString();
    if (k == "connect") return e["simulated"].toBool() ? QStringLiteral("Connected to the simulator") : "Connected to " + e["host"].toString();
    if (k == "disconnect") return "Disconnected";
    if (k == "measurement")
        return (e["type"].toString() == "background" ? "Background " : "Sample ") + e["name"].toString() + " saved: " +
               e["file"].toString() + " · " + settingsText(e["settings"].toObject()) +
               (e.contains("film_check") ? " · Polystyrene check: " + e["film_check"].toString() : QString());
    if (k == "vacuum")
        return (e["part"].toString() == "bench" ? QStringLiteral("Bench: ") : QStringLiteral("Sample compartment: ")) +
               e["action"].toString();
    if (k == "vacuum_state")
        return "Vacuum: sample compartment " + e["sample"].toString() + ", bench " + e["bench"].toString();
    if (k == "check_signal")
        return QStringLiteral("Check signal: peak amplitude %1 (%2 previews)").arg(e["peak"].toDouble(), 0, 'f', 0).arg(e["previews"].toInt());
    if (k == "error") return "Error (" + e["job"].toString() + "): " + e["error"].toString();
    if (k == "aborted") return "Measurement aborted";
    if (k == "problem") return "Problem reported: " + e["note"].toString();
    if (k == "method") return "Method " + e["action"].toString() + ": " + e["name"].toString() + " (" + e["path"].toString() + ")";
    if (k == "traffic") return (e["dir"].toString() == "out" ? "→ " : "← ") + e["text"].toString();
    if (k == "traffic_note") return "· " + e["text"].toString();
    if (k == "traffic_error") return "· Error: " + e["text"].toString();
    return k + " " + QString::fromUtf8(QJsonDocument(e).toJson(QJsonDocument::Compact));
}

int level(const QJsonObject& e) {
    const QString k = e["kind"].toString(), text = e["text"].toString();
    if (k == "error" || k == "traffic_error") return 2;
    if (k == "problem" || k == "aborted") return 1;
    if (k == "sign_out") return e["vacuum"].toString().contains("vent") ? 1 : 0;
    if (k == "measurement") return e["background_age_min"].toDouble() > 60 ? 1 : 0;   // an old background
    static const QRegularExpression slow(QStringLiteral("timeout|timed out|retry|retrying|slow"), QRegularExpression::CaseInsensitiveOption);
    if (k == "traffic_note") {
        if (text.contains("failed") && !text.endsWith(": stopped")) return text.endsWith(": aborted") ? 1 : 2;
        if (text.startsWith("refused")) return 2;
        return slow.match(text).hasMatch() ? 1 : 0;
    }
    if (k == "traffic" && e["dir"].toString() == "in") {   // an error reply: an HTTP error status or an error message
        static const QRegularExpression status(QStringLiteral("^HTTP/\\d\\.\\d [45]\\d\\d")),
            bad(QStringLiteral("\\b(error|failed|failure|not allowed|invalid)\\b"), QRegularExpression::CaseInsensitiveOption);
        if (status.match(text).hasMatch()) return 2;
        QString t = text;
        t.remove(QRegularExpression(QStringLiteral("no error"), QRegularExpression::CaseInsensitiveOption));
        return bad.match(t).hasMatch() ? 2 : 0;
    }
    return 0;
}

int worstLevel(const QVector<QJsonObject>& events) {
    int w = 0;
    for (const QJsonObject& e : events) w = std::max(w, level(e));
    return w;
}

QVector<QJsonObject> readSession(const QString& root, const QString& logName, bool withTraffic) {
    QVector<QJsonObject> v;
    const QString base = sessionsDir(root) + "/" + logName;
    QFile f(base);
    if (f.open(QIODevice::ReadOnly))
        while (!f.atEnd()) {
            const QJsonObject o = QJsonDocument::fromJson(f.readLine()).object();
            if (!o.isEmpty()) v << o;
        }
    if (withTraffic) {
        QFile t(QString(base).replace(QRegularExpression("\\.jsonl$"), ".traffic.jsonl"));
        bool skipAnswer = false;
        if (t.open(QIODevice::ReadOnly))
            while (!t.atEnd()) {
                const QJsonObject o = QJsonDocument::fromJson(t.readLine()).object();
                if (o.isEmpty()) continue;
                if (o["kind"].toString() == "data") {
                    const QString text = TrafficLog::render(QByteArray::fromHex(o["hex"].toString().toLatin1()));
                    const bool out = o["dir"].toString() == "out";
                    if (out) skipAnswer = text.contains("stat.htm");   // the idle status polling and its answer
                    if (skipAnswer) {
                        if (!out) skipAnswer = false;
                        continue;
                    }
                    v << QJsonObject{{"t", o["t"]}, {"kind", "traffic"}, {"dir", o["dir"]}, {"text", text.left(400)}};
                } else {
                    v << QJsonObject{{"t", o["t"]}, {"kind", o["kind"].toString() == "error" ? "traffic_error" : "traffic_note"},
                                     {"text", o["text"]}};
                }
            }
    }
    std::stable_sort(v.begin(), v.end(), [](const QJsonObject& a, const QJsonObject& b) { return a["t"].toDouble() < b["t"].toDouble(); });
    return v;
}

}  // namespace usage

UsageRecorder::UsageRecorder(Session* session, QObject* parent) : QObject(parent), m_session(session) {
    connect(session, &Session::event, this, &UsageRecorder::onEvent);
}

UsageRecorder::~UsageRecorder() {
    if (active()) signOut("program closed");
}

QString UsageRecorder::vacuumNow() const {
    const QJsonObject st = m_session->state();
    if (!st["connected"].toBool()) return "not connected";
    const QJsonObject b = st["status"].toObject();
    const QString s = b["vacuum_sample"].toString(), bench = b["vacuum_bench"].toString();
    QStringList parts;
    if (!s.isEmpty() && s != "evacuated") parts << "sample compartment " + s;
    if (!bench.isEmpty() && bench != "evacuated") parts << "bench " + bench;
    return parts.isEmpty() ? QStringLiteral("evacuated") : parts.join(", ");
}

bool UsageRecorder::signIn(const QString& name, const QString& slug, const QString& group, bool admin, QString* error) {
    if (active()) signOut("signed out");
    m_root = m_session->dataRoot();
    if (!QDir().mkpath(usage::sessionsDir(m_root))) {
        if (error) *error = "can't create " + usage::sessionsDir(m_root);
        return false;
    }
    m_row = UsageRow();
    m_row.start = m_row.end = QDateTime::currentDateTime();
    m_row.user = name;
    m_row.slug = slug;
    m_row.group = group;
    m_row.log = m_row.start.toString("yyyy-MM-dd_HHmmss") + "-" + slug + ".jsonl";
    m_session->log()->setFile(usage::sessionsDir(m_root) + "/" + QString(m_row.log).replace(".jsonl", ".traffic.jsonl"));
    write({{"kind", "sign_in"}, {"user", name}, {"folder", slug}, {"group", group}, {"admin", admin}});
    const QJsonObject st = m_session->state();
    if (st["connected"].toBool())
        write({{"kind", "vacuum_state"}, {"sample", st["status"].toObject()["vacuum_sample"]},
               {"bench", st["status"].toObject()["vacuum_bench"]}});
    QString e;
    if (!usage::upsert(m_root, m_row, &e)) {
        if (error) *error = e;
        return false;
    }
    return true;
}

void UsageRecorder::signOut(const QString& how) {
    if (!active()) return;
    m_row.vacuum = vacuumNow();
    m_row.ended = how;
    if (how == "signed out") m_row.end = QDateTime::currentDateTime();
    write({{"kind", "sign_out"}, {"how", how}, {"vacuum", m_row.vacuum}});
    m_row.worst = usage::worstLevel(usage::readSession(m_root, m_row.log));
    usage::upsert(m_root, m_row);
    m_session->log()->setFile({});
    m_row = UsageRow();
}

void UsageRecorder::problem(const QString& note) {
    if (!active() || note.trimmed().isEmpty()) return;
    write({{"kind", "problem"}, {"note", note.simplified()}});
    m_row.problems << note.simplified();
    m_row.end = QDateTime::currentDateTime();
    usage::upsert(m_root, m_row);
}

void UsageRecorder::write(QJsonObject e) {
    e["t"] = nowEpoch();
    e["time"] = QDateTime::currentDateTime().toString(Qt::ISODate);
    QFile f(usage::sessionsDir(m_root) + "/" + m_row.log);
    if (f.open(QIODevice::Append)) f.write(QJsonDocument(e).toJson(QJsonDocument::Compact) + "\n");
}

void UsageRecorder::onEvent(const QJsonObject& e) {
    if (!active()) return;
    write(e);
    const QString k = e["kind"].toString();
    if (k == "measurement") ++m_row.spectra;
    else if (k == "error") ++m_row.errors;
    if (usage::level(e) == 1 && k != "problem") ++m_row.warnings;
    else if (k == "check_signal") m_row.signal = e["peak"].toDouble();
    else if (k == "vacuum" && e["part"].toString() == "bench") {
        const QString n = e["action"].toString() == "vent" ? QStringLiteral("bench vented") : QStringLiteral("bench evacuated");
        if (!m_row.notes.contains(n)) m_row.notes << n;
    }
    else if (k == "direct_command" && !m_row.notes.contains("direct commands")) m_row.notes << "direct commands";
    if (k != "vacuum_state") m_row.end = QDateTime::currentDateTime();   // polling is not activity
    if (k != "vacuum_state" || e["sample"].toString().contains("vent") || e["bench"].toString().contains("vent"))
        usage::upsert(m_root, m_row);
}

}  // namespace ir
