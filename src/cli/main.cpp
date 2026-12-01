// LibreIRCLI: LibreIR as JSON on stdout (grows with the program).
#include "core/spectrum.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <cstdio>

using namespace ir;

static void print(const QJsonObject& o) {
    const QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact);
    fwrite(b.constData(), 1, b.size(), stdout);
    fputc('\n', stdout);
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QStringList a = app.arguments();
    a.removeFirst();
    if (a.isEmpty() || a[0] == "help") {
        fputs("LibreIRCLI " LIBREIR_VERSION " - Bruker FTIR (VERTEX 80v). C. André Ohlin, Umeå University\n"
              "  open FILE [--csv]     an OPUS or CSV file as a spectrum (OPUS: computed from its interferogram)\n"
              "  convert IN OUT        to .csv or .jdx\n", stdout);
        return a.isEmpty() ? 2 : 0;
    }
    if (a[0] == "version" || a[0] == "--version") {
        print({{"ok", true}, {"version", LIBREIR_VERSION}, {"author", "C. André Ohlin, Umeå University"}});
        return 0;
    }
    if (a[0] == "open" && a.size() > 1) {
        Spectrum s;
        QString e;
        if (!readSpectrumFile(a[1], &s, &e)) { print({{"ok", false}, {"error", e}}); return 1; }
        if (a.contains("--csv")) { const QByteArray b = toCsv(s); fwrite(b.constData(), 1, b.size(), stdout); return 0; }
        print({{"ok", true}, {"spectrum", s.toJson(false)}});
        return 0;
    }
    if (a[0] == "convert" && a.size() > 2) {
        Spectrum s;
        QString e;
        if (!readSpectrumFile(a[1], &s, &e) || !saveSpectrumFile(s, a[2], &e)) { print({{"ok", false}, {"error", e}}); return 1; }
        print({{"ok", true}, {"path", a[2]}, {"points", s.size()}});
        return 0;
    }
    print({{"ok", false}, {"error", "unknown command " + a[0]}});
    return 2;
}
