#pragma once

#include <libpq-fe.h>
#include <string>
#include <vector>
#include <mutex>
#include <condition_variable>
#include <atomic>

// 简单的 DB 配置结构
struct DbConfig {
    std::string host;
    int         port;
    std::string dbname;
    std::string user;
    std::string password;
};

// 每个 Backend 自己持有一个 ConnectionPool 实例
class ConnectionPool {
public:
    // min_size: 启动时预创建的连接数
    // max_size: 允许的最大连接数
    ConnectionPool(const DbConfig& config,
                   std::size_t min_size,
                   std::size_t max_size);

    ~ConnectionPool();

    ConnectionPool(const ConnectionPool&) = delete;
    ConnectionPool& operator=(const ConnectionPool&) = delete;

    // 线程安全：
    //  - 有空闲连接直接返回
    //  - 没空闲但 total < max_size -> 新建并返回
    //  - 达到 max_size -> 阻塞等待别人 release
    PGconn* acquire();

    // 线程安全：
    //  - is_broken=true 时，销毁这条连接（不再复用）
    void release(PGconn* conn, bool is_broken = false);

    // 当前正在使用的连接数
    int active_connections() const { return active_count_.load(); }

    // 当前总连接数（包括空闲 + 活跃）
    int total_connections() const { return total_count_.load(); }

    // 主动关闭连接池
    void shutdown();

    bool is_stopping() const { return stopping_.load(); }

private:
    // 内部辅助：在已加锁情况下创建一条新连接
    PGconn* create_connection_unlocked();

    // 配置与连接串
    DbConfig   config_;
    std::string conninfo_;

    const std::size_t min_size_;
    const std::size_t max_size_;

    // 统计：atomic 方便无锁读取
    std::atomic<int> active_count_{0};
    std::atomic<int> total_count_{0};

    // 空闲连接
    std::vector<PGconn*> idle_conns_;

    // 并发控制
    mutable std::mutex      mutex_;
    std::condition_variable cv_;
    std::atomic<bool>       stopping_{false};
};