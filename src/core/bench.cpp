#include "core/bench.h"

#include "core/sallybench.h"
#include "core/trafficlog.h"

namespace ir {

HarryBench::HarryBench(const QString& host, double simTimeScale, TrafficLog* log) {
    if (host == "sim" || host.startsWith("sim")) {
        m_sim = std::make_shared<HarrySimulator>();
        m_sim->setTimeScale(simTimeScale);
        m_io = std::make_unique<SimHttpTransport>(m_sim);
    } else {
        m_io = std::make_unique<TcpHttpTransport>(host);
    }
    m_io->setLog(log);
    m_driver = std::make_unique<HarryDriver>(m_io.get());
}

std::unique_ptr<Bench> makeBench(const QString& host, double simTimeScale, TrafficLog* log, const QString& sallyFiles,
                                 QString* error) {
    if (host.startsWith("sally", Qt::CaseInsensitive)) return makeSallyBench(host, simTimeScale, log, sallyFiles, error);
    return std::make_unique<HarryBench>(host, simTimeScale, log);
}

}  // namespace ir
