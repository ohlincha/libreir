#pragma once
// One LibreIR per bench on this computer: a lock that the operating system holds for the process (flock on Linux and macOS,
// LockFileEx on Windows). It ends with the process, also after a crash, whoever ran it and whatever the computer is called;
// the file itself is never deleted, so nobody has to clean up after anybody.
#include <QFile>
#include <QString>

namespace ir {

class BenchLock {
public:
    ~BenchLock();
    // false: another process holds it (*busy true, *owner its process number if known), or the file cannot be opened (*why)
    bool acquire(const QString& path, bool* busy, qint64* owner, QString* why);

private:
    QFile m_file;
    bool m_held = false;
};

QString benchLockFolder();                      // one folder for the whole computer: /tmp, or %ProgramData%\LibreIR
QString benchLockKey(const QString& host);      // address and port as the transport reads them, without the kind

}  // namespace ir
