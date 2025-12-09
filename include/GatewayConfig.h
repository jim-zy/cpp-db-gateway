#pragma once

#include <cstddef>

struct GatewayConfig {
    std::size_t worker_threads;
    // 以后可以在这里加：
    std::size_t max_queue_size;
    // int listen_port;
};

GatewayConfig load_gateway_config();