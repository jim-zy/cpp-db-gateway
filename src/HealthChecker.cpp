#include "HealthChecker.h"
#include "MetricsExporter.h"
#include <iostream>

HealthChecker::HealthChecker(std::vector<std::unique_ptr<Backend>>& backends,
                             std::chrono::milliseconds interval)
    : backends_(backends),
      interval_(interval)
{
}

HealthChecker::~HealthChecker() {
    stop();
}

void HealthChecker::start() {
    // 已经启动就不重复启动
    if (worker_.joinable()) {
        return;
    }

    stop_ = false;
    worker_ = std::thread(&HealthChecker::run, this);
}

void HealthChecker::stop() {
    // 通知线程退出并 join
    stop_ = true;
    if (worker_.joinable()) {
        worker_.join();
    }
}

void HealthChecker::run() {
    int counter = 0;

    while (!stop_) {
        for (auto& bptr : backends_) {
            if (!bptr) continue;
            Backend& backend = *bptr;

            // 只探活当前 DOWN 的节点
            if (!backend.is_up()) {
                if (backend.connect()) {
                    backend.mark_up();
                    std::cout << "[Health] Backend " << backend.name()
                              << " recovered and marked UP\n";
                } else {
                    std::cout << "[Health] Backend " << backend.name()
                              << " still DOWN\n";
                }
            }
        }

        if (++counter % 12 == 0) {
            MetricsExporter::log_snapshot(backends_);
        }

        std::this_thread::sleep_for(interval_);
    }
}