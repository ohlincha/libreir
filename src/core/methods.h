#pragma once
// A method: every measurement setting (all that the measurement request sends, and the range shown) with a name
// and a note, as JSON. A user's methods are in <data>/<user>/methods/; the lab's in <data>/methods/ (written by the
// administrator only, read by everyone).
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace ir {

struct Method {
    QString name, note, path, savedBy, saved;
    QJsonObject settings;   // ScanSettings::toJson()
    bool lab = false;
};

bool saveMethod(const QString& path, const Method& m, QString* error);
bool readMethod(const QString& path, Method* m, QString* error);
QVector<Method> listMethods(const QString& dir, bool lab);   // by name
QString methodFileName(const QString& name);                 // "Polymer film" -> "polymer-film.json"

}  // namespace ir
