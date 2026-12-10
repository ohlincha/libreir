#pragma once
// The bench's health: one level for the status dot (grey not connected, green OK, yellow warning, red cannot measure)
// and one part per component (source, laser, interferometer, ...) with its state, the values the bench reports and
// plain advice. Built from what each bench reports:
//   Harry, Selene: the diagnostics page (diag.htm: each checked function and its result) and the message page
//                  (msg.htm), both read on connect and on "Check again"; Harry also its vacuum states (stat.htm).
//   Sally:         the fault texts the interface board passes on (0xe1), since the connect or the last run's start.
// A report whose meaning is not known is shown as read, marked unknown (yellow), never guessed.
#include "core/harry.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QString>

namespace ir::health {

enum class Level { Grey = 0, Green = 1, Yellow = 2, Red = 3 };
QString levelName(Level l);              // "grey", "green", "yellow", "red"
Level levelFrom(const QString& name);

// Harry and Selene: one row of the diagnostics page (ID e.g. DIAG_SRC, the result text e.g. "OK")
Level diagLevel(const QString& id, const QString& result);
QString diagPart(const QString& id);     // "source", "laser", ... ("" for an ID not known)
// Harry and Selene: one row of the message page (ID NOERR: no error)
Level messageLevel(const QString& id, const QString& text);
// Harry: a vacuum state code (STPRESIC / STPRESSM; -1 not reported)
Level vacuumLevel(int code);
// Sally: one fault text -> its part ("laser", "interferometer", "detector", "electronics", "air", "messages") and level
Level sallyLevel(const QString& text, QString* part);

// The whole picture for the state's "health": level, parts (id, name, level, state, values [{name, value}], advice),
// checked (time of the last report). kind: "harry", "selene", "sally"; report: Bench::healthReport().
QJsonObject evaluate(const QString& kind, bool connected, const QJsonObject& report, const BenchStatus& status);

}  // namespace ir::health
