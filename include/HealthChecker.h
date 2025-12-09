#pragma once

#include <vector>
#include <memory>
#include <thread>
#include <atomic>
#include <chrono>
#include "Backend.h"

// 周期性探活 Backend 的小工具类
class HealthChecker {
public:
    // interval：探活周期，例如 std::chrono::seconds(5)
    HealthChecker(std::vector<std::unique_ptr<Backend>>& backends,
                  std::chrono::milliseconds interval);

    ~HealthChecker();

    // 启动健康检查线程（只启动一次）
    void start();

    // 停止健康检查线程（可选，main 一般不会退出）
    void stop();

private:
    void run();  // 线程函数

    std::vector<std::unique_ptr<Backend>>& backends_;
    std::chrono::milliseconds interval_;
    std::thread worker_;
    std::atomic<bool> stop_{false};
};