#pragma once
// The microscope's motorised stage: a Lang MCL controller (2 axes, joystick) on a serial port, 9600 baud, 8 data
// bits, no parity, 2 stop bits, the PC sends only while CTS is on.
//
// Commands are short ASCII lines ending in CR:
//   j                     status; the controller answers 6 bytes (their meaning is not known yet: kept as hex)
//   U <reg> <value>       write a register: <reg> is ONE binary byte below 0x40, the value in decimal
//   U <reg+0x40> <value>  read it back to check (the answer is the value and CR)
//   U <reg+0x40>          read a register (C, D: the X and Y positions)
//   U 0x07 r              run: move to the targets in registers 0 (X) and 1 (Y)
//   U 0x07 j              joystick mode
// Registers: 0/1 target X/Y, 3/4 position X/Y (steps), 8 ramp, 9 speed, 13/14 spindle pitch X/Y, 15 resolution
// (0.1 µm units; 10 = 1 µm per step). An answer starting with "E" is an error text; one containing "AD" means an
// end switch was reached.
// At open: status, then ramp, speed, spindle X, spindle Y, resolution, each written and read back. Positions are
// polled; a move checks the travel limits, converts µm to steps and writes the targets before "run".
// Only these commands are ever sent (checkCommand). Untested on the real stage: the init sequence is as recorded
// from the vendor software, the moves follow its code.
#include <QByteArray>
#include <QElapsedTimer>
#include <QString>
#include <QStringList>
#include <functional>
#include <memory>

namespace ir {
namespace mcl {

struct Config {
    QString port;                   // e.g. COM2, ttyUSB0; "sim" for the simulator
    int ramp = 10, speed = 50, spindleX = 10000, spindleY = 10000;
    int resolution = 10;            // 0.1 µm units per step
    double minX = 0, maxX = 74000, minY = 0, maxY = 49000;   // µm
    int timeoutS = 30;              // a move's time limit
    double umPerStep() const { return resolution / 10.0; }
};

enum Reg { TargetX = 0, TargetY = 1, PosX = 3, PosY = 4, Mode = 7, Ramp = 8, Speed = 9, SpindleX = 13, SpindleY = 14,
           Resolution = 15 };

QByteArray writeRegister(int reg, qint64 value);
QByteArray verifyRegister(int reg, qint64 value);   // the read-back of a write, as the vendor software sends it
QByteArray readRegister(int reg);
QByteArray modeCommand(char mode);                   // 'r' run, 'j' joystick
QByteArray statusCommand();
// true if the stage may be sent these bytes (one of the forms above, known registers, numeric values in range)
bool checkCommand(const QByteArray& cmd, QString* why);

// One port to the controller: send a command, read its answer (up to CR, or exactly n bytes).
class Port {
public:
    virtual ~Port() = default;
    virtual bool open(QString* error) = 0;
    virtual bool send(const QByteArray& bytes, QString* error) = 0;
    // n < 0: up to and including CR; n > 0: exactly n bytes. False on timeout (out holds what came).
    virtual bool receive(int n, QByteArray* out, int timeoutMs) = 0;
    virtual bool simulated() const { return false; }
    virtual QString describe() const = 0;
};

std::unique_ptr<Port> serialPort(const QString& name);
std::unique_ptr<Port> simulatorPort(double timeScale = 1);   // a stage that moves at its set speed (time scale 0.05: 20x faster)

class Stage {
public:
    Stage(std::unique_ptr<Port> port, const Config& cfg);
    ~Stage();
    // every byte both ways ("out"/"in") and refusals ("note")
    void setTraffic(std::function<void(const QString& kind, const QByteArray& bytes, const QString& note)> f) { m_traffic = f; }

    bool open(QString* error);                        // opens the port, status, settings written and checked
    bool where(double* xUm, double* yUm, QString* error);
    bool moveTo(double xUm, double yUm, QString* error);   // starts the move; where() follows it
    bool setJoystick(bool on, QString* error);        // off: stays where it is (targets = position, run)
    bool moving() const { return m_moving; }
    bool joystick() const { return m_joystick; }
    bool simulated() const { return m_port->simulated(); }
    double targetX() const { return m_tx; }
    double targetY() const { return m_ty; }
    QString statusHex() const { return m_statusHex; }
    QString describe() const { return m_port->describe(); }
    const Config& config() const { return m_cfg; }
    bool inLimits(double xUm, double yUm, QString* why) const;
    static QStringList ports();                       // serial ports present
    static Config fromIni(const QString& path, const Config& base = Config());   // the vendor software's stage file

private:
    bool command(const QByteArray& cmd, int answer, QByteArray* reply, QString* error);
    bool write(int reg, qint64 value, QString* error);
    std::unique_ptr<Port> m_port;
    Config m_cfg;
    std::function<void(const QString&, const QByteArray&, const QString&)> m_traffic;
    QString m_statusHex;
    double m_tx = 0, m_ty = 0;
    bool m_moving = false, m_joystick = false;
};

}  // namespace mcl
}  // namespace ir
