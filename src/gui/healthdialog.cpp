#include "gui/healthdialog.h"
#include "gui/theme.h"
#include "core/session.h"
#include "core/teaching.h"

#include <QDateTime>
#include <algorithm>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QTextCursor>
#include <QVBoxLayout>

QColor healthColor(const QString& level) {
    const Theme& th = Theme::current();
    if (level == "green") return th.green;
    if (level == "yellow") return th.warn;
    if (level == "red") return th.bad;
    return th.faint;
}

QString healthWord(const QString& level) {
    if (level == "green") return QStringLiteral("OK");
    if (level == "yellow") return QStringLiteral("Warning");
    if (level == "red") return QStringLiteral("Fault");
    return QStringLiteral("Not connected");
}

static QPixmap dotPixmap(const QColor& c, int size) {
    QPixmap p(size * 2, size * 2);
    p.setDevicePixelRatio(2);
    p.fill(Qt::transparent);
    QPainter g(&p);
    g.setRenderHint(QPainter::Antialiasing);
    g.setPen(Qt::NoPen);
    g.setBrush(c);
    g.drawEllipse(QRectF(0.5, 0.5, size - 1, size - 1));
    return p;
}

static QLabel* text(const QString& t, const char* role = nullptr) {
    auto* l = new QLabel(t);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (role) l->setProperty("role", role);
    return l;
}

HealthDialog::HealthDialog(ir::Session* session, QWidget* parent) : QDialog(parent), m_session(session) {
    setWindowTitle("Diagnostics");
    setObjectName("healthDialog");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(12);
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    m_dot = new QLabel;
    m_summary = new QLabel;
    m_summary->setProperty("role", "title");
    m_checked = new QLabel;
    m_checked->setProperty("role", "muted");
    top->addWidget(m_dot);
    top->addWidget(m_summary, 1);
    top->addWidget(m_checked);
    v->addLayout(top);
    m_empty = text("Connect to a spectrometer to see its diagnostics.", "info");
    v->addWidget(m_empty);
    m_error = text(QString(), "error");   // a failed Check again: said here, not only behind this dialog
    m_error->setStyleSheet(QStringLiteral("color: %1;").arg(Theme::current().bad.name()));
    m_error->hide();
    v->addWidget(m_error);
    m_tabs = new QTabWidget;
    m_tabs->setObjectName("healthTabs");
    m_tabs->setDocumentMode(true);
    m_tabs->setUsesScrollButtons(false);
    m_tabs->setMinimumHeight(200);   // every part visible at once (no scrolling)
    v->addWidget(m_tabs, 1);
    // the administrator's command line: shown in admin mode on a bench that takes text commands
    m_cmdBox = new QFrame;
    m_cmdBox->setProperty("admin", true);
    {
        auto* cv = new QVBoxLayout(m_cmdBox);
        cv->setContentsMargins(10, 2, 0, 2);
        cv->setSpacing(6);
        auto* head = new QHBoxLayout;
        head->setSpacing(6);
        head->addWidget(text("COMMAND", "section"));
        auto* tag = new QLabel("Admin");
        tag->setProperty("role", "adminTag");
        head->addWidget(tag);
        head->addStretch(1);
        cv->addLayout(head);
        auto* row = new QHBoxLayout;
        m_cmdEdit = new QLineEdit;
        m_cmdEdit->setPlaceholderText("e.g. MSR56=4");
        m_cmdEdit->setToolTip("One command straight to the bench. It is not checked: it acts on the bench as typed. "
                              "Every command is logged.");
        m_send = new QPushButton("Send");
        m_send->setAutoDefault(false);   // Enter in the line sends once (returnPressed), not again through the button
        connect(m_cmdEdit, &QLineEdit::returnPressed, this, &HealthDialog::send);
        connect(m_send, &QPushButton::clicked, this, &HealthDialog::send);
        row->addWidget(m_cmdEdit, 1);
        row->addWidget(m_send);
        cv->addLayout(row);
        m_cmdLog = new QPlainTextEdit;
        m_cmdLog->setReadOnly(true);
        m_cmdLog->setObjectName("commandLog");
        m_cmdLog->setFixedHeight(96);
        m_cmdLog->setPlaceholderText("Answers appear here.");
        cv->addWidget(m_cmdLog);
    }
    m_cmdBox->hide();
    v->addWidget(m_cmdBox);
    connect(m_session, &ir::Session::jobFinished, this, [this](const QString& job, bool, const QString&) {
        if (job == "direct") refresh();
    });
    auto* buttons = new QHBoxLayout;
    m_check = new QPushButton("Check again");
    m_check->setAutoDefault(false);
    m_check->setToolTip("Read the bench's diagnostics again.");
    connect(m_check, &QPushButton::clicked, this, [this] {
        const QJsonObject r = m_session->handle({{"cmd", "health"}, {"check", true}});
        showError(r["ok"].toBool() ? QString() : r["error"].toString());
    });
    connect(m_session, &ir::Session::jobFinished, this, [this](const QString& job, bool ok, const QString& e) {
        if (job == "health") showError(ok ? QString() : e);
    });
    auto* close = new QPushButton("Close");
    close->setAutoDefault(false);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(m_check);
    buttons->addStretch(1);
    buttons->addWidget(close);
    v->addLayout(buttons);
    connect(m_session, &ir::Session::stateChanged, this, &HealthDialog::refresh);
    resize(560, 380);
    refresh();
}

void HealthDialog::send() {
    const QString c = m_cmdEdit->text().trimmed();
    if (c.isEmpty() || !m_send->isEnabled()) return;
    const QJsonObject r = m_session->handle({{"cmd", "direct"}, {"command", c}});
    if (!r["ok"].toBool()) {
        m_cmdLog->appendPlainText("> " + c + "\n" + r["error"].toString());
        return;
    }
    m_cmdEdit->selectAll();
}

void HealthDialog::showError(const QString& e) {
    const QDateTime when = QDateTime::fromString(m_shown["checked"].toString(), Qt::ISODate);
    m_error->setText(e.isEmpty() ? QString()
                                 : "Check failed: " + e +
                                       (when.isValid() ? " Shown below: the report from " + when.toString("HH:mm:ss") + "."
                                                       : QString()));
    m_error->setVisible(!e.isEmpty());
}

void HealthDialog::refresh() {
    const QJsonObject st = m_session->state();
    const QJsonObject h = st["health"].toObject();
    const bool connected = st["connected"].toBool(), busy = st["busy"].toBool();
    m_check->setEnabled(connected && !busy);
    m_check->setText(busy && st["job"].toString() == "health" ? QStringLiteral("Checking…") : QStringLiteral("Check again"));
    const QDateTime when = QDateTime::fromString(h["checked"].toString(), Qt::ISODate);
    m_checked->setText(connected && when.isValid() ? "Checked " + when.toString("HH:mm:ss") : QString());
    const bool direct = connected && st.contains("direct") && st["capabilities"].toObject()["direct_command"].toBool();
    if (direct == m_cmdBox->isHidden()) {
        m_cmdBox->setVisible(direct);
        if (direct) resize(width(), std::max(height(), 560));   // the parts' tabs keep their room
    }
    if (!direct) {   // administrator mode ended, signed out or disconnected: nothing typed or answered stays
        m_cmdEdit->clear();
        m_cmdLog->clear();
        m_logShown = -1;
    }
    m_cmdEdit->setEnabled(direct && !busy);
    m_send->setEnabled(direct && !busy);
    m_send->setText(busy && st["job"].toString() == "direct" ? QStringLiteral("Sending…") : QStringLiteral("Send"));
    const QJsonArray log = st["direct"].toArray();
    if (direct && st["direct_count"].toInt() != m_logShown) {   // this connection's commands, newest last
        m_logShown = st["direct_count"].toInt();
        QStringList lines;
        for (const QJsonValue& v : log) {
            const QJsonObject e = v.toObject();
            lines << QDateTime::fromString(e["time"].toString(), Qt::ISODate).toString("HH:mm:ss") + "  > " +
                         e["command"].toString();
            lines << (e.contains("error") ? "Failed: " + e["error"].toString() : e["answer"].toString());
        }
        m_cmdLog->setPlainText(lines.join('\n'));
        m_cmdLog->moveCursor(QTextCursor::End);
    }
    if (h == m_shown) return;   // nothing new: keep the chosen tab
    m_shown = h;
    const QString level = h["level"].toString("grey");
    m_dot->setPixmap(dotPixmap(healthColor(level), 14));
    const QJsonArray parts = h["parts"].toArray();
    QStringList flagged;
    for (const QJsonValue& pv : parts)
        if (pv.toObject()["level"].toString() == level && level != "green") flagged << pv.toObject()["name"].toString();
    const QString kind = st["instrument"].toString(), name = kind == ir::teaching::kKey ? ir::teaching::kName : kind;
    const QString bench = name.isEmpty() ? QString() : name.left(1).toUpper() + name.mid(1) + ": ";
    m_summary->setText(level == "grey"    ? QStringLiteral("Not connected")
                       : level == "green" ? bench + QStringLiteral("all parts OK")
                                          : bench + healthWord(level).toLower() + " (" + flagged.join(", ") + ")");
    m_empty->setVisible(parts.isEmpty());
    m_tabs->setVisible(!parts.isEmpty());
    const QString current = m_tabs->count() ? m_tabs->tabText(m_tabs->currentIndex()) : QString();
    while (m_tabs->count()) {
        QWidget* w = m_tabs->widget(0);
        m_tabs->removeTab(0);
        w->deleteLater();
    }
    int select = -1;
    for (const QJsonValue& pv : parts) {
        const QJsonObject p = pv.toObject();
        const QString pl = p["level"].toString();
        auto* page = new QScrollArea;   // a long message list scrolls in its tab; the buttons stay in view
        page->setFrameShape(QFrame::NoFrame);
        page->setWidgetResizable(true);
        page->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto* inner = new QWidget;
        inner->setObjectName("healthPage");
        page->setWidget(inner);
        auto* pvl = new QVBoxLayout(inner);
        pvl->setContentsMargins(6, 12, 6, 6);
        pvl->setSpacing(10);
        auto* state = new QLabel(p["state"].toString());
        state->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600; color: %1;")
                                 .arg((pl == "green" ? Theme::current().text : healthColor(pl)).name()));
        pvl->addWidget(state);
        auto* form = new QFormLayout;
        form->setHorizontalSpacing(16);
        form->setVerticalSpacing(6);
        for (const QJsonValue& vv : p["values"].toArray()) {
            const QJsonObject val = vv.toObject();
            form->addRow(text(val["name"].toString(), "info"), text(val["value"].toString()));
        }
        pvl->addLayout(form);
        pvl->addWidget(text("What to do", "section"));
        pvl->addWidget(text(p["advice"].toString()));
        pvl->addStretch(1);
        const int i = m_tabs->addTab(page, QIcon(dotPixmap(healthColor(pl), 10)), p["name"].toString());
        if (p["name"].toString() == current) select = i;
        if (select < 0 && pl != "green" && pl == level) select = i;   // first: the worst part
    }
    if (select >= 0) m_tabs->setCurrentIndex(select);
}
