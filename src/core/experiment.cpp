#include "core/experiment.h"

#include "core/specfile.h"

#include <QFile>
#include <QFileInfo>
#include <cmath>

namespace ir {

bool isExperimentFile(const QString& path) { return path.endsWith(".xpm", Qt::CaseInsensitive); }

// a value as the bench's code: the code itself, or the name the vendor software shows ("8 mm", "MIR", "Open")
static QString codeFor(const Choices& choices, const QString& key, const QString& value) {
    const QString v = value.trimmed();
    for (const Choice& c : choices.value(key))
        if (c.code == v) return c.code;
    for (const Choice& c : choices.value(key))
        if (c.name.compare(v, Qt::CaseInsensitive) == 0) return c.code;
    return {};
}

bool experimentToMethod(const QByteArray& bytes, const QString& name, const Choices& choices, Method* m,
                        QStringList* skipped, QString* error) {
    SpecFile f;
    if (!parseSpecFile(bytes, &f, error)) return false;
    if (!f.param("RES").isValid() && !f.param("NSS").isValid()) {
        if (error) *error = "not an experiment file (no measurement parameters)";
        return false;
    }
    QJsonObject s;
    QStringList left;
    auto str = [&](const char* k) { return f.param(k).toString().trimmed(); };
    auto has = [&](const char* k) { return f.param(k).isValid() && !str(k).isEmpty(); };
    auto num = [&](const char* k, const char* key) { if (has(k)) s[key] = f.param(k).toDouble(); };
    auto integer = [&](const char* k, const char* key) { if (has(k)) s[key] = int(std::lround(str(k).toDouble())); };
    // a list value: the bench's code, or left out
    auto pick = [&](const char* k, const char* key, const char* what, bool asInt) {
        if (!has(k)) return;
        const QString c = codeFor(choices, k, str(k));
        if (c.isEmpty()) {
            left << QStringLiteral("%1 %2").arg(what, str(k));
            return;
        }
        if (asInt) s[key] = c.toInt();
        else s[key] = c;
    };
    num("RES", "resolution");
    if (str("SOT") == "1" && has("MIN")) s["minutes"] = f.param("MIN").toDouble();
    else integer("NSS", "scans");
    if (has("AQM")) {
        const QString a = str("AQM").toUpper();
        if (codeFor(choices, "AQM", a).isEmpty()) left << "acquisition mode " + a;
        else s["acquisition"] = a;
    }
    num("HFW", "wanted_high");
    num("LFW", "wanted_low");
    num("PHR", "phase_resolution");
    if (has("GSG")) s["gain_switch"] = str("GSG").toUpper() == "ON";   // Sally's gain switch, its window and phase correction
    integer("GSW", "gain_switch_width");
    if (has("PHZ") && (str("PHZ").toUpper() == "ML" || str("PHZ").toUpper() == "MLP")) s["phase_correction"] = str("PHZ").toUpper();
    if (has("HFQ") && has("LFQ")) {   // the range kept (shown and saved): either order
        const double a = f.param("HFQ").toDouble(), b = f.param("LFQ").toDouble();
        s["low"] = std::min(a, b);
        s["high"] = std::max(a, b);
    }
    integer("SPO", "sample_position");      // the sample changer (seen in Sally's experiment files: "1", "0")
    integer("RPO", "background_position");
    integer("DEL", "delay_device");
    integer("DLY", "delay_measure");
    if (has("RGN")) {
        const QString c = codeFor(choices, "GNS", str("RGN"));
        if (c.isEmpty()) left << "background gain " + str("RGN");
        else s["gain_background"] = c.toInt();
    }
    if (has("SGN")) {   // gains: the GNS list
        const QString c = codeFor(choices, "GNS", str("SGN"));
        if (c.isEmpty()) left << "sample gain " + str("SGN");
        else s["gain_sample"] = c.toInt();
    }
    if (has("PGN")) {
        const QString c = codeFor(choices, "PGN", str("PGN"));
        if (c.isEmpty()) left << "preamp " + str("PGN");
        else s["preamp_sample"] = s["preamp_background"] = c.toInt();
    }
    if (has("APT")) {   // "8 mm"
        const QString c = codeFor(choices, "APT", str("APT"));
        if (c.isEmpty()) left << "aperture " + str("APT");
        else s["aperture_um"] = c.toInt();
    }
    pick("SRC", "source", "source", true);
    pick("BMS", "beamsplitter", "beamsplitter", true);
    pick("DTC", "detector", "detector", true);
    pick("OPF", "filter", "optical filter", true);
    pick("SON", "trigger", "external trigger", true);
    pick("HPF", "high_pass", "high-pass filter", true);
    pick("LPF", "low_pass", "low-pass filter", false);
    pick("VEL", "velocity", "scanner velocity", false);
    pick("RDX", "wait_ready", "wait for", true);
    // each value on its own must pass LibreIR's checks (ranges, lists); otherwise it is left out
    QJsonObject kept;
    for (auto it = s.begin(); it != s.end(); ++it) {
        QJsonObject one{{it.key(), it.value()}};
        if (it.key() == "low" || it.key() == "high") one = {{"low", s["low"]}, {"high", s["high"]}};
        if (it.key() == "wanted_low" || it.key() == "wanted_high")
            one = {{"wanted_low", s.value("wanted_low").toDouble(0)}, {"wanted_high", s.value("wanted_high").toDouble(8000)}};
        const ScanSettings t = ScanSettings::fromJson(one, ScanSettings());
        QString why;
        if (harry::validate(t, &why) && !(it.key() == "low" && s["low"].toDouble() >= s["high"].toDouble())) kept[it.key()] = it.value();
        else left << QStringLiteral("%1 %2").arg(it.key(), it.value().toVariant().toString());
    }
    // LibreIR's calculation: zero filling as a number; the apodization only for the code seen in the files (B3)
    if (has("ZFF")) {
        const int z = int(std::lround(str("ZFF").toDouble()));
        if (z == 1 || z == 2 || z == 4 || z == 8) kept["zero_filling"] = z;
        else left << "zero filling " + str("ZFF");
    }
    if (has("APF")) {
        if (str("APF").toUpper() == "B3") kept["apodization"] = "bh3";
        else left << "apodization " + str("APF");
    }
    m->name = name;
    m->settings = kept;
    const QString sample = str("NAM");
    m->note = "From the experiment file " + name + (sample.isEmpty() ? QString() : " (sample name " + sample + ")");
    m->lab = false;
    if (skipped) *skipped = left;
    return true;
}

bool readExperimentFile(const QString& path, const Choices& choices, Method* m, QStringList* skipped, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = "can't read " + path;
        return false;
    }
    if (!experimentToMethod(f.readAll(), QFileInfo(path).completeBaseName(), choices, m, skipped, error)) return false;
    m->path = QFileInfo(path).absoluteFilePath();
    return true;
}

}  // namespace ir
