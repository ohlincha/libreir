#pragma once
// Sally (an older vacuum bench run through an interface board and a 4-wire serial link; protocols/sally.md).
//
// The board in the bench runs a program that the PC sends over the link at connect time. That program, the board's
// firmware file and the bench's option lists come with the owner's copy of the vendor software. LibreIR does not
// ship them: the operator points LibreIR at the folder once ("Instrument files…"), and they are read from there.
//
//   link:     bytes both ways; control lines: reset, analyse, error (the error line is read, active low)
//   boot:     size the board memory (link peek), send the board program (first 100 bytes, line 0x14 low, the rest),
//             check the error line, words 0xaaaaaaaa, 6, memory, 0xd3 -> 1 word; 0xdf -> length + text (bench
//             firmware version, "EPR VSN ..."), then the firmware file listing that version: words 1, length, the file;
//             line 0x14 = 0x40, words 0x64, 0xd4 -> 20 bytes, line 0x14 = 0
//   commands: one 32-bit tag (little endian) then the tag's fixed blocks; see the Tag enum
#include "core/harry.h"   // Choice, Choices

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <atomic>
#include <functional>
#include <memory>

namespace ir {
namespace sally {

// ---- the owner's files
struct BoardFiles {
    QString folder;
    QString bootName;                    // the board program (os2acq.t84 for a board with three slave processors)
    QByteArray boot;
    QMap<QString, QByteArray> firmware;  // file name -> contents (PCI*.*: a short header, then Intel HEX)
    QString optionsName;                 // the bench's option lists (<bench>.nta as set up on the PC, else <bench>.nti)
    QByteArray options;
    bool complete() const { return !boot.isEmpty() && !firmware.isEmpty() && !options.isEmpty(); }
};
// Reads the files LibreIR needs from `folder` (names matched without regard to case). bench: the option-list file's
// base name ("Ifs66vs"). processors: 84 for three slave processors (os2acq.t84). False with `why` naming what is missing.
bool readBoardFiles(const QString& folder, const QString& bench, BoardFiles* out, QString* why, int processors = 84,
                    bool setupOnly = false);   // setupOnly: the set-up file alone (the link adapter needs no board files)
// The firmware file whose header lists `version` (as the bench reports it, e.g. "UIB2.09"); empty if none.
QString firmwareFor(const BoardFiles& f, const QString& version);
QStringList firmwareVersions(const QByteArray& firmwareFile);   // the header's version lines
// The version in the bench's answer to 0xdf ("... EPR VSN UIB2.09 ...").
QString benchVersion(const QString& vsnText);

// ---- option lists: INI sections [KEY] with VALUES=*!code=name@!code=name@ ('*' = offered on this bench) and ENABLED=0/1
struct Option {
    QString code, name;
    bool offered = false;
};
struct OptionList {
    QVector<Option> items;
    bool enabled = false;
};
QMap<QString, OptionList> parseOptions(const QByteArray& ini);
Choices offeredChoices(const QMap<QString, OptionList>& lists);
// the laser wavenumber: [INSTRUMENT] LWN, and per measurement channel the calibrated one ([CALIB] channel=wavenumber)
struct LaserSetup {
    double wavenumber = 15798.0;
    QMap<int, double> calibrated;
    int peakPosition = 15907;   // [INSTRUMENT] ABP, the interferogram peak's position (the scan start follows it)
    int startBase() const { return (peakPosition + 1) / 2; }   // seen: 15907 -> 7954, 16193 -> 8097
    double forChannel(int chn) const { return calibrated.value(chn, wavenumber); }
};
LaserSetup laserSetup(const QByteArray& ini);   // the '*' entries of the enabled lists

// ---- link
class Link {
public:
    virtual ~Link() = default;
    virtual bool write(const QByteArray& bytes, int timeoutMs, QString* error) = 0;
    virtual bool read(int n, QByteArray* out, int timeoutMs, QString* error) = 0;
    virtual bool setLine(int line, int value, QString* error) = 0;   // 0x14, 7 as the vendor's link driver numbers them
    virtual bool readLine(int line, int* value, QString* error) = 0; // 0x10: error flag (bit 0 clear = error)
    virtual bool reset(QString* error) = 0;
    virtual QString describe() const = 0;
    virtual bool isSimulated() const { return false; }
};

// ---- tags (the board program's command numbers)
// 0xd3's answer from the board program (the same in every version seen)
constexpr quint32 kBoardVersion = 0xab98984b;

// plain advice for the board's and bench's messages (empty when none is known)
QString adviceFor(const QString& message);

enum Tag : quint32 {
    TagFirmware = 0x01,   // + length + firmware file (boot only)
    TagParams = 0x02,     // + length + named parameters (12 bytes each, "END")
    TagAcquisition = 0x03,  // + 108 bytes
    TagProcessing = 0x04,   // + 404 bytes
    TagFirmwareEnd = 0x05,  // + 1 word (boot only)
    TagRun = 0x06,          // + 1 word
    TagDisplay = 0x07,      // + 48 bytes: the check signal's display (ints 0, 0, width 447, height 262; doubles at +0x18: 1, 4000, -1)
    TagUpload = 0x0b,       // + 1 word n, R 1 word, 152-byte parameter block, n floats
    TagMode = 0x12,         // + 1 word
    TagStop = 0x69,         // no data: finish the current scan and deliver (the operator's Stop; seen once, while polling)
    TagAbort = 0x8d,        // no data: abandon the run (the operator's Abort; seen after each 0xde while polling)
    TagStartA = 0x68, TagReady = 0x6f, TagStartB = 0x79,   // no data; a sample run and the gain search start with 0x79, 0x68
    TagStartBackground = 0x7f,  // a background run: 0x79, 0x7f
    TagBackgroundRun = 0x66,    // before a background's blocks
    TagBackgroundGain = 0x67,   // after a background's gain search
    TagBenchCommand = 0x6b, // + length + text ("CHK501=0\r\0") -> length + text
    TagPrepare = 0x64,      // boot only
    TagReset = 0x78,        // boot only (when the board asks for it)
    TagScanInfo = 0xc9,     // -> 1 word + 1 double
    TagStatusD4 = 0xd4,     // -> 5 words
    TagVersion = 0xd3,      // -> 1 word (kBoardVersion from the board program)
    TagDataReady = 0xd9,    // -> 1 word: which results wait, one bit each (ResultBit); 0 = none
    TagData = 0xda,         // -> 1 word link (0: this one), 152-byte header, 1 word, 1 word n, n floats: the background's
                            //    single channel (bit 0x01; after 0x7b)
    TagInterferogram = 0xcb,   // same shape: the interferogram (bit 0x02)
    TagSampleChannel = 0xdb,   // same shape: the sample's single channel (bit 0x04)
    TagPhase = 0xcd,           // same shape: the phase spectrum (bit 0x10)
    TagRatio = 0xcc,           // same shape: the sample against the stored background (bit 0x20)
    TagScanCount = 0xca,    // -> 2 words: scans done, 0 (polled while 0xde reports scanning, 0x20)
    TagKeepBackground = 0x7b,   // no data: a background run, once the board is idle -> the single channel (bit 0x01)
    TagBusy = 0xdc,         // -> 1 word (1: busy)
    TagCounters = 0xde,     // -> count C (= helpers + 1), then C words
    TagVsn = 0xdf,          // -> length + text
    TagMessages = 0xe1,     // -> count + messages
};

// 0xd9's bits and the result each one names (seen on Sally, 2026-12-09); the processing block's word at +0x04 asks for
// them by the same bits (background 6: interferogram + single channel; sample 54: interferogram, phase, single channel,
// ratio)
enum ResultBit : quint32 { BitBackground = 0x01, BitInterferogram = 0x02, BitSample = 0x04, BitPhase = 0x10, BitRatio = 0x20 };
quint32 resultTag(quint32 bit);    // 0 for a bit with no known result
quint32 nextResultBit(quint32 ready);   // the bit to read first (the board's order), 0 if none is known

struct Param {
    QByteArray name;   // up to 3 letters
    qint32 value = 0;
};
QByteArray encodeParams(const QVector<Param>& params);   // name4, type2 = 0, len2 = 2, value4 ... "END"
QVector<Param> decodeParams(const QByteArray& block, bool* ok = nullptr);

// The 152-byte parameter block that comes with every result (and that the PC sends with 0x0b).
struct DataHeader {
    qint32 kind = 1, kind2 = 1, run = 0, points = 0;
    qint32 w10 = 4, w14 = 4, w18 = 0, w1c = 0;
    double laser = 0, d28 = 0, d30 = 1, d38 = 0;
    qint32 w40 = 0, w44 = 0;
    double firstX = 0, lastX = 0;   // FXV, LXV (cm-1)
    double minY = 0, maxY = 0, scale = 1;   // MNY, MXY, CSF
    double d70 = 0, d78 = 0;
    qint32 w80 = 0, w84 = 0;
    double d88 = 0, d90 = 0;
    QByteArray encode() const;
    static bool decode(const QByteArray& b, DataHeader* h);
};


// ---- the board as LibreIR drives it
class Driver {
public:
    explicit Driver(Link* link) : m_link(link) {}
    using Note = std::function<void(const QString&)>;
    // Reset, size the board memory, send the board program and the firmware for the bench's version.
    bool boot(const BoardFiles& files, QString* version, QString* error, const Note& note = {});
    bool tag(quint32 t, QString* error);
    bool word(qint32 w, QString* error);
    bool block(const QByteArray& b, QString* error);
    bool readWord(qint32* w, QString* error, int timeoutMs = 20000);
    bool readBlock(int n, QByteArray* b, QString* error, int timeoutMs = 20000);
    // 0x6b: a text command to the bench ("CHK501=0"); the bench's answer
    bool benchCommand(const QString& text, QString* reply, QString* error);
    bool versionText(QString* text, QString* error);   // 0xdf
    bool messages(QStringList* out, QString* error);   // 0xe1: the bench's messages since the last call (e.g. "APT 14")
    // one result (0xda, 0xcb, 0xdb, 0xcd or 0xcc; spectra in cm-1 from header.firstX to header.lastX)
    bool readData(DataHeader* h, QVector<float>* y, QString* error, quint32 resultTag = TagData);
    int memoryMB() const { return m_memoryMB; }

private:
    bool peek(quint32 addr, quint32* v, QString* error);
    bool poke(quint32 addr, quint32 v, QString* error);
    bool probe(quint32 addr, bool* present, QString* error);
    Link* m_link;
    int m_memoryMB = 0;
};

// ---- a simulated board and bench on the other end of the link (offline work and tests)
class BoardSimulator : public Link {
public:
    BoardSimulator();
    bool write(const QByteArray& bytes, int timeoutMs, QString* error) override;
    bool read(int n, QByteArray* out, int timeoutMs, QString* error) override;
    bool setLine(int line, int value, QString* error) override;
    bool readLine(int line, int* value, QString* error) override;
    bool reset(QString* error) override;
    QString describe() const override { return QStringLiteral("simulated Sally"); }
    bool isSimulated() const override { return true; }
    void setMemoryMB(int mb) { m_memMB = mb; }
    void setSample(bool in) { m_sample = in; }   // a polystyrene film in the beam
    void setPeak(double p) { m_peak = p; }        // the gain search's answer (fraction of full scale)
    void setPollsPerRun(int n) { m_pollsPerRun = n; }   // 0xd9 polls before a run's result waits (0: at once)
    bool sampleIn() const { return m_sample; }
    QStringList benchCommands() const { return m_benchCommands; }   // texts received with 0x6b
    QVector<Param> lastParams() const { return m_params; }
    QByteArray lastAcquisition() const { return m_acq; }
    QByteArray lastProcessing() const { return m_proc; }
    bool booted() const { return m_state == Running; }
    QString firmwareReceived() const { return m_firmwareName; }
    QStringList tags() const { return m_tags; }   // every tag received since the boot, as hex
    void clearTags() { m_tags.clear(); }
    void addMessage(const QString& m) { m_messages << m; }   // given with the next 0xe1
    void setFault(const QString& text) { m_fault = text; }   // given with every 0xe1 while set ("" none)

private:
    enum State { Reset, Booting, Running };
    void process();
    bool need(int n) const { return m_in.size() - m_pos >= n; }
    bool scanning() const { return m_runs > 0 && !m_scanned && m_polls < m_pollsPerRun && !m_aborted; }
    qint32 takeWord();
    QByteArray take(int n);
    void out(qint32 w);
    void outBytes(const QByteArray& b);
    State m_state = Reset;
    QByteArray m_in, m_out;
    int m_pos = 0;
    int m_memMB = 4;
    QMap<quint32, quint32> m_mem;
    quint32 m_pending = 0;    // tag whose data has not all arrived
    QStringList m_benchCommands;
    QVector<Param> m_params;
    QByteArray m_acq, m_proc;
    QString m_firmwareName;
    int m_runs = 0;
    int m_pollsPerRun = 0, m_polls = 0;
    quint32 m_waiting = 0;    // result bits still to be read
    bool m_scanned = false;   // the run's scans are over
    bool m_background = false;   // the run was started as a background (0x7f)
    bool m_aborted = false;
    bool m_started = false;
    int m_uploadCount = 0;
    bool m_sample = false;
    double m_peak = 0.06;
    QStringList m_tags;
    QStringList m_messages;
    QString m_fault;
};

}  // namespace sally
}  // namespace ir
