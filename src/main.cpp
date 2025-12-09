#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <cstdlib>

#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "Backend.h"
#include "DbExecutor.h"
#include "ConnectionPool.h"
#include "ThreadPool.h"
#include "GatewayConfig.h"
#include "HealthChecker.h"


// 小工具函数
std::string get_env_or_default(const char* key, const char* def) {
    if (const char* v = std::getenv(key)) {
        return std::string(v);
    }
    return std::string(def);
}

int get_env_int_or_default(const char* key, int def) {
    if (const char* v = std::getenv(key)) {
        try {
            return std::stoi(v);
        } catch (...) {
            return def;
        }
    }
    return def;
}

// 轮询选择 Backend
Backend* pick_backend_round_robin(std::vector<std::unique_ptr<Backend>>& backends,
                                  size_t& index) {
    if (backends.empty()) {
        return nullptr;
    }
    Backend* b = backends[index % backends.size()].get();
    index++;
    return b;
}


// 读取一行 SQL（直到 '\n' 或连接关闭），简化版
bool read_line(int client_fd, std::string& sql) {
    sql.clear();
    char buf[1024];

    while (true) {
        ssize_t n = recv(client_fd, buf, sizeof(buf), 0);
        if (n < 0) {
            std::perror("recv");
            return false;
        }
        if (n == 0) {
            // 对端关闭
            return !sql.empty();
        }

        sql.append(buf, buf + n);
        auto pos = sql.find('\n');
        if (pos != std::string::npos) {
            sql.resize(pos);  // 截断到 '\n' 前
            return true;
        }
    }
}

int main() {
    // 从环境变量读取两个后端的配置
    std::string primary_host   = get_env_or_default("PG_PRIMARY_HOST", "localhost");
    int         primary_port   = get_env_int_or_default("PG_PRIMARY_PORT", 5432);
    std::string primary_db     = get_env_or_default("PG_PRIMARY_DB", "gateway_demo");
    std::string primary_user   = get_env_or_default("PG_PRIMARY_USER", "gateway_user");
    std::string primary_pass   = get_env_or_default("PG_PRIMARY_PASS", "gateway_pass");
    // Replica 配置
    std::string replica_host   = get_env_or_default("PG_REPLICA_HOST", "localhost");
    int         replica_port   = get_env_int_or_default("PG_REPLICA_PORT", 5432);
    std::string replica_db     = get_env_or_default("PG_REPLICA_DB", "gateway_demo");
    std::string replica_user   = get_env_or_default("PG_REPLICA_USER", "gateway_user");
    std::string replica_pass   = get_env_or_default("PG_REPLICA_PASS", "gateway_pass");

    DbConfig cfg1{primary_host, primary_port, primary_db, primary_user, primary_pass};
    DbConfig cfg2{replica_host, replica_port, replica_db, replica_user, replica_pass};
    
    std::vector<std::unique_ptr<Backend>> backends;
    // 每个 backend 的池：最小 1 个连接，最大 10 个
    backends.emplace_back(std::make_unique<Backend>("pg-primary", cfg1, 1, 10, BackendRole::PRIMARY));
    backends.emplace_back(std::make_unique<Backend>("pg-replica", cfg2, 1, 10, BackendRole::REPLICA));

    bool any_up = false;
    for (auto& b : backends) {
        if (b->connect()) {
            any_up = true;
        }
    }
    if (!any_up) {
        std::cerr << "No backend is available, exiting.\n";
        return 1;
    }

    // 2. 创建线程池
    GatewayConfig gw_cfg = load_gateway_config();
    ThreadPool pool(gw_cfg.worker_threads, gw_cfg.max_queue_size, backends);
    std::cout << "ThreadPool with "
                 << gw_cfg.worker_threads << " workers and "
                 << gw_cfg.max_queue_size << " max queue size created.\n";

    // 3. 启动健康检查器
    HealthChecker health_checker(backends, std::chrono::seconds(5));
    health_checker.start();
    std::cout << "HealthChecker started.\n";

    // 2. 创建监听 socket
    int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        std::perror("socket");
        return 1;
    }
// 设置地址复用
    int opt = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    // 绑定到端口 9000
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9000);
    addr.sin_addr.s_addr = INADDR_ANY;
    // 绑定
    if (bind(listen_fd, (sockaddr*)&addr, sizeof(addr)) < 0) {
        std::perror("bind");
        close(listen_fd);
        return 1;
    }

    if (listen(listen_fd, 16) < 0) {
        std::perror("listen");
        close(listen_fd);
        return 1;
    }

    std::cout << "Gateway listening on port 9000..." << std::endl;

    // 简单轮询负载均衡（后面我们会换成“按连接数选最闲的 backend”）
    size_t backend_index = 0;

    while (true) {
        // 接受客户端连接
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);
        int client_fd = accept(listen_fd, (sockaddr*)&client_addr, &client_len);
        if (client_fd < 0) {
            std::perror("accept");
            continue;
        }

        // std::cout << "Accepted a client." << std::endl;

        std::string sql;
        if (!read_line(client_fd, sql) || sql.empty()) {
            std::cerr << "Failed to read SQL from client." << std::endl;
            close(client_fd);
            continue;
        }

        // ✅ 新增：提交任务给线程池处理
        Request req{client_fd, std::move(sql)};
        pool.submit(std::move(req));
    }

    // 理论上走不到这里
    close(listen_fd);
    return 0;
}