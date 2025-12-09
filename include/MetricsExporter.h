#pragma once

#include <vector>
#include <memory>
#include "Backend.h"

// 只负责把当前网关和各个 backend 的指标打印出来
class MetricsExporter {
public:
    static void log_snapshot(const std::vector<std::unique_ptr<Backend>>& backends);
};