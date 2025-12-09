#include "ConnectionPool.h"

#include <iostream>

// 构造函数：保存配置，生成 conninfo，并预创建 min_size 连接
ConnectionPool::ConnectionPool(const DbConfig& config,
                               std::size_t min_size,
                               std::size_t max_size)
    : config_(config),
      min_size_(min_size),
      max_size_(max_size) {
    // 构造连接串
    conninfo_ = "host=" + config_.host +
                " port=" + std::to_string(config_.port) +
                " dbname=" + config_.dbname +
                " user=" + config_.user +
                " password=" + config_.password;

    // 预创建部分连接（在锁内）
    std::unique_lock<std::mutex> lock(mutex_);
    for (std::size_t i = 0; i < min_size_; ++i) {
        PGconn* conn = create_connection_unlocked();
        if (!conn) {
            std::cerr << "ConnectionPool: failed to create initial connection "
                      << i << std::endl;
            break;  // 失败就先不继续建了，后续 acquire 再尝试
        }
        idle_conns_.push_back(conn);
        total_count_++;
    }
}

// 析构：关闭池
ConnectionPool::~ConnectionPool() {
    shutdown();
}

PGconn* ConnectionPool::create_connection_unlocked() {
    PGconn* conn = PQconnectdb(conninfo_.c_str());
    if (PQstatus(conn) != CONNECTION_OK) {
        std::cerr << "ConnectionPool: connection failed: "
                  << PQerrorMessage(conn);
        PQfinish(conn);
        return nullptr;
    }
    return conn;
}

PGconn* ConnectionPool::acquire() {
    std::unique_lock<std::mutex> lock(mutex_);

    while (true) {
        if (stopping_) {
            return nullptr;
        }

        // 1. 有空闲连接，直接拿
        if (!idle_conns_.empty()) {
            PGconn* conn = idle_conns_.back();
            idle_conns_.pop_back();
            active_count_++;
            lock.unlock();
            return conn;
        }

        // 2. 没空闲，但还没到 max_size，可以新建一条
        if (static_cast<std::size_t>(total_count_.load()) < max_size_) {
            PGconn* conn = create_connection_unlocked();
            if (conn) {
                total_count_++;
                active_count_++;
                lock.unlock();
                return conn;
            } else {
                // 创建失败，避免死循环，稍微等一下其他线程释放连接
                cv_.wait(lock);
                continue;
            }
        }

        // 3. 达到 max_size，只能等待别人 release
        cv_.wait(lock);
    }
}

void ConnectionPool::release(PGconn* conn, bool is_broken) {
    if (!conn) return;

    std::unique_lock<std::mutex> lock(mutex_);

    active_count_--;

    if (stopping_ || is_broken) {
        // 不再复用，直接销毁
        PQfinish(conn);
        total_count_--;
    } else {
        // 放回空闲列表
        idle_conns_.push_back(conn);
    }

    // 唤醒一个等待 acquire 的线程
    cv_.notify_one();
}

void ConnectionPool::shutdown() {
    bool expected = false;
    if (!stopping_.compare_exchange_strong(expected, true)) {
        // 已经在 stopping 状态了，避免重复执行
        return;
    }

    std::unique_lock<std::mutex> lock(mutex_);

    // 关闭所有空闲连接
    for (PGconn* conn : idle_conns_) {
        PQfinish(conn);
        total_count_--;
    }
    idle_conns_.clear();

    // 这里没有强制关闭正在使用的连接：
    // 等 worker 调用 release 时会看到 stopping_ = true，
    // 然后直接 PQfinish() 这些连接。
    lock.unlock();

    // 唤醒所有等待中的 acquire
    cv_.notify_all();
}