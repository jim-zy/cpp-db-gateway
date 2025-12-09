#include "DbExecutor.h"
#include "Backend.h"
#include "ConnectionPool.h"
#include "Metrics.h"

#include <libpq-fe.h>
#include <string>
#include <iostream>

std::string execute_sql(Backend& backend, const std::string& sql) {
    ConnectionPool& pool = backend.pool();
    auto& gm = GatewayMetrics::instance();
    BackendMetrics& bm = backend.metrics();

    // 先更新总查询数
    bm.total_queries.fetch_add(1, std::memory_order_relaxed);

    PGconn* conn = pool.acquire();
    if (!conn) {
        bm.failed_queries.fetch_add(1, std::memory_order_relaxed);
        gm.total_errors.fetch_add(1, std::memory_order_relaxed);
        return "ERR failed to acquire connection from pool\n";
    }

    bool is_broken = false;
    std::string out;

    PGresult* res = PQexec(conn, sql.c_str());
    if (!res) {
        out = "ERR PQexec returned null\n";
        is_broken = true;
        bm.failed_queries.fetch_add(1, std::memory_order_relaxed);
        gm.total_errors.fetch_add(1, std::memory_order_relaxed);
        backend.record_failure();
        pool.release(conn, is_broken);
        return out;
    }

    if (PQstatus(conn) != CONNECTION_OK) {
        is_broken = true;
        bm.failed_queries.fetch_add(1, std::memory_order_relaxed);
        gm.total_errors.fetch_add(1, std::memory_order_relaxed);
        backend.record_failure();
    }

    ExecStatusType status = PQresultStatus(res);

    if (status == PGRES_FATAL_ERROR) {
        is_broken = true;
        bm.failed_queries.fetch_add(1, std::memory_order_relaxed);
        gm.total_errors.fetch_add(1, std::memory_order_relaxed);
        backend.record_failure();
    }

    if (status != PGRES_TUPLES_OK && status != PGRES_COMMAND_OK) {
        std::string err = PQerrorMessage(conn);
        out = "ERR " + err;
        PQclear(res);
        bm.failed_queries.fetch_add(1, std::memory_order_relaxed);
        gm.total_errors.fetch_add(1, std::memory_order_relaxed);
        if (!is_broken) {
            // Syntax or other SQL-level error; treat backend as healthy and clear consecutive-failure count.
            backend.reset_failures();
        }
        pool.release(conn, is_broken);
        return out;
    }

    if (status == PGRES_COMMAND_OK) {
        // 非查询语句，例如 INSERT/UPDATE/DELETE
        backend.reset_failures();
        out = "OK 0 0\n";
        PQclear(res);
        gm.total_success.fetch_add(1, std::memory_order_relaxed);
        pool.release(conn, is_broken);
        return out;
    }

    // 查询语句，返回结果集
    int rows = PQntuples(res);
    int cols = PQnfields(res);

    out.reserve(256); // 简单预留一点空间
    out += "OK " + std::to_string(rows) + " " + std::to_string(cols) + "\n";

    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < cols; ++j) {
            char* val = PQgetvalue(res, i, j);
            out += (val ? val : "NULL");
            if (j + 1 < cols) out += " | ";
        }
        out += "\n";
    }

    PQclear(res);
    gm.total_success.fetch_add(1, std::memory_order_relaxed);
    backend.reset_failures();
    pool.release(conn, is_broken);
    return out;
}