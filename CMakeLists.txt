cmake_minimum_required(VERSION 3.16)
project(cpp_db_gateway LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 继续用自动查找的方式
find_package(PostgreSQL REQUIRED)

# 可执行文件，列出所有源文件
add_executable(db_test
    src/main.cpp
    src/Backend.cpp
    src/DbExecutor.cpp
    src/ConnectionPool.cpp
    src/ThreadPool.cpp
    src/GatewayConfig.cpp
    src/HealthChecker.cpp
    src/SqlRouter.cpp 
    src/MetricsExporter.cpp
)

# 让编译器能找到你的头文件（include/）
target_include_directories(db_test
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 现代写法：直接链接 PostgreSQL::PostgreSQL
# CMake 官方文档说明这个 imported target 会自动携带
# PostgreSQL_INCLUDE_DIRS / PostgreSQL_LIBRARIES 等使用需求
target_link_libraries(db_test
    PRIVATE
        PostgreSQL::PostgreSQL
)