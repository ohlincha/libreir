#pragma once
// Experiment files of the vendor software (.xpm: the spectrometer file's block format, parameters only: what to
// measure and how) read as a LibreIR method. Values the bench does not offer (another instrument's detector,
// aperture or velocity) are left out and listed, so the method never carries a setting LibreIR may not send.
#include "core/harry.h"
#include "core/methods.h"

#include <QStringList>

namespace ir {

bool isExperimentFile(const QString& path);   // by extension: .xpm (any case)
// choices: the lists the bench offers (Session's); skipped: "detector DTGS" ... for the values left out
bool readExperimentFile(const QString& path, const Choices& choices, Method* m, QStringList* skipped, QString* error);
bool experimentToMethod(const QByteArray& bytes, const QString& name, const Choices& choices, Method* m,
                        QStringList* skipped, QString* error);

}  // namespace ir
