#include <QJsonArray>
#include <QRegularExpression>
#include "core/sallybench.h"

#include "core/sallylink.h"
#include "core/sallywire.h"
#include "core/specfile.h"
#include "core/trafficlog.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QThread>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace ir {

using namespace sally;

namespace {
bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}
void putI(QByteArray& b, int o, qint32 v) { qToLittleEndian<qint32>(v, b.data() + o); }
void putD(QByteArray& b, int o, double v) { std::memcpy(b.data() + o, &v, 8); }
void putS(QByteArray& b, int o, const QByteArray& s, int max) { std::memcpy(b.data() + o, s.constData(), size_t(qMin(max, int(s.size())))); }

// "12 mm" / "0.25mm" -> 12000 / 250 um; "6 ; 10.0 KHz" -> "10.0"; gains "1".."128" -> the factor
int umOf(const QString& name) {
    QString t = name;
    t.remove("mm").remove(' ');
    bool ok = false;
    const double mm = t.toDouble(&ok);
    return ok ? int(std::lround(mm * 1000)) : -1;
}
QString khzOf(const QString& name) {
    const int semi = name.indexOf(';');
    QString t = semi >= 0 ? name.mid(semi + 1) : name;
    t = t.toUpper().remove("KHZ").trimmed();
    return t;
}
}  // namespace

// ---- the bench's lists in LibreIR's terms
SallyBench::SallyBench(std::unique_ptr<Link> link, const BoardFiles& files, TrafficLog* log)
    : m_link(std::move(link)), m_drv(m_link.get()), m_files(files), m_log(log) {
    m_lists = parseOptions(files.options);
    m_laser = laserSetup(files.options);
    const Choices bench = offeredChoices(m_lists);
    for (auto it = bench.cbegin(); it != bench.cend(); ++it) {
        QVector<Choice> mine;
        for (const Choice& c : it.value()) {
            QString ours = c.code;
            if (it.key() == "APT") ours = QString::number(umOf(c.name));
            else if (it.key() == "VEL") ours = khzOf(c.name);
            else if (it.key() == "SGN" || it.key() == "RGN") ours = c.code.toInt() < 0 ? QStringLiteral("-1") : QString::number(1 << c.code.toInt());
            if ((it.key() == "APT" && ours.toInt() <= 0) || (it.key() == "VEL" && c.code.toInt() < 0)) continue;   // "Variable"
            if (m_toBench[it.key()].contains(ours)) continue;   // the first of equal codes ("MIR-Source" and its local name)
            m_toBench[it.key()][ours] = c.code;
            mine.push_back({ours, it.key() == "VEL" ? ours + QStringLiteral(" kHz") : c.name});
        }
        // LibreIR's list names: gains under GNS (one list for sample and background, as on Harry)
        const QString key = it.key() == "SGN" ? QStringLiteral("GNS") : it.key();
        if (it.key() == "RGN") continue;
        m_choices.insert(key, mine);
        if (key == "GNS") m_toBench["GNS"] = m_toBench.value("SGN");
    }
    // the signal gain: Sally's set-up file has no list (the vendor software has its own): automatic, x1 ... x128 as
    // codes 0 ... 7 (recorded on the cable: x8 -> GNS=3, x16 -> GNS=4, the automatic gain's search GNS=0)
    if (!m_choices.contains("GNS")) {
        QVector<Choice> g{{"-1", "Automatic"}};
        m_toBench["SGN"]["-1"] = "-1";
        for (int n = 0; n <= 7; ++n) {
            g.push_back({QString::number(1 << n), QString::number(1 << n)});
            m_toBench["SGN"][QString::number(1 << n)] = QString::number(n);
        }
        m_choices.insert("GNS", g);
        m_toBench["GNS"] = m_toBench.value("SGN");
    }
    // the sample changer's positions: 0 is the background position
    if (m_choices.contains("SNR"))
        for (Choice& c : m_choices["SNR"])
            c.name = c.code == "0" ? QStringLiteral("Background position") : QStringLiteral("Position ") + c.code;
    // acquisition modes: the vendor software's own list on Sally (not in the bench files); codes as seen in the blocks.
    m_choices.insert("AQM", {{"SN", "Single sided"}, {"DN", "Double sided"}, {"SF", "Single sided, fast return"},
                             {"SD", "Single sided, forward-backward"}, {"DD", "Double sided, forward-backward"},
                             {"DF", "Double sided, fast return"}});
    for (const Choice& c : m_choices.value("AQM")) m_toBench["AQM"][c.code] = c.code;
    // correlation: the vendor software's list on Sally; the bench's code goes into the acquisition block at +0x1c
    m_choices.insert("CMA", {{"0", "No"}, {"1", "Around peak, low"}, {"2", "Around peak, high"}, {"3", "Full interferogram"}});
    m_toBench["CMA"] = {{"0", "NO"}, {"1", "LO"}, {"2", "HI"}, {"3", "FUL"}};
}

// acquisition word at +0x14 of the acquisition block, by the mode's second letter (seen: N 4, F 1, D 3), and the mode the
// gain search uses (seen: forward-backward modes search single sided)
int SallyBench::modeWord(const QString& m) { return m.endsWith('F') ? 1 : m.endsWith('D') ? 3 : 4; }
QString SallyBench::gainMode(const QString& m) { return (m == "SD" || m == "DD") ? QStringLiteral("SN") : m; }

QString SallyBench::code(const QString& list, const QString& ours) const { return m_toBench.value(list).value(ours); }

ScanSettings SallyBench::defaults() const {
    // the vendor software's experiment defaults on Sally (seen 2026-12-08)
    ScanSettings s;
    s.resolution = 4;
    s.scans = 32;
    s.low = 400;
    s.high = 4000;
    s.apertureUm = 12000;
    s.source = 0;
    s.detector = 1;
    s.velocity = "10.0";
    s.lowPass = "0";
    s.gainSample = s.gainBackground = -1;
    s.beamsplitter = -1;
    s.acquisition = "SN";
    s.phaseResolution = 128;
    if (hasChanger()) {   // the sample at the first numbered position, the background at the background position
        for (const Choice& c : m_choices.value("SNR"))
            if (c.code != "0") {
                s.samplePosition = c.code.toInt();
                break;
            }
        s.backgroundPosition = 0;
    }
    s.wantedHigh = 6000;   // the vendor default: below laser/2, so the range is up to laser/2
    s.wantedLow = 0;
    s.repeatDelay = 60;    // the vendor default (sent in the acquisition block)
    s.liveView = false;
    return s;
}

bool SallyBench::hasChanger() const { return m_choices.contains("SNR"); }

QStringList SallyBench::unusedSettings() const {
    QStringList u = {"beamsplitter", "filter", "preamp_sample", "preamp_background", "high_pass", "wait_ready", "trigger",
            "wanted_low", "delay_device", "delay_measure", "minutes"};
    if (!hasChanger()) u << "sample_position" << "background_position";
    return u;
}

QList<double> SallyBench::phaseResolutions() const { return {16, 32, 64, 128, 256}; }

QStringList SallyBench::resolutions() const { return {"0.5", "1", "2", "4", "8", "16", "32"}; }

bool SallyBench::validate(const ScanSettings& s, QString* why) const {
    auto inList = [&](const QString& key, const QString& v) { return !m_toBench.contains(key) || m_toBench[key].contains(v); };
    if (!resolutions().contains(QString::number(s.resolution))) return fail(why, "resolution: " + resolutions().join(", ") + " cm-1");
    if (s.minutes > 0) return fail(why, "Sally counts scans (no measuring for a time yet)");
    if (s.scans < 1 || s.scans > 10000) return fail(why, "scans: 1 to 10000");
    const double top = fullLaser(s) ? laserFor(1) : laserFor(1) / 2;
    if (s.wantedHigh <= 0 || s.wantedHigh > laserFor(1)) return fail(why, QStringLiteral("high limit: up to %1 cm-1").arg(laserFor(1), 0, 'f', 0));
    if (s.low < 0 || s.high > top || s.low >= s.high)
        return fail(why, QStringLiteral("range: within 0 to %1 cm-1 (a high limit above %2 cm-1 extends it to %3), low below high")
                             .arg(int(top)).arg(int(laserFor(1) / 2)).arg(int(laserFor(1))));
    if (s.gainSwitch && (s.gainSwitchWidth < 2 || s.gainSwitchWidth > 100000)) return fail(why, "gain switch window: 2 to 100000 points");
    if (s.phaseCorrection != "ML" && s.phaseCorrection != "MLP") return fail(why, "phase correction: ML or MLP");
    if (!inList("APT", QString::number(s.apertureUm))) return fail(why, "aperture: one of the bench's");
    if (!inList("SRC", QString::number(s.source))) return fail(why, "source: one of the bench's");
    if (!inList("DTC", QString::number(s.detector))) return fail(why, "detector: one of the bench's");
    if (!inList("VEL", s.velocity)) return fail(why, "velocity: one of the bench's");
    if (!inList("LPF", s.lowPass)) return fail(why, "low-pass filter: one of the bench's");
    if (!phaseResolutions().contains(s.phaseResolution) || s.phaseResolution < s.resolution)
        return fail(why, "phase resolution: 16 to 256 cm-1, not finer than the resolution");
    if (!inList("CMA", QString::number(s.correlation))) return fail(why, "correlation: 0 no, 1 around peak low, 2 around peak high, 3 full interferogram");
    if (hasChanger() && (!inList("SNR", QString::number(s.samplePosition)) || !inList("SNR", QString::number(s.backgroundPosition))))
        return fail(why, "sample-changer position: one of the changer's");
    if (!inList("AQM", s.acquisition)) return fail(why, "acquisition mode: SN, DN, SF, SD, DD or DF");
    if (!inList("GNS", QString::number(s.gainSample)) || !inList("GNS", QString::number(s.gainBackground)))
        return fail(why, "gain: one of the bench's (-1 automatic)");
    if (s.repeat < 1 || s.repeat > 100) return fail(why, "repeat: 1 to 100");
    return true;
}

// ---- the blocks (layouts: protocols/sally.md; values as the vendor software sent them)
SallyBench::Geometry SallyBench::geometry(double resolution, double phaseResolution, bool twoSided, double laser,
                                          int startBase, bool fullLaser, int switchWidth) {
    // as the vendor software works it out (seen with lasers 15798 and 15799.71, resolutions 0.25 to 32, phase resolutions
    // 32 to 256, single and double sided, half and full laser): with the full laser (both zero crossings) every count
    // below is taken over 2 laser; n = 0.9 laser / resolution sampling points; the phase interferogram has
    // 1.8 laser / phase resolution points; a single-sided interferogram is n plus half the phase points, rounded down
    // to an even count; a double-sided one 2n.
    const int k = fullLaser ? 2 : 1;
    const double l = k * laser;
    Geometry g;
    const double n = 0.9 * l / resolution;
    const int base = int(std::floor(n));
    g.phasePoints = int(std::floor(1.8 * l / phaseResolution));
    g.points = twoSided ? 2 * base : 2 * int(std::floor((base + g.phasePoints / 2.0) / 2));
    g.fringes = g.points / k;
    g.centre = twoSided ? -base : -(g.phasePoints / 2);
    // the start of acquisition, in laser fringes: half the set-up file's peak position (ABP; 7954 for 15907, 8097 for
    // 16193) less the points before the centre (0.9 laser / phase resolution single sided, n double sided), worked out
    // in points and rounded down to an even number (seen: 7954 - 3554.9 -> 4398, 8097 - 3554.55 -> 4542; full laser
    // 15908 - 7109.87 -> 8798 -> 4399, 16194 - 14218.2 -> 1974 -> 987)
    const double before = twoSided ? n : 0.9 * l / phaseResolution;
    g.start = 2 * int(std::floor((k * startBase - before) / 2)) / k;
    // the gain switch's window: half its width before the centre, rounded down to even (seen: 7109.1 - 175 -> 6934,
    // 3554.55 - 300 -> 3254, 888.6 - 175 -> 712); a window that would start before point 2 starts there and keeps its
    // end (seen: 444.3 - 500 -> -56, so 2 and 942 wide; 111.09 - 500 -> -390, so 2 and 608 wide)
    if (switchWidth > 0) {
        const int from = 2 * int(std::floor((before - switchWidth / 2.0) / 2));
        g.switchStart = std::max(2, from);
        g.switchWidth = from + switchWidth - g.switchStart;
    }
    g.ftSize = 1024;
    while (g.ftSize < 2 * base) g.ftSize *= 2;
    g.phaseFt = 64;
    while (g.phaseFt < g.phasePoints) g.phaseFt *= 2;
    return g;
}

bool SallyBench::fullLaser(const ScanSettings& s) const { return s.wantedHigh > laserFor(1) / 2; }

int SallyBench::interferogramPoints(double resolution, double laser) { return geometry(resolution, 128, false, laser).points; }

// as the vendor software picks it: the peak of the one-scan search (a fraction of full scale, at the lowest gain);
// the smallest step g with peak * 2^g / 0.9 >= 0.5, at most the top step (codes 0..n-1 of the list without
// "Automatic"); above 0.99 an error (-1)
int SallyBench::autoGain(double peak, int listSize) {
    const int top = std::max(0, listSize - 2);
    if (std::abs(peak) > 0.99) return -1;
    double x = std::abs(peak) / 0.9;
    int g = 0;
    while (x < 0.5 && g < top) {
        ++g;
        x *= 2;
    }
    return g;
}

int SallyBench::ftSize(int points) {
    // of a single-sided interferogram at the default phase resolution (seen: 554 -> 1024 ... 28550 -> 65536)
    int n = 1024;
    while (n < 2 * (points - 110)) n *= 2;
    return n;
}

SallyBench::Round SallyBench::gainRound(const ScanSettings& s, bool sample) const {
    Round r = runRound(s, sample, 0);
    const double laser = laserFor(m_toBench.value("CHN").value("1", "1").toInt());
    // one scan of 2000 points over the whole range, FT size 4096 (seen)
    const QString gm = gainMode(s.acquisition);
    putI(r.acquisition, 0x14, modeWord(gm));
    putS(r.acquisition, 0x18, gm.toLatin1(), 4);
    putI(r.acquisition, 0x04, 0);
    putI(r.acquisition, 0x10, 2000);
    putI(r.acquisition, 0x20, 1);
    putI(r.acquisition, 0x28, 0);
    putI(r.acquisition, 0x38, 4000);
    putI(r.processing, 0x04, 0);
    putD(r.processing, 0x08, 0);
    putD(r.processing, 0x10, laser);
    putD(r.processing, 0x20, laser);
    putD(r.processing, 0x30, laser);
    putD(r.processing, 0x38, laser / 15798.0);
    putI(r.processing, 0x44, 4096);
    putI(r.processing, 0x48, -2000);
    // no gain switch, the low-pass filter open (seen with LPF 1 and the gain switch on in the run)
    putI(r.acquisition, 0x08, 0);
    putI(r.acquisition, 0x0c, 0);
    putI(r.acquisition, 0x3c, 0);
    putI(r.acquisition, 0x40, 0);
    putI(r.acquisition, 0x44, 1);
    for (Param& p : r.params) {
        if (p.name == "XAS") p.value = 2;
        if (p.name == "SAS") p.value = m_laser.startBase() - 1001;   // the same in every mode (seen: 6953, 7096)
        if (p.name == "LPF" || p.name == "SGP" || p.name == "SGW") p.value = 0;
    }
    return r;
}

SallyBench::Round SallyBench::checkRound(const ScanSettings& s) const {
    // as the vendor software sends it on Sally (seen): the gain search's blocks with continuous scanning (acquisition
    // +0x24 = -1), the view at processing +0x04 (1024 interferogram, 2048 spectrum; LibreIR shows the spectrum) and
    // the display block
    Round r = gainRound(s, true);
    putI(r.acquisition, 0x24, -1);
    putI(r.processing, 0x04, 2048);
    r.display = QByteArray(48, '\0');
    putI(r.display, 0x08, 447);
    putI(r.display, 0x0c, 262);
    putD(r.display, 0x18, 1.0);
    putD(r.display, 0x20, 4000.0);
    putD(r.display, 0x28, -1.0);
    return r;
}

SallyBench::Round SallyBench::runRound(const ScanSettings& s, bool sample, int gainCode) const {
    Round r;
    const int chn = 1;   // front (the channel list is not offered yet)
    const double laser = laserFor(chn);
    const QString mode = m_choices.contains("AQM") && m_toBench["AQM"].contains(s.acquisition) ? s.acquisition : QStringLiteral("SN");
    const bool twoSided = mode.startsWith('D');
    // a wanted high limit above laser/2: both laser zero crossings, the range up to the laser (seen on Sally)
    const bool full = fullLaser(s);
    const int k = full ? 2 : 1;
    const double range = full ? laser : laser / 2;
    const int width = s.gainSwitch ? s.gainSwitchWidth : 0;
    const Geometry geo = geometry(s.resolution, s.phaseResolution, twoSided, laser, m_laser.startBase(), full, width);
    auto bench = [&](const char* list, const QString& ours, int dflt) {
        const QString c = code(list, ours);
        return c.isEmpty() ? dflt : c.toInt();
    };
    // the gain switch's factor: the set-up file's GSG list (OFF = 1, ON = 8 on Sally)
    int switchFactor = s.gainSwitch ? 8 : 1;
    for (const Choice& c : m_choices.value("GSG"))
        if (c.name.trimmed().compare(s.gainSwitch ? "ON" : "OFF", Qt::CaseInsensitive) == 0) switchFactor = c.code.toInt();
    const int sgp = width > 0 ? geo.switchStart / k : 0, sgw = geo.switchWidth / k;
    r.params = {{"APT", bench("APT", QString::number(s.apertureUm), 15)},
                {"CHN", chn},
                {"DTC", bench("DTC", QString::number(s.detector), 1)},
                {"LPF", bench("LPF", s.lowPass, 0)},
                {"SRC", bench("SRC", QString::number(s.source), 0)},
                {"VEL", bench("VEL", s.velocity, 6)},
                {"GNS", gainCode},
                {"SGP", sgp},
                {"SGW", sgw},
                {"XAS", full ? 2 : 4},
                {"SAS", geo.start}};
    // the sample changer (when the set-up file has it): its position after SAS, in every round (seen)
    if (hasChanger()) r.params.push_back({"SNR", sample ? s.samplePosition : s.backgroundPosition});
    r.acquisition = QByteArray(108, '\0');
    putI(r.acquisition, 0x00, 3);
    putI(r.acquisition, 0x04, gainCode);   // the gain (seen: 0, 3, 7 with GNS 0, 3, 7)
    putI(r.acquisition, 0x08, sgp);
    putI(r.acquisition, 0x0c, sgw);
    putI(r.acquisition, 0x10, geo.fringes);
    putI(r.acquisition, 0x14, modeWord(mode));
    putS(r.acquisition, 0x18, mode.toLatin1(), 4);
    putS(r.acquisition, 0x1c, code("CMA", QString::number(s.correlation)).toLatin1(), 4);   // seen: NO, LO, HI, FUL
    putI(r.acquisition, 0x20, s.scans);
    putI(r.acquisition, 0x24, 1);
    putI(r.acquisition, 0x28, 60);
    putD(r.acquisition, 0x2c, s.repeatDelay);   // the delay between repeats, s (seen: 60 the vendor default, 0)
    putI(r.acquisition, 0x38, geo.points);
    putI(r.acquisition, 0x3c, width > 0 ? geo.switchStart : 0);
    putI(r.acquisition, 0x40, geo.switchWidth);
    putI(r.acquisition, 0x44, switchFactor);
    putI(r.acquisition, 0x48, 1);
    putI(r.acquisition, 0x54, 1);
    putI(r.acquisition, 0x60, 1);
    r.processing = QByteArray(404, '\0');
    // the result type and the results asked for, as the vendor software sent them on Sally (2026-12-09): absorbance;
    // a background asks for the interferogram and its single channel (6), a sample for the interferogram, phase, single
    // channel and absorbance (54). The board reports each in 0xd9 by the same bit; LibreIR keeps the single channels.
    putS(r.processing, 0x00, "AB", 4);
    putI(r.processing, 0x04, sample ? BitInterferogram | BitPhase | BitSample | BitRatio : BitInterferogram | BitSample);
    putD(r.processing, 0x08, s.high);
    putD(r.processing, 0x10, s.low);
    putD(r.processing, 0x20, range);
    putD(r.processing, 0x30, range);
    putD(r.processing, 0x38, range / 15798.0);
    putS(r.processing, 0x40, "B3", 4);
    putI(r.processing, 0x44, geo.ftSize);
    // the centre: counted back from the start with Mertz (ML), forward with MLP (seen: -7109 / +7109)
    putI(r.processing, 0x48, s.phaseCorrection == "MLP" ? -geo.centre : geo.centre);
    putS(r.processing, 0x4c, "ML", 4);
    putI(r.processing, 0x50, geo.phasePoints);
    putI(r.processing, 0x54, geo.phaseFt);
    putI(r.processing, 0x5c, 1);
    putS(r.processing, 0x60, "NO", 4);
    putS(r.processing, 0x84, "sample", 32);
    return r;
}

// ---- connect
bool SallyBench::connectBench(QJsonObject* identity, QString* error) {
    if (m_log) m_log->note("Sally: booting the interface board from " + m_files.folder);
    if (!m_drv.boot(m_files, &m_version, error, [this](const QString& n) { if (m_log) m_log->note(n); })) return false;
    // then as the vendor software: version, its text, the bench check, messages, counters
    qint32 w = 0;
    QString vsn, reply;
    if (!m_drv.tag(TagVersion, error) || !m_drv.readWord(&w, error) || !m_drv.versionText(&vsn, error) ||
        !m_drv.benchCommand("CHK501=0", &reply, error) || !readMessages(error))
        return false;
    if (identity)
        *identity = QJsonObject{{"instrument", "Sally"}, {"model", "IFS 66v/S"}, {"firmware", m_version},
                                {"board_memory_mb", m_drv.memoryMB()}, {"board_files", m_files.folder}};
    return true;
}

bool SallyBench::status(BenchStatus* st, QString*) {
    // no status page: idle unless measuring (the vendor software does not poll the board while idle)
    st->state = QStringLiteral("IDL");
    return true;
}

// one round: blocks, start, then (gain search) the signal or (run) wait for the result
// 0xdc until the board is not busy (the vendor software waits the same way; seen looping on 1)
bool SallyBench::waitNotBusy(QString* e) {
    QElapsedTimer t;
    t.start();
    for (;;) {
        qint32 busy = 0;
        if (!m_drv.tag(TagBusy, e) || !m_drv.readWord(&busy, e)) return false;
        if (busy == 0) return true;
        if (t.elapsed() > 60000) return fail(e, "the bench stays busy (no answer for a minute)");
        QThread::msleep(m_link->isSimulated() ? 1 : 100);
    }
}

bool SallyBench::readMessages(QString* e) {
    QStringList m;
    if (!m_drv.messages(&m, e)) return false;
    // the board also passes on its dialogue with the bench (seen on Sally: "CHN=1", "STA 00 ANS TST0", "RDY"): kept in
    // the traffic log only; anything else (fault texts, a non-zero STA) is a message for the operator
    static const QRegularExpression dialogue(QStringLiteral("^(STA 00\\b.*|[A-Z]{3}(=\\S*)?)$"));
    if (m_newRun) {   // a run's first report replaces the last one (only once the board has answered)
        m_newRun = false;
        QMutexLocker l(&m_healthMx);
        m_faults.clear();
    }
    for (const QString& t : m) {
        if (t.trimmed().isEmpty()) continue;   // a blank entry is no message
        if (dialogue.match(t.trimmed()).hasMatch()) {
            if (m_log) m_log->note("Sally bench: " + t.trimmed());
            continue;
        }
        const QString a = adviceFor(t);
        const QString line = a.isEmpty() ? t.trimmed() : t.trimmed() + " (" + a + ")";
        {   // the health report keeps each text once, whatever was already said in this run
            QMutexLocker l(&m_healthMx);
            if (!m_faults.contains(t.trimmed())) m_faults << t.trimmed();
        }
        if (m_messages.contains(line)) continue;
        if (m_log) m_log->note("Sally: " + line);
        m_messages << line;
    }
    QMutexLocker l(&m_healthMx);
    m_checked = QDateTime::currentDateTime();
    return true;
}

// 0xde: the board answers a count C (1 + its helper processors), then C words (at least one is read, as the vendor
// software does); the first word is returned
bool SallyBench::readCounters(qint32* first, QString* e) {
    qint32 c = 0, w = 0;
    if (!m_drv.tag(TagCounters, e) || !m_drv.readWord(&c, e)) return false;
    if (c < 0 || c > 64) return fail(e, QStringLiteral("unexpected answer from the board (counter count %1)").arg(c));
    for (int i = 0; i < std::max(1, int(c)); ++i) {
        if (!m_drv.readWord(&w, e)) return false;
        if (i == 0 && first) *first = w;
    }
    return true;
}

bool SallyBench::round(const Round& r, bool gainSearch, bool sample, double* signal, QString* e) {
    qint32 a = 0, b = 0;
    auto counters = [&] { return readCounters(&b, e); };
    auto word1 = [&](quint32 t) {
        if (t == TagMessages) return readMessages(e);
        if (t == TagBusy) return waitNotBusy(e);
        return m_drv.tag(t, e) && m_drv.readWord(&a, e);
    };
    if (!m_drv.tag(TagMode, e) || !m_drv.word(0, e) || !m_drv.tag(TagRun, e) || !m_drv.word(0, e)) return false;
    if (!gainSearch && !sample && !m_drv.tag(TagBackgroundRun, e)) return false;   // seen before a background's blocks
    const QByteArray p = encodeParams(r.params);
    QByteArray st20;
    if (!m_drv.tag(TagParams, e) || !m_drv.word(qint32(p.size()), e) || !m_drv.block(p, e) || !m_drv.tag(TagAcquisition, e) ||
        !m_drv.block(r.acquisition, e) || !m_drv.tag(TagProcessing, e) || !m_drv.block(r.processing, e))
        return false;
    if (!r.display.isEmpty() && (!m_drv.tag(TagDisplay, e) || !m_drv.block(r.display, e))) return false;
    if (!word1(TagBusy) || !word1(TagMessages) || !m_drv.tag(TagReady, e) || !m_drv.tag(TagStatusD4, e) ||
        !m_drv.readBlock(20, &st20, e))
        return false;
    if (gainSearch) {
        QByteArray d;
        if (!word1(TagMessages) || !m_drv.tag(TagStartB, e) || !m_drv.tag(TagStartA, e) || !word1(TagMessages) ||
            !word1(TagBusy) || !counters() || !m_drv.tag(TagScanInfo, e) || !m_drv.readWord(&a, e) || !m_drv.readBlock(8, &d, e))
            return false;
        if (!sample && !m_drv.tag(TagBackgroundGain, e)) return false;   // seen after a background's gain search
        if (!counters()) return false;
        double v = 0;
        std::memcpy(&v, d.constData(), 8);
        if (signal) *signal = v;
        return true;
    }
    return counters() && word1(TagMessages) && m_drv.tag(TagStartB, e) && m_drv.tag(sample ? TagStartA : TagStartBackground, e) &&
           counters() && word1(TagMessages);
}

bool SallyBench::measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                         QByteArray* specFile, Spectrum* sc, QString* e) {
    const int gain = run.sample ? s.gainSample : s.gainBackground;
    m_messages.clear();
    m_newRun = true;
    for (int i = 0; i < 2; ++i) {   // seen at the start of every measurement; a background with a fixed gain: de, 67, de
        if (!readCounters(nullptr, e)) return false;
        if (i == 0 && !run.sample && gain >= 0 && !m_drv.tag(TagBackgroundGain, e)) return false;
    }
    int gainCode = code("GNS", QString::number(gain)).toInt();
    if (gain < 0) {   // automatic: a one-scan search first, then the gain the vendor software would pick
        double signal = 0;
        if (!round(gainRound(s, run.sample), true, run.sample, &signal, e)) return false;
        gainCode = autoGain(signal, m_toBench.value("SGN").size());
        if (gainCode < 0) return fail(e, "The signal is too strong even at the lowest gain (detector overloaded): use a smaller aperture.");
        if (m_log) m_log->note(QStringLiteral("Sally: gain search peak %1 -> gain step %2").arg(signal).arg(gainCode));
    }
    if (!round(runRound(s, run.sample, gainCode), false, run.sample, nullptr, e)) return false;
    // wait for the result
    BenchStatus st;
    st.state = QStringLiteral("SCN");
    QElapsedTimer clock;
    clock.start();
    const double est = s.estimateSeconds();
    // the vendor software's polling, as on Sally (2026-12-09): dc, d9; d9 names the results that wait, one bit each
    // (ResultBit): de, then the result's tag; else de (and 0xca, the scans done, while de reports scanning), de, e1.
    // When the board is idle with nothing waiting: a background asks for its single channel with 0x7b; a sample is
    // finished. Stop: 0x69 once after the two de's, then the board finishes the scan and delivers. Abort: 0x8d after
    // each de until the board is idle.
    const quint32 want = run.sample ? BitSample : BitBackground;
    bool stopSent = false, keepSent = false, scansOver = false, have = false;
    int idlePolls = 0, scansDone = -1;
    QElapsedTimer abortClock;
    DataHeader h;
    QVector<float> y;
    for (;;) {
        qint32 busy = 0, ready = 0;
        if (!m_drv.tag(TagBusy, e) || !m_drv.readWord(&busy, e) || !m_drv.tag(TagDataReady, e) || !m_drv.readWord(&ready, e))
            return false;
        quint32 bit = nextResultBit(quint32(ready));
        bool counted = false;
        if (!bit && busy == 0) {
            ++idlePolls;
            if (have) break;   // every result read and the board idle
            if (!run.sample && !keepSent && (scansOver || idlePolls >= 3)) {   // seen: de, 0x7b, d9, then the result
                if (!readCounters(nullptr, e) || !m_drv.tag(TagKeepBackground, e) || !m_drv.tag(TagDataReady, e) ||
                    !m_drv.readWord(&ready, e))
                    return false;
                keepSent = counted = true;
                bit = nextResultBit(quint32(ready));
            }
        }
        if (bit) {   // seen: de, the result's tag, de, e1
            scansOver = true;
            DataHeader rh;
            QVector<float> ry;
            if ((!counted && !readCounters(nullptr, e)) || !m_drv.readData(&rh, &ry, e, resultTag(bit))) return false;
            if (m_log) m_log->note(QStringLiteral("Sally: result 0x%1 (%2 points)").arg(resultTag(bit), 0, 16).arg(rh.points));
            if (bit == want && rh.points > 0) {
                h = rh;
                y = ry;
                have = true;
            }
            // stopped before the first scan finished: the board reports the run over with an empty result (seen in emulation)
            if (rh.points == 0 && stopSent && !have) return fail(e, "stopped before the first scan was finished (nothing to keep)");
            if (!readCounters(nullptr, e) || !readMessages(e)) return false;
            continue;
        }
        const bool aborting = run.abort && *run.abort;
        if (aborting && abortClock.isValid() && busy == 0) return fail(e, "aborted");
        for (int i = 0; i < 2; ++i) {
            qint32 state = 0;
            if (!readCounters(&state, e)) return false;
            if (aborting && !m_drv.tag(TagAbort, e)) return false;
            if (!aborting && (state & 0x20)) {   // scanning: the scans done so far (seen)
                qint32 done = 0, w2 = 0;
                if (!m_drv.tag(TagScanCount, e) || !m_drv.readWord(&done, e) || !m_drv.readWord(&w2, e)) return false;
                scansDone = done;
            }
        }
        if (aborting && !abortClock.isValid()) abortClock.start();
        if (aborting && abortClock.elapsed() > 30000) return fail(e, "aborted (the bench did not confirm)");
        if (stop && !stopSent && !aborting) {
            if (!m_drv.tag(TagStop, e)) return false;
            stopSent = true;
            if (m_log) m_log->note("Sally: stop requested (the current scan is finished and delivered)");
        }
        if (!readMessages(e)) return false;
        if (progress) {
            const int done = scansDone >= 0 ? std::min(scansDone, s.scans)
                                            : int(std::min(0.99, clock.elapsed() / 1000.0 / std::max(1.0, est)) * s.scans);
            progress(done, s.scans, st);
        }
        if (clock.elapsed() > 120000 + 3000 * est)
            return fail(e, m_messages.isEmpty() ? QStringLiteral("no result from the bench (timed out)")
                                                : "no result from the bench; it reported: " + m_messages.join("; "));
        QThread::msleep(m_link->isSimulated() ? 1 : 100);
    }
    if (h.points < 2 || y.size() != h.points) return fail(e, "the result is empty");
    Spectrum out;
    out.ordinate = kSingleChannel;
    out.x.resize(h.points);
    out.y.resize(h.points);
    const double dx = (h.lastX - h.firstX) / (h.points - 1);
    for (int i = 0; i < h.points; ++i) {
        out.x[i] = h.firstX + dx * i;
        out.y[i] = y[i] * (h.scale != 0 ? h.scale : 1.0);
    }
    out.meta["scans"] = s.scans;
    if (stopSent) out.meta["stopped"] = true;   // fewer scans than asked for (the board does not report how many)
    out.meta["resolution"] = s.resolution;
    out.meta["instrument"] = "Sally";
    *sc = out;
    // a spectrometer file with the single channel and its parameters, as LibreIR keeps measured data
    SpecFile f;
    SpecBlock data;
    data.type = run.sample ? 0x0407 : 0x040b;
    data.data = y;
    SpecBlock par;
    par.isParams = true;
    par.type = run.sample ? 0x0417 : 0x041b;
    par.params = {{"NPT", h.points}, {"FXV", h.firstX}, {"LXV", h.lastX}, {"CSF", h.scale}, {"MXY", h.maxY}, {"MNY", h.minY},
                  {"DAT", QDateTime::currentDateTime().toString("dd/MM/yyyy")}, {"TIM", QDateTime::currentDateTime().toString("hh:mm:ss")}};
    SpecBlock acq;
    acq.isParams = true;
    acq.type = 0x30;
    acq.params = {{"NSS", s.scans}, {"RES", s.resolution}};
    f.blocks = {data, par, acq};
    if (specFile) *specFile = writeSpecFile(f);
    if (progress) progress(s.scans, s.scans, st);
    return true;
}

bool SallyBench::checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                             QString* e) {
    // the vendor software's cycle (seen, about every 0.3 s): the blocks and the display block, the run's start, then
    // dc/d9 until a result waits, de, da, de; a cycle is finished before leaving
    m_messages.clear();
    m_newRun = true;
    if (!readCounters(nullptr, e)) return false;
    const Round r = checkRound(s);
    for (int n = 0; !stop && (count <= 0 || n < count); ++n) {
        if (!round(r, false, true, nullptr, e)) return false;
        QElapsedTimer clock;
        clock.start();
        DataHeader h;
        QVector<float> y;
        for (;;) {
            qint32 busy = 0, ready = 0;
            if (!m_drv.tag(TagBusy, e) || !m_drv.readWord(&busy, e) || !m_drv.tag(TagDataReady, e) || !m_drv.readWord(&ready, e))
                return false;
            if (ready != 0) {   // the result named by its bit (else 0xda); it may still be empty, then poll on
                const quint32 bit = nextResultBit(quint32(ready));
                if (!readCounters(nullptr, e) || !m_drv.readData(&h, &y, e, bit ? resultTag(bit) : quint32(TagData)) ||
                    !readCounters(nullptr, e))
                    return false;
                if (h.points > 0) break;
            }
            if (clock.elapsed() > 20000) return fail(e, "no check-signal result from the bench (timed out)");
            QThread::msleep(m_link->isSimulated() ? 1 : 50);
        }
        if (h.points < 2 || y.size() != h.points) return fail(e, "the check-signal result is empty");
        Spectrum sc;
        sc.ordinate = kSingleChannel;
        sc.title = "Check signal";
        sc.x.resize(h.points);
        sc.y.resize(h.points);
        const double dx = (h.lastX - h.firstX) / (h.points - 1);
        int at = 0;
        for (int i = 0; i < h.points; ++i) {
            sc.x[i] = h.firstX + dx * i;
            sc.y[i] = y[i] * (h.scale != 0 ? h.scale : 1.0);
            if (std::abs(sc.y[i]) > std::abs(sc.y[at])) at = i;
        }
        sc.meta["instrument"] = "Sally";
        if (preview) preview(sc, std::abs(sc.y[at]), at);
    }
    return true;
}

bool SallyBench::vacuum(int, QString* e) { return fail(e, "Venting and evacuating Sally from LibreIR is not available yet."); }

bool SallyBench::simSampleIn() const {
    auto* sim = dynamic_cast<BoardSimulator*>(m_link.get());
    return sim && sim->sampleIn();
}
void SallyBench::setSimSample(bool in) {
    if (auto* sim = dynamic_cast<BoardSimulator*>(m_link.get())) sim->setSample(in);
}

// ---- health
void SallyBench::clearFaults() {
    QMutexLocker l(&m_healthMx);
    m_faults.clear();
}

QJsonObject SallyBench::healthReport() const {
    QMutexLocker l(&m_healthMx);
    return {{"faults", QJsonArray::fromStringList(m_faults)},
            {"checked", m_checked.isValid() ? m_checked.toString(Qt::ISODate) : QString()}};
}

// the simulator's faults: texts the board passes on (warning: the scanner in adjust mode; error: the laser missing)
void SallyBench::setSimFault(const QString& f) {
    auto* sim = dynamic_cast<BoardSimulator*>(m_link.get());
    if (!sim) return;
    m_simFault = f;
    sim->setFault(f == "warning" ? QStringLiteral("Scanner in adjust mode")
                  : f == "error" ? QStringLiteral("Laser A missing") : QString());
    clearFaults();
}

// ---- making one
// Sally's own lists, as offered on the bench (apertures, beamsplitter, beam path, detectors, gain switch, low-pass
// filter, sample changer, source, velocities) and its laser: LibreIR's built-in description of Sally, so that no file
// from the instrument's PC is needed. A set-up folder, when given, is read instead (tests/test_sallywire.cpp compares
// the two when the instrument's file is at hand: LIBREIR_SALLY_NTA).
QByteArray sallyBuiltInOptions() {
    return "[APT]\nVALUES=*!0=0.25mm@*!1=0.5 mm@*!2=1.0 mm@*!3=1.5 mm@*!4=2.0 mm@*!5=2.5 mm@*!6=3.0 mm@*!7=3.5 mm@*!8=4 mm@"
           "*!9=5 mm@*!10=6 mm@*!11=7 mm@*!12=8 mm@*!13=9 mm@*!14=10 mm@*!15=12 mm@\nENABLED=1\n"
           "[BMS]\nVALUES=*!-1=KBr@\nENABLED=1\n"
           "[CHN]\nVALUES=*!0=Closed@*!1=Front@\nENABLED=1\n"
           "[DTC]\nVALUES=*!0=Test Ramp@*!1=DTGS@\nENABLED=1\n"
           "[GSG]\nVALUES=*!1=OFF@*!8=ON@\nENABLED=1\n"
           "[LPF]\nVALUES=*!0=Open@*!1=1 ; 16 KHz@\nENABLED=1\n"
           "[SNR]\nVALUES=*!0=Background Position@*!1=1@*!2=2@*!3=3@*!4=4@*!5=5@*!6=6@*!7=7@*!8=8@*!9=9@*!10=10@*!11=11@"
           "*!12=12@*!13=13@*!14=14@*!15=15@\nENABLED=1\n"
           "[SRC]\nVALUES=*!0=MIR-Source@\nENABLED=1\n"
           "[VEL]\nVALUES=*!0=0 ;  1.6 KHz@*!1=1 ;  2.2 KHz@*!2=2 ;  3.0 KHz@*!3=3 ;  4.0 KHz@*!4=4 ;  5.0 KHz@*!5=5 ;  7.5 KHz@"
           "*!6=6 ; 10.0 KHz@*!7=7 ; 20.0 KHz@*!8=8 ; 40.0 KHz@*!9=9 ; 60.0 KHz@*!10=10 ; 80.0 KHz@*!11=11 ; 100.0 KHz@"
           "*!12=12 ; 130.0 KHz@*!13=13 ; 140.0 KHz@*!14=14 ; 150.0 KHz@*!15=15 ; 160.0 KHz@\nENABLED=1\n"
           "[INSTRUMENT]\nLWN=15798.0\nABP=16193\n";
}

std::unique_ptr<Bench> makeSallyBench(const QString& host, double simTimeScale, TrafficLog* log, const QString& folder, QString* error) {
    const bool sim = host.endsWith("-sim", Qt::CaseInsensitive);
    BoardFiles files;
    QString why;
    if (folder.isEmpty() || !readBoardFiles(folder, QStringLiteral("Ifs66vs"), &files, &why, 84, true)) {
        if (!folder.isEmpty() && log) log->note("Sally: no set-up file in " + folder + " (" + why + "): LibreIR's own lists");
        files = BoardFiles();
        files.folder = QStringLiteral("(built in)");
        files.options = sallyBuiltInOptions();
    }
    // the link adapter, version 2 (firmware/link-adapter): LibreIR speaks the bench's own dialogue (sallywire.h)
    std::unique_ptr<Wire> wire;
    if (sim) {
        wire = std::make_unique<WireSimulator>(simTimeScale, laserSetup(files.options).forChannel(1));
    } else {   // "sally" (the first USB serial port) or "sally:PORT"
        const QString port = host.section(':', 1);
        const QStringList ports = port.isEmpty() ? AdapterWire::adapters() : QStringList{port};
        QString why;
        for (const QString& p : ports) {   // the first port where the link adapter answers
            auto adapter = std::make_unique<AdapterWire>(p);
            if (adapter->open(&why)) {
                wire = std::move(adapter);
                break;
            }
        }
        if (!wire) {
            if (error) *error = ports.size() == 1 ? why : QStringLiteral("No link adapter found: plug Sally's link adapter into a USB port.");
            return nullptr;
        }
    }
    return std::make_unique<SallyWireBench>(std::move(wire), files, log);
}

}  // namespace ir
