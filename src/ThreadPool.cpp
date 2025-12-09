#include "ThreadPool.h"
#include "DbExecutor.h"
#include "Metrics.h"    // 下一步会用，现在 include 上没问题
#include "SqlRouter.h"

#include <iostream>
#include <sstream>
#include <unistd.h>
#include <sys/socket.h>

#include <climits>
#include <cstring>

// 只在本文件可见的日志工具
namespace {
    std::mutex log_mutex;

    void log_line(const std::string& line) {
        std::lock_guard<std::mutex> lock(log_mutex);
        std::cout << line << std::endl;  // 别忘了 endl 或 '\n'
    }
}

// 构造：保存 backends 指针，并启动 worker 线程
ThreadPool::ThreadPool(std::size_t num_workers,
                       std::size_t max_queue_size,
                       std::vector<std::unique_ptr<Backend>>& backends)
    : backends_(&backends),
      stop_(false),
      next_backend_index_(0),
      max_queue_size_(max_queue_size) {
    workers_.reserve(num_workers);
    for (std::size_t i = 0; i < num_workers; ++i) {
        workers_.emplace_back(&ThreadPool::worker_loop, this);
    }
}

// 析构：通知所有 worker 退出，并 join
ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();

    for (auto& t : workers_) {
        if (t.joinable()) {
            t.join();
        }
    }
}

// 提交任务：push 到队列并唤醒一个 worker
void ThreadPool::submit(Request req) {
    auto& gm = GatewayMetrics::instance();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) {
            // 已经在停止过程，不再接受新任务
            return;
        }
        // ✅ 新增：如果队列满了，拒绝新任务
        if (queue_.size() >= max_queue_size_) {
            const char* msg = "ERR server busy, try later\n";
            ::send(req.client_fd, msg, strlen(msg), 0);
            ::close(req.client_fd);
            log_line("[ThreadPool] Task queue full, rejected new request.");
            gm.rejected_requests.fetch_add(1, std::memory_order_relaxed);

            return;
        }
        // 正常加入队列
        gm.total_requests.fetch_add(1, std::memory_order_relaxed);

        queue_.push(std::move(req));
    }
    cv_.notify_one();
}

Backend* ThreadPool::pick_backend_for_sql(const std::string& sql) {
    // 根据 SQL 的读/写类型选择合适角色的 backend
    SqlAnalysis analysis = SqlRouter::analyze(sql);
    SqlKind kind = analysis.kind;

    BackendRole target_role;
    
    if (analysis.force_primary) {
        log_line("[ThreadPool] Forcing PRIMARY backend for SQL: " + sql);
        target_role = BackendRole::PRIMARY;
    } else if (analysis.force_replica) {
        log_line("[ThreadPool] Forcing REPLICA backend for SQL: " + sql);
        target_role = BackendRole::REPLICA;
    } else {
        if (kind == SqlKind::Read) {
            log_line("[ThreadPool] Prefer REPLICA backend for read SQL: " + sql);
            target_role = BackendRole::REPLICA;
        } else {
            log_line("[ThreadPool] Prefer PRIMARY backend for non-read SQL: " + sql);
            target_role = BackendRole::PRIMARY;
        }
    }

    auto& backends = *backends_;
    if (backends.empty()) {
        return nullptr;
    }

    const std::size_t n = backends.size();
    std::size_t start = next_backend_index_.fetch_add(1, std::memory_order_relaxed);
    start %= n;

    Backend* best = nullptr;
    int best_active = INT_MAX;

    // 先在目标角色中按 least-connections 选一个
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t idx = (start + i) % n;
        Backend* b = backends[idx].get();
        if (!b) continue;
        if (!b->is_up()) continue;
        if (b->role() != target_role) continue;

        int active = b->active_connections();
        if (active < best_active) {
            best_active = active;
            best = b;
        }
    }

    Backend* chosen = nullptr;
    bool used_fallback = false;

    if (best) {
        chosen = best;
    } else {
        // 如果没有任何目标角色且 up 的 backend（比如没有 Replica），
        // 降级为在所有 up 的 backend 中做一次 least-connections。
        chosen = pick_backend_least_connections();
        used_fallback = true;
    }

    if (chosen) {
        std::ostringstream oss;
        oss << "[ThreadPool] Final routing"
            << (used_fallback ? " (fallback)" : "")
            << " backend=" << chosen->name()
            << " role=" << (chosen->role() == BackendRole::PRIMARY ? "PRIMARY" : "REPLICA")
            << " sql=" << sql;
        log_line(oss.str());
    }

    return chosen;
}

Backend* ThreadPool::pick_backend_least_connections() {
    auto& backends = *backends_;
    if (backends.empty()) {
        return nullptr;
    }

    const std::size_t n = backends.size();

    // 用 atomic 的下标作为“旋转起点”，避免每次都从 0 开始
    std::size_t start = next_backend_index_.fetch_add(1, std::memory_order_relaxed);
    start %= n;

    Backend* best = nullptr;
    int best_active = INT_MAX;

    // 一共看 n 个 backend，从 start 开始环形遍历
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t idx = (start + i) % n;
        Backend* b = backends[idx].get();
        if (!b || !b->is_up()) {
            continue;
        }

        int active = b->active_connections();

        if (active < best_active) {
            best_active = active;
            best = b;
        }
    }

    if (best) {
        return best;
    }

    // 如果没有任何 up 节点（全 down），做一个保底策略：
    // 按 start 顺序找第一个非空 backend 返回，交给上层决定怎么报错。
    for (std::size_t i = 0; i < n; ++i) {
        std::size_t idx = (start + i) % n;
        Backend* b = backends[idx].get();
        if (b) return b;
    }
    return nullptr;
}

void ThreadPool::worker_loop() {
    while (true) {
        Request req;

        // 1. 从队列中取任务
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] {
                return stop_ || !queue_.empty();
            });

            if (stop_ && queue_.empty()) {
                return; // 收到停止信号且没任务了，退出线程
            }

            req = std::move(queue_.front());
            queue_.pop();
        }

        // 2. 选一个 backend（基于 SQL 的读/写路由）
        Backend* backend = pick_backend_for_sql(req.sql);
        if (!backend) {
            std::string err = "ERR no backend available\n";
            ::send(req.client_fd, err.c_str(), err.size(), 0);
            ::close(req.client_fd);
            continue;
        }

        int active_before = backend->active_connections();

        // 3. 执行 SQL（内部通过连接池 acquire/release）
        std::string result = execute_sql(*backend, req.sql);

        int active_after = backend->active_connections();
        
        // 简单日志输出
        std::ostringstream oss;
        oss <<"[Worker "<< std::this_thread::get_id()
            << "] Backend " << backend->name()
            << " before=:" << active_before
            << " after=" << active_after
            << " sql=" << req.sql;
        log_line(oss.str());

        // 4. 发送结果 & 关闭连接
        ssize_t sent = ::send(req.client_fd, result.c_str(), result.size(), 0);
        if (sent < 0) {
            std::perror("send");
        }
        ::close(req.client_fd);
    }
}