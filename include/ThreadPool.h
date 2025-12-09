#pragma once

#include <vector>
#include <thread>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>

#include "Backend.h"
#include "SqlRouter.h"


// 从 main 里那个 Request 结构搬到这里来定义（避免重复定义）
struct Request {
    int         client_fd;
    std::string sql;
};

class ThreadPool {
public:
    ThreadPool(std::size_t num_workers,
               std::size_t max_queue_size,
               std::vector<std::unique_ptr<Backend>>& backends);

    ~ThreadPool();

    // 提交一个请求任务
    void submit(Request req);

private:
    void worker_loop();

    // ✅ 新增：内部选 backend 的辅助函数
    Backend* pick_backend_least_connections();
    Backend* pick_backend_for_sql(const std::string& sql); 

    std::vector<std::thread>                 workers_;
    std::queue<Request>                      queue_;
    std::mutex                               mutex_;
    std::condition_variable                  cv_;
    bool                                     stop_{false};

    // 指向 main 中那份 backends，不接管所有权
    std::vector<std::unique_ptr<Backend>>*   backends_;
    std::atomic<std::size_t>                 next_backend_index_{0};
    std::size_t                             max_queue_size_;
};