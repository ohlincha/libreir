#include "core/health.h"
#include "core/sally.h"
#include "core/teaching.h"

#include <QDateTime>
#include <QStringList>
#include <cmath>

namespace ir::health {

QString levelName(Level l) {
    switch (l) {
        case Level::Green: return QStringLiteral("green");
        case Level::Yellow: return QStringLiteral("yellow");
        case Level::Red: return QStringLiteral("red");
        default: return QStringLiteral("grey");
    }
}

Level levelFrom(const QString& n) {
    if (n == "green") return Level::Green;
    if (n == "yellow") return Level::Yellow;
    if (n == "red") return Level::Red;
    return Level::Grey;
}

// ---- Harry and Selene
namespace {
struct DiagPart {
    const char* id;     // the diagnostics page's row ID
    const char* part;   // ours
    const char* name;   // shown
    const char* flagged;   // advice when the bench does not report OK
};
const DiagPart kDiag[] = {
    {"DIAG_SRC", "source", "Source", "Check the IR source. If it is near the end of its life, order a replacement."},
    {"DIAG_LSR", "laser", "Laser", "Check the reference laser (on and warmed up). If it is near the end of its life, order a replacement."},
    {"DIAG_SCN", "interferometer", "Interferometer", "Check the interferometer (scanner); it may need alignment or service. Call the instrument responsible."},
    {"DIAG_DTC", "detector", "Detector", "Check the detector: fitted, connected and, if cooled, cold."},
    {"DIAG_AUU", "automation", "Motorised parts", "A motorised part (aperture, filter, mirror or changer) reports a problem. Call the instrument responsible."},
    {"DIAG_RDY", "ready", "Bench ready", "The bench reported that it is not ready: a measurement may fail or wait until it is. Wait (warming up, vacuum, detector cooling) and check again; if it stays, call the instrument responsible."},
};
const DiagPart* diagFor(const QString& id) {
    for (const auto& d : kDiag)
        if (id.compare(QLatin1String(d.id), Qt::CaseInsensitive) == 0) return &d;
    return nullptr;
}
const QString kNothing = QStringLiteral("Nothing to do.");
const QString kUnknownAdvice = QStringLiteral("The bench reports this part as not OK; what its report means is not known. "
                                              "Check the part, or call the instrument responsible.");

QJsonObject part(const QString& id, const QString& name, Level l, const QString& state, const QJsonArray& values,
                 const QString& advice) {
    return {{"id", id}, {"name", name}, {"level", levelName(l)}, {"state", state}, {"values", values}, {"advice", advice}};
}
QJsonObject value(const QString& name, const QString& v) { return {{"name", name}, {"value", v}}; }
QString stateWord(Level l, bool unknown) {
    if (unknown) return QStringLiteral("Unknown");
    switch (l) {
        case Level::Green: return QStringLiteral("OK");
        case Level::Yellow: return QStringLiteral("Warning");
        case Level::Red: return QStringLiteral("Fault");
        default: return QStringLiteral("Not reported");
    }
}
}  // namespace

QString diagPart(const QString& id) {
    const DiagPart* d = diagFor(id);
    return d ? QString::fromLatin1(d->part) : QString();
}

Level diagLevel(const QString& id, const QString& result) {
    if (result.trimmed().compare("OK", Qt::CaseInsensitive) == 0) return Level::Green;
    // "Instrument Ready" not OK: by its name the bench cannot measure. Anything else not OK: shown as read (unknown).
    if (id.compare("DIAG_RDY", Qt::CaseInsensitive) == 0) return Level::Red;
    return Level::Yellow;
}

Level messageLevel(const QString& id, const QString& text) {
    if (id.compare("NOERR", Qt::CaseInsensitive) == 0 || text.trimmed().compare("No error", Qt::CaseInsensitive) == 0)
        return Level::Green;
    return Level::Yellow;   // meaning not known: shown as read
}

Level vacuumLevel(int c) {
    if (c < 0) return Level::Grey;   // not reported
    return (c == 1 || c == 2 || c == 0x101 || c == 0x102) ? Level::Green : Level::Yellow;
}

// ---- Sally: the board's fault texts
namespace {
struct SallyText {
    const char* text;
    const char* part;
    Level level;
};
const SallyText kSally[] = {
    {"No pressure", "air", Level::Red},
    {"Laser A missing", "laser", Level::Red},
    {"Laser B missing", "laser", Level::Red},
    {"Scanner is switched off", "interferometer", Level::Red},
    {"Beamsplitter not in position", "interferometer", Level::Red},
    {"Beamsplitter unlocked", "interferometer", Level::Red},
    {"STEP/SCAN-mode", "interferometer", Level::Yellow},
    {"adjust mode", "interferometer", Level::Yellow},
    {"missed starting point", "interferometer", Level::Yellow},
    {"Resolution too high", "interferometer", Level::Yellow},
    {"too large for ADC", "detector", Level::Yellow},
    {"Optics power failure", "electronics", Level::Red},
    {"Undefined controller error", "electronics", Level::Red},
    {"timeout occurred", "electronics", Level::Red},
    {"No answer received", "electronics", Level::Red},
    {"Power on reset", "electronics", Level::Yellow},
    {"Data overrun", "electronics", Level::Yellow},
    {"No internal phase modulation", "electronics", Level::Yellow},
    {"Unknown command ignored", "messages", Level::Yellow},
};
}  // namespace

Level sallyLevel(const QString& text, QString* p) {
    for (const auto& t : kSally)
        if (text.contains(QLatin1String(t.text), Qt::CaseInsensitive)) {
            if (p) *p = QString::fromLatin1(t.part);
            return t.level;
        }
    if (p) *p = QStringLiteral("messages");
    return Level::Yellow;   // not known: shown as read
}

// ---- Teaching: "WARNING" on the diagnostics page is a warning (seen; the bench measures with it), and its messages have
// codes: the known ones go to their part in plain words, with what they mean for the spectra
static QJsonArray teachingParts(const QJsonObject& report, const BenchStatus& st) {
    struct Said {
        QJsonArray values;
        QStringList advice;
    };
    QMap<QString, Said> said;
    QJsonArray list;   // the message page, as read
    bool unknownMessage = false, none = false;
    const QJsonArray messages = report["messages"].toArray();
    for (const QJsonValue& v : messages) {
        const QJsonObject m = v.toObject();
        const int code = m["code"].toInt();
        if (!code && messageLevel(m["id"].toString(), m["text"].toString()) == Level::Green) {
            none = true;
            list.append(value(QStringLiteral("Message"), m["text"].toString()));
            continue;
        }
        const teaching::Message* k = teaching::message(code);
        const QString at = m["time"].toString().isEmpty() ? QString() : m["time"].toString() + "  ";
        list.append(value(code ? QStringLiteral("Message %1").arg(code) : QStringLiteral("Message"),
                          at + (k ? QString::fromUtf8(k->text) : m["text"].toString())));
        if (!k) {
            unknownMessage = true;
            continue;
        }
        Said& s = said[QString::fromUtf8(k->part)];
        const QString a = QString::fromUtf8(k->advice);
        if (s.advice.contains(a)) continue;   // the same message again
        s.advice << a;
        s.values.append(value(QStringLiteral("Reported"), QString::fromUtf8(k->text)));
        s.values.append(value(QStringLiteral("For the spectra"), QString::fromUtf8(k->spectra)));
    }
    QJsonArray parts;
    QMap<QString, QJsonObject> rows;
    QList<QJsonObject> others;
    for (const QJsonValue& v : report["diag"].toArray()) {
        const QJsonObject r = v.toObject();
        if (const DiagPart* d = diagFor(r["id"].toString())) rows[QString::fromLatin1(d->part)] = r;
        else others << r;
    }
    auto one = [&](const QString& id, const QString& name, const QJsonObject& r, const QString& flagged) {
        const QString result = r["result"].toString();
        const bool warning = result.compare("WARNING", Qt::CaseInsensitive) == 0;
        Level l = warning ? Level::Yellow : diagLevel(r["id"].toString(), result);
        const Said s = said.value(id);
        const bool unknown = l == Level::Yellow && !warning;
        const bool ok = l == Level::Green;
        if (ok && !s.values.isEmpty()) l = Level::Yellow;   // OK itself, with a message about it
        const bool plain = ok || (warning && !s.values.isEmpty());   // the messages say it all
        // a fault: a known message about something milder does not explain it
        QJsonArray v = l == Level::Red ? QJsonArray() : s.values;
        QStringList advice = l == Level::Red ? QStringList() : s.advice;
        if (v.isEmpty() || !plain)
            v.append(value(QStringLiteral("Reported"), result.isEmpty() ? QStringLiteral("(empty)") : result));
        if (unknown || (advice.isEmpty() && l != Level::Green))
            advice.prepend((unknown ? QStringLiteral("Meaning of this result not known. ") : QString()) + flagged);
        parts.append(part(id, name, l, stateWord(l, unknown), v, advice.isEmpty() ? kNothing : advice.join(' ')));
    };
    for (const auto& d : kDiag)
        if (rows.contains(QString::fromLatin1(d.part)))
            one(QString::fromLatin1(d.part), QString::fromLatin1(d.name), rows[QString::fromLatin1(d.part)], QString::fromLatin1(d.flagged));
    for (const QJsonObject& r : others) one(r["id"].toString().toLower(), r["name"].toString(), r, kUnknownAdvice);
    if (rows.isEmpty() && others.isEmpty())
        parts.append(part(QStringLiteral("diagnostics"), QStringLiteral("Diagnostics"), Level::Yellow, QStringLiteral("Unknown"),
                          QJsonArray{value(QStringLiteral("Reported"), QStringLiteral("no diagnostics read"))},
                          QStringLiteral("The bench gave no diagnostics. Check again; if it stays, call the instrument responsible.")));
    const bool empty = messages.isEmpty();
    const Level l = none && !unknownMessage && said.isEmpty() ? Level::Green : Level::Yellow;
    if (empty) list.append(value(QStringLiteral("Message"), QStringLiteral("none read")));
    if (st.error > 0) list.append(value(QStringLiteral("Error counter"), QString::number(st.error)));
    parts.append(part(QStringLiteral("messages"), QStringLiteral("Messages"), l, stateWord(l, empty || unknownMessage), list,
                      l == Level::Green ? kNothing
                      : empty           ? QStringLiteral("The bench gave no messages. Check again; if it stays, call the instrument responsible.")
                      : unknownMessage  ? QStringLiteral("The meaning of a message is not known. Read it; if it stays, call the instrument responsible.")
                                        : QStringLiteral("What each one means, and what to do, stands under its part.")));
    return parts;
}

// ---- the whole picture
QJsonObject evaluate(const QString& kind, bool connected, const QJsonObject& report, const BenchStatus& st) {
    QJsonObject o{{"level", levelName(Level::Grey)}, {"parts", QJsonArray()}, {"checked", report["checked"]}};
    if (!connected) return o;
    QJsonArray parts;
    Level worst = Level::Green;
    auto add = [&](const QJsonObject& p) {
        parts.append(p);
        worst = std::max(worst, levelFrom(p["level"].toString()));
    };

    if (kind == "sally") {
        struct P { const char* id; const char* name; };
        const P order[] = {{"laser", "Laser"}, {"interferometer", "Interferometer"}, {"detector", "Detector"},
                           {"electronics", "Electronics"}, {"air", "Air supply"}, {"messages", "Messages"}};
        QMap<QString, QJsonArray> vals;
        QMap<QString, Level> lv;
        QMap<QString, QStringList> advice;
        QMap<QString, bool> unknown;
        for (const QJsonValue& v : report["faults"].toArray()) {
            const QString t = v.toString().trimmed();
            QString p;
            const Level l = sallyLevel(t, &p);
            vals[p].append(value(QStringLiteral("Reported"), t));
            lv[p] = std::max(lv.value(p, Level::Green), l);
            QString a = sally::adviceFor(t);
            if (a.isEmpty()) {
                a = QStringLiteral("What this message means is not known. If it stays, call the instrument responsible.");
                unknown[p] = true;
            }
            if (!advice[p].contains(a)) advice[p] << a;
        }
        for (const P& p : order) {
            const QString id = QString::fromLatin1(p.id);
            const Level l = lv.value(id, Level::Green);
            QJsonArray v = vals.value(id);
            if (v.isEmpty()) v.append(value(QStringLiteral("Reported"), QStringLiteral("no fault")));
            add(part(id, QString::fromLatin1(p.name), l, stateWord(l, unknown.value(id) && l == Level::Yellow), v,
                     l == Level::Green ? kNothing : advice.value(id).join(' ')));
        }
        o["level"] = levelName(worst);
        o["parts"] = parts;
        return o;
    }

    if (kind == teaching::kKey) {
        for (const QJsonValue& p : teachingParts(report, st)) add(p.toObject());
        o["level"] = levelName(worst);
        o["parts"] = parts;
        return o;
    }

    // Harry and Selene: the diagnostics page, in a fixed order, then rows the page has that are not known
    const QJsonArray diag = report["diag"].toArray();
    QList<QJsonObject> rows;
    for (const QJsonValue& v : diag) rows << v.toObject();
    QList<QJsonObject> ordered;
    for (const auto& d : kDiag)
        for (const QJsonObject& r : rows)
            if (r["id"].toString().compare(QLatin1String(d.id), Qt::CaseInsensitive) == 0) ordered << r;
    for (const QJsonObject& r : rows)
        if (!diagFor(r["id"].toString())) ordered << r;
    for (const QJsonObject& r : ordered) {
        const QString id = r["id"].toString(), result = r["result"].toString();
        const DiagPart* d = diagFor(id);
        const Level l = diagLevel(id, result);
        QJsonArray v{value(QStringLiteral("Reported"), result.isEmpty() ? QStringLiteral("(empty)") : result),
                     value(QStringLiteral("Function"), r["name"].toString())};
        const bool unknown = l == Level::Yellow;   // a result other than OK: its meaning is not known
        if (unknown && !r["color"].toString().isEmpty()) v.append(value(QStringLiteral("Colour"), r["color"].toString()));
        QString advice = kNothing;
        if (l != Level::Green) advice = d ? QString::fromLatin1(d->flagged) : kUnknownAdvice;
        if (unknown) advice = QStringLiteral("Meaning of this result not known. ") + advice;
        add(part(d ? QString::fromLatin1(d->part) : id.toLower(), d ? QString::fromLatin1(d->name) : r["name"].toString(), l,
                 stateWord(l, unknown), v, advice));
    }
    if (diag.isEmpty())
        add(part(QStringLiteral("diagnostics"), QStringLiteral("Diagnostics"), Level::Yellow, QStringLiteral("Unknown"),
                 QJsonArray{value(QStringLiteral("Reported"), QStringLiteral("no diagnostics read"))},
                 QStringLiteral("The bench gave no diagnostics. Check again; if it stays, call the instrument responsible.")));

    if (kind == "harry") {   // vacuum: the states and pressures in the status page
        const Level lb = vacuumLevel(st.vacuumBench), ls = vacuumLevel(st.vacuumSample);
        Level l = std::max(lb, ls);
        if (l == Level::Grey) l = Level::Green;   // not reported (yet): nothing to show as a fault
        auto pr = [](double p) { return std::isfinite(p) ? QStringLiteral(" (%1 hPa)").arg(p, 0, 'f', 0) : QString(); };
        auto state = [](int c) { return vacuumLevel(c) == Level::Yellow ? QStringLiteral("unknown (code %1)").arg(c) : vacuumText(c); };
        QJsonArray v{value(QStringLiteral("Bench"), state(st.vacuumBench) + pr(st.pressureBench)),
                     value(QStringLiteral("Sample compartment"), state(st.vacuumSample) + pr(st.pressureSample))};
        if (st.flaps >= 0) v.append(value(QStringLiteral("Flaps"), st.flaps == 1 ? QStringLiteral("open") : QStringLiteral("closed")));
        add(part(QStringLiteral("vacuum"), QStringLiteral("Vacuum"), l, stateWord(l, l == Level::Yellow), v,
                 l == Level::Green ? kNothing
                                   : QStringLiteral("The bench reports a vacuum state that is not known. Check the vacuum at the bench.")));
    }

    {   // the message page
        Level l = Level::Green;
        QJsonArray v;
        for (const QJsonValue& m : report["messages"].toArray()) {
            const QJsonObject r = m.toObject();
            l = std::max(l, messageLevel(r["id"].toString(), r["text"].toString()));
            v.append(value(QStringLiteral("Message"), r["text"].toString()));
        }
        if (v.isEmpty()) {   // the page always has a row ("No error"): none read is not known to be fine
            l = Level::Yellow;
            v.append(value(QStringLiteral("Message"), QStringLiteral("none read")));
        }
        if (st.error > 0) v.append(value(QStringLiteral("Error counter"), QString::number(st.error)));
        add(part(QStringLiteral("messages"), QStringLiteral("Messages"), l, stateWord(l, l == Level::Yellow), v,
                 l == Level::Green          ? kNothing
                 : report["messages"].toArray().isEmpty()
                     ? QStringLiteral("The bench gave no messages. Check again; if it stays, call the instrument responsible.")
                     : QStringLiteral("Meaning of these messages not known. Read them; if they stay, call the instrument responsible.")));
    }
    o["level"] = levelName(worst);
    o["parts"] = parts;
    return o;
}

}  // namespace ir::health
