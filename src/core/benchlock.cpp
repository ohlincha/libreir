#include "core/benchlock.h"

#include <QCoreApplication>
#include <QDir>
#include <QRegularExpression>

#ifdef Q_OS_WIN
#include <io.h>
#include <windows.h>
#else
#include <sys/file.h>
#endif

namespace ir {

namespace {
bool lockHandle(int fd) {
#ifdef Q_OS_WIN
    HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    if (h == INVALID_HANDLE_VALUE) return false;
    OVERLAPPED ov = {};
    return LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &ov);
#else
    return flock(fd, LOCK_EX | LOCK_NB) == 0;
#endif
}
void unlockHandle(int fd) {
#ifdef Q_OS_WIN
    HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(fd));
    OVERLAPPED ov = {};
    if (h != INVALID_HANDLE_VALUE) UnlockFileEx(h, 0, 1, 0, &ov);
#else
    flock(fd, LOCK_UN);
#endif
}
}  // namespace

BenchLock::~BenchLock() {
    if (m_held) unlockHandle(m_file.handle());   // (closing the file would end it, too)
}

bool BenchLock::acquire(const QString& path, bool* busy, qint64* owner, QString* why) {
    *busy = false;
    *owner = 0;
    m_file.setFileName(path);
    // another user's file may be readable only: a lock needs no more (flock, and LockFileEx on a handle opened for reading)
    const bool fresh = !m_file.exists();
    if (!m_file.open(QIODevice::ReadWrite) && !m_file.open(QIODevice::ReadOnly)) {
        *why = m_file.errorString();
        return false;
    }
    if (fresh) m_file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::WriteGroup
                                     | QFileDevice::ReadOther | QFileDevice::WriteOther);
    if (!lockHandle(m_file.handle())) {
        *busy = true;
        *owner = QString::fromLatin1(m_file.readAll()).trimmed().toLongLong();   // (written by the holder when it could)
        m_file.close();
        return false;
    }
    m_held = true;
    if (m_file.isWritable()) {   // for the message another program gives
        m_file.resize(0);
        m_file.write(QByteArray::number(QCoreApplication::applicationPid()));
        m_file.flush();
    }
    return true;
}

QString benchLockFolder() {
#ifdef Q_OS_WIN
    const QString dir = QDir::fromNativeSeparators(qEnvironmentVariable("ProgramData", QStringLiteral("C:/ProgramData"))) + "/LibreIR";
#else
    const QString dir = QStringLiteral("/tmp");
#endif
    QDir().mkpath(dir);
    return dir;
}

QString benchLockKey(const QString& host) {
    const QString a = host.section('@', -1).trimmed().toLower();
    if (a.startsWith("sally")) return QStringLiteral("sally");
    const int port = a.count(':') == 1 ? a.section(':', 1).toInt() : 0;
    const bool given = port > 0 && port < 65536;
    QString key = (given ? a.section(':', 0, 0) : a) + "_" + QString::number(given ? port : 80);
    key.replace(QRegularExpression(QStringLiteral("[^a-z0-9._-]")), QStringLiteral("_"));
    return key;
}

}  // namespace ir
