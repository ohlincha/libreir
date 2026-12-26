#include "core/emulator.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QLocale>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTimeZone>

namespace ir {

HttpEmulator::HttpEmulator(std::shared_ptr<HarrySimulator> sim, QObject* parent) : QObject(parent), m_sim(std::move(sim)) {
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
        ++m_connections;
        while (QTcpSocket* s = m_server.nextPendingConnection()) {
            connect(s, &QTcpSocket::readyRead, this, [this, s] { readFrom(s); });
            connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
        }
    });
}

bool HttpEmulator::listen(const QHostAddress& address, quint16 port, QString* error) {
    if (m_server.listen(address, port)) return true;
    if (error) *error = m_server.errorString();
    return false;
}

static QByteArray httpDate(const QDateTime& t) {
    return QLocale::c().toString(t.toUTC(), "ddd, dd MMM yyyy HH:mm:ss").toLatin1() + " GMT";
}

QByteArray HttpEmulator::response(int status, const QString& type, const QByteArray& body) {
    const QByteArray date = httpDate(QDateTime::currentDateTimeUtc());
    const QByteArray reason = status == 200 ? "OK" : status == 404 ? "Not Found" : "Bad Request";
    return "HTTP/1.0 " + QByteArray::number(status) + " " + reason + "\r\nDate: " + date +
           "\r\nMIME-Version: 1.0\r\nServer: MicroWeb/1.0\r\nContent-Type: " + type.toLatin1() +
           "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nLast-Modified: " + date + "\r\n\r\n" + body;
}

QByteArray HttpEmulator::pageFromDir(const QString& path) const {
    if (m_pages.isEmpty()) return {};
    const QString name = path.section('?', 0, 0).mid(1);
    // only plain page names; the dynamic ones (status, commands, data files) always come from the simulator
    static const QRegularExpression ok("^[A-Za-z0-9_]+\\.htm$");
    if (!ok.match(name).hasMatch() || name == "stat.htm" || name == "cmd.htm") return {};
    QFile f(QDir(m_pages).filePath(name));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

void HttpEmulator::readFrom(QTcpSocket* s) {
    QByteArray buf = s->property("buf").toByteArray() + s->readAll();
    const qsizetype end = buf.indexOf("\r\n\r\n");
    if (end < 0) {
        s->setProperty("buf", buf);
        return;
    }
    const QList<QByteArray> lines = buf.left(end).split('\n');
    qsizetype bodyLen = 0;
    QJsonArray headers;
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray h = lines[i].trimmed();
        headers.append(QString::fromLatin1(h));
        if (h.toLower().startsWith("content-length:")) bodyLen = h.mid(15).trimmed().toLongLong();
    }
    if (buf.size() < end + 4 + bodyLen) {   // a POST body still coming
        s->setProperty("buf", buf);
        return;
    }
    s->setProperty("buf", QByteArray());
    const QByteArray reqBody = buf.mid(end + 4, bodyLen);
    const QList<QByteArray> parts = lines.value(0).trimmed().split(' ');
    const QString method = QString::fromLatin1(parts.value(0)), path = QString::fromLatin1(parts.value(1));
    QString type = "text/html", source = "simulator";
    int status = 200;
    QByteArray body = pageFromDir(path);
    const bool local = s->peerAddress().isLoopback();
    if (!body.isEmpty()) source = "pages";
    else if (local && path.startsWith("/_emulator/sample=")) {   // control from this computer: the film in or out
        m_sim->setSampleFollowsDdm(false);
        m_sim->setSample(path.endsWith("=1"));
        body = m_sim->sampleIn() ? "sample in" : "sample out";
        type = "text/plain";
        source = "control";
    }
    else if (method == "GET" && path.startsWith('/')) body = m_sim->handle(path, &type, &status);
    else { status = 400; body = "Bad request"; }
    const QString peer = s->peerAddress().toString() + ":" + QString::number(s->peerPort());
    s->write(response(status, type, body));
    s->flush();
    s->disconnectFromHost();   // HTTP/1.0: the bench closes after each answer
    if (onExchange) {
        QJsonObject o{{"t", QDateTime::currentDateTime().toString(Qt::ISODateWithMs)},
                      {"peer", peer},
                      {"request", QString::fromLatin1(lines.value(0).trimmed())}, {"headers", headers},
                      {"status", status}, {"type", type}, {"length", int(body.size())}, {"source", source}};
        if (!reqBody.isEmpty()) o["body"] = QString::fromLatin1(reqBody.left(4000));
        if (type.startsWith("text")) o["preview"] = QString::fromLatin1(body.left(200));
        if (status != 200) o["unknown"] = true;
        onExchange(o);
    }
}

}  // namespace ir
