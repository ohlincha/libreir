#include "core/bench.h"

#include "core/sallybench.h"
#include "core/trafficlog.h"

namespace ir {

HarryBench::HarryBench(const QString& host, double simTimeScale, TrafficLog* log, BenchModel model) : m_model(model) {
    if (host == "sim" || host.startsWith("sim") || host.endsWith("-sim", Qt::CaseInsensitive)) {
        m_sim = std::make_shared<HarrySimulator>(model);
        m_sim->setTimeScale(simTimeScale);
        m_io = std::make_unique<SimHttpTransport>(m_sim);
    } else {
        m_io = std::make_unique<TcpHttpTransport>(host);
    }
    m_io->setLog(log);
    m_driver = std::make_unique<HarryDriver>(m_io.get(), model);
}

std::unique_ptr<Bench> makeBench(const QString& host, double simTimeScale, TrafficLog* log, const QString& sallyFiles,
                                 QString* error) {
    if (host.startsWith("sally", Qt::CaseInsensitive)) return makeSallyBench(host, simTimeScale, log, sallyFiles, error);
    if (host.startsWith("selene", Qt::CaseInsensitive)) {
        const QString addr = host.endsWith("-sim", Qt::CaseInsensitive) ? QStringLiteral("selene-sim")
                                                                         : host.section('@', 1).trimmed();
        if (addr.isEmpty()) {
            if (error) *error = QStringLiteral("Selene's address: selene@<address>");
            return nullptr;
        }
        return std::make_unique<HarryBench>(addr, simTimeScale, log, BenchModel::Selene);
    }
    return std::make_unique<HarryBench>(host, simTimeScale, log);
}

}  // namespace ir
