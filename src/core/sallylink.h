#pragma once
// Sally's link through a USB link adapter (a microcontroller board between the PC's USB port and the bench's link
// cable, in place of the PC's old interface card). Frames over the adapter's USB serial port:
//
//   PC -> adapter: command byte, payload length (2 bytes, little endian), payload
//     'W' bytes                    send over the link (each byte acknowledged by the bench)   -> 'w' status
//     'R' n (4) timeout ms (2)     receive n bytes (at most 16384; timeout after the last byte)  -> 'r' status [n bytes]
//     'S' line (1) value (1)       set a control line (the numbers the vendor's driver uses)  -> 's' status
//     'G' line (1)                 read a control line                                        -> 'g' status value (1)
//     'X'                          reset the link (reset line pulsed)                         -> 'x' status
//     'V'                          the adapter's name and version                             -> 'v' length (1) text
//     'C' config (10)              use these roles and speed                                  -> 'c' status
//     'Q'                          the roles and speed in use                                 -> 'q' status config (10)
//     'P'                          find them (reset + one memory read per try; at open)       -> 'p' status [config (10)]
//   config: bit rate (4), cable pins (1..9, 0 none) of data out, data in, reset, analyse, error, flags
//   (bit 0 reset active low, bit 1 error active low)
//   status: 0 done, 1 timed out (no acknowledge / no data), 2 error
// The adapter's firmware: firmware/link-adapter (Raspberry Pi Pico or Pico 2).
#include "core/sally.h"

#include <memory>

class QSerialPort;

namespace ir {
namespace sally {

class SerialLink : public Link {
public:
    explicit SerialLink(const QString& portName);
    ~SerialLink() override;
    bool open(QString* error);   // opens the port, asks the adapter for its version and lets it find the link
    bool write(const QByteArray& bytes, int timeoutMs, QString* error) override;
    bool read(int n, QByteArray* out, int timeoutMs, QString* error) override;
    bool setLine(int line, int value, QString* error) override;
    bool readLine(int line, int* value, QString* error) override;
    bool reset(QString* error) override;
    QString describe() const override;
    QString adapterVersion() const { return m_version; }
    static QStringList adapters();   // serial ports that look like a link adapter (USB serial)

private:
    bool command(char cmd, const QByteArray& payload, int timeoutMs, QByteArray* reply, int replyLen, QString* error);
    bool readExactly(int n, QByteArray* out, int timeoutMs);
    QString m_name, m_version;
    std::unique_ptr<QSerialPort> m_port;
};

}  // namespace sally
}  // namespace ir
