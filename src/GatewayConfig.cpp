// src/GatewayConfig.cpp
#include "GatewayConfig.h"

#include <thread>
#include <cstdlib>
#include <iostream>
#include <string>

namespace {

// 读取一个正整数类型的 env，非法则回退默认值
std::size_t read_size_env(const char* name, std::size_t default_value) {
    if (const char* v = std::getenv(name)) {
        try {
            long long n = std::stoll(std::string(v));
            if (n > 0) {
                return static_cast<std::size_t>(n);
            } else {
                std::cerr << "[Config] Env " << name
                          << " is non-positive, using default "
                          << default_value << "\n";
            }
        } catch (...) {
            std::cerr << "[Config] Env " << name
                      << " is invalid, using default "
                      << default_value << "\n";
        }
    }
    return default_value;
}

} // namespace

GatewayConfig load_gateway_config() {
    GatewayConfig cfg{};

    unsigned int cores = std::thread::hardware_concurrency();
    std::size_t default_workers = 4;
    if (cores > 0) {
        default_workers = std::max<std::size_t>(
            4, static_cast<std::size_t>(cores) * 2
        );
    }

    cfg.worker_threads = read_size_env("GATEWAY_WORKERS", default_workers);

    // ✅ 新增：队列上限（默认 10000）
    std::size_t default_queue_size = 10000;
    cfg.max_queue_size = read_size_env("GATEWAY_MAX_QUEUE", default_queue_size);

    std::cout << "[Config] worker_threads = " << cfg.worker_threads
              << " (default=" << default_workers << ")\n";
    std::cout << "[Config] max_queue_size = " << cfg.max_queue_size
              << " (default=" << default_queue_size << ")\n";

    std::cout << "[Config] worker_threads = " << cfg.worker_threads
              << " (default=" << default_workers << ")\n";

    return cfg;
}