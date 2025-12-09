#include "MetricsExporter.h"
#include "Metrics.h"

#include <iostream>

void MetricsExporter::log_snapshot(const std::vector<std::unique_ptr<Backend>>& backends) {
    auto& gm = GatewayMetrics::instance();

    std::cout << "\n===== [Metrics Snapshot] =====\n";
    std::cout << "[Gateway]\n";
    std::cout << "  total_requests    = " << gm.total_requests.load() << "\n";
    std::cout << "  total_success     = " << gm.total_success.load() << "\n";
    std::cout << "  total_errors      = " << gm.total_errors.load() << "\n";
    std::cout << "  rejected_requests = " << gm.rejected_requests.load() << "\n";

    std::cout << "[Backends]\n";
    for (const auto& bptr : backends) {
        if (!bptr) continue;
        const Backend& b = *bptr;
        const BackendMetrics& bm = b.metrics();

        std::cout << "  - name            = " << b.name() << "\n";
        std::cout << "    up              = " << (b.is_up() ? 1 : 0) << "\n";
        std::cout << "    role            = "
                  << (b.role() == BackendRole::PRIMARY ? "Primary" : "Replica") << "\n";
        std::cout << "    active_conns    = " << b.active_connections() << "\n";
        std::cout << "    total_queries   = " << bm.total_queries.load() << "\n";
        std::cout << "    failed_queries  = " << bm.failed_queries.load() << "\n";
        std::cout << "    failovers       = " << bm.failovers.load() << "\n";
    }

    std::cout << "==============================\n\n";
}