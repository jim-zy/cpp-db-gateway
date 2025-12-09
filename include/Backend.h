#pragma once

#include <string>
#include "ConnectionPool.h"
#include "Metrics.h"

enum class BackendRole {
    PRIMARY,
    REPLICA
};

class Backend {
public:
    Backend(std::string name,
            const DbConfig& config,
            std::size_t min_pool_size,
            std::size_t max_pool_size,
            BackendRole role);
    
    BackendMetrics& metrics() { return metrics_; }
    const BackendMetrics& metrics() const { return metrics_; }

    ~Backend() = default;

    BackendRole role() const { return role_; }

    // 简单探活：尝试 acquire/release 一次
    bool connect();

    const std::string& name()   const { return name_; }
    const std::string& host()   const { return config_.host; }
    int                 port()   const { return config_.port; }
    const std::string& dbname() const { return config_.dbname; }

    bool is_up() const { return up_; }

    // 将 backend 标记为可用，并清空连续失败计数
    void mark_up() {
        up_ = true;
        failure_count_ = 0;
    }

    // 将 backend 标记为不可用（通常由连续失败触发）
    void mark_down() {
        up_ = false;
    }

    // 记录一次“严重失败”（连接级 / 节点级错误），连续失败超过阈值就标记为 down
    void record_failure() {
        if (++failure_count_ >= failure_threshold_) {
            if (up_) {
                metrics_.failovers.fetch_add(1, std::memory_order_relaxed);
            }
            mark_down();
        }
    }

    // 在一次成功或普通 SQL 错误后重置连续失败计数
    void reset_failures() {
        failure_count_ = 0;
    }

    ConnectionPool&       pool()       { return pool_; }
    const ConnectionPool& pool() const { return pool_; }

    int active_connections() const {
        return pool_.active_connections();
    }

private:
    std::string name_;   // backend 名称，例如 "backend-1"
    DbConfig    config_;
    ConnectionPool pool_;
    bool        up_ = false;
    int failure_count_{0}; // 连续失败次数
    int failure_threshold_{3}; // 连续失败多少次判定为 down
    BackendRole role_{BackendRole::PRIMARY};
    BackendMetrics metrics_;
};