#include "Backend.h"
#include <iostream>


Backend::Backend(std::string name,
                 const DbConfig& config,
                 std::size_t min_pool_size,
                 std::size_t max_pool_size,
                 BackendRole role)
    : name_(std::move(name)),
      config_(config),
      pool_(config_, min_pool_size, max_pool_size),
      up_(false),
      failure_count_(0),
      failure_threshold_(3),
      role_(role) {}



// connect() 用 “池里拿一条连接再还回去” 的方式做一次简单探活
bool Backend::connect() {
    PGconn* conn = pool_.acquire();
    if (!conn) {
        std::cerr << "Backend " << name_
                  << " initial acquire failed\n";
        up_ = false;
        return false;
    }

    // 简单做条 SELECT 1 也可以，这里先不强制要求
    pool_.release(conn, false);
    up_ = true;
    std::cout << "Backend " << name_
              << " is up: " << host() << ":" << port() << "\n";
    return true;
}
