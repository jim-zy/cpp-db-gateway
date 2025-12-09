#pragma once

#include <atomic>
#include <cstdint>
#include <string>

// 每个 Backend 自己维护的一组指标
struct BackendMetrics {
    // 该 backend 上收到的总查询数
    std::atomic<std::uint64_t> total_queries{0};

    // 在该 backend 上执行失败的查询数（SQL 错误 + 连接错误）
    std::atomic<std::uint64_t> failed_queries{0};

    // 该 backend 被标记为 down（failover）的次数
    std::atomic<std::uint64_t> failovers{0};

    // （可选）恢复次数，如果你之后想在 HealthChecker 里用可以加：
    // std::atomic<std::uint64_t> recoveries{0};
};

// 网关级别的整体指标（单例）
class GatewayMetrics {
public:
    static GatewayMetrics& instance() {
        static GatewayMetrics instance;
        return instance;
    }

    // 进入网关的总请求数（成功 + 失败 + 被拒绝）
    std::atomic<std::uint64_t> total_requests{0};

    // 成功执行的请求数
    std::atomic<std::uint64_t> total_success{0};

    // 执行失败的请求数（包括 SQL 错误和连接/超时等）
    std::atomic<std::uint64_t> total_errors{0};

    // 在线程池入口因队列满而被拒绝的请求数
    std::atomic<std::uint64_t> rejected_requests{0};

private:
    GatewayMetrics() = default;
    ~GatewayMetrics() = default;

    // 不允许拷贝 / 赋值
    GatewayMetrics(const GatewayMetrics&) = delete;
    GatewayMetrics& operator=(const GatewayMetrics&) = delete;
};