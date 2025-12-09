cmake_minimum_required(VERSION 3.16)
project(cpp_db_gateway LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)


find_package(PostgreSQL REQUIRED)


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


target_include_directories(db_test
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)


target_link_libraries(db_test
    PRIVATE
        PostgreSQL::PostgreSQL
)