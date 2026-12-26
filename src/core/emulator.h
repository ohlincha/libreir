#pragma once
// An emulated Harry on the network: HarrySimulator served over real TCP as plain HTTP/1.0, the way the bench's
// own server ("MicroWeb/1.0") answers: one request, one answer, then the connection is closed. For running the vendor software (or
// LibreIR) against a bench that is not there, and recording what it asks for. Every exchange is reported.
//
// Static pages (cfg.htm, opt_comp.htm, ...) can be served from files in a folder instead of the simulator's own
// (e.g. pages recorded from a real bench: these stay private and are never part of LibreIR).
#include "core/harry.h"

#include <QHostAddress>
#include <QJsonObject>
#include <QObject>
#include <QTcpServer>
#include <atomic>
#include <functional>
#include <memory>

class QTcpSocket;

namespace ir {

class HttpEmulator : public QObject {
    Q_OBJECT
public:
    explicit HttpEmulator(std::shared_ptr<HarrySimulator> sim, QObject* parent = nullptr);
    bool listen(const QHostAddress& address, quint16 port, QString* error);
    int connections() const { return m_connections; }   // so many so far
    quint16 port() const { return m_server.serverPort(); }
    void setPagesDir(const QString& dir) { m_pages = dir; }
    // called once per exchange: t, peer, request (line), headers, body (if any), status, type, length, source, preview
    std::function<void(const QJsonObject&)> onExchange;
    static QByteArray response(int status, const QString& type, const QByteArray& body);   // the bench's HTTP/1.0 form

private:
    void readFrom(QTcpSocket* s);
    QByteArray pageFromDir(const QString& path) const;
    QTcpServer m_server;
    std::atomic<int> m_connections = 0;
    std::shared_ptr<HarrySimulator> m_sim;
    QString m_pages;
};

}  // namespace ir
