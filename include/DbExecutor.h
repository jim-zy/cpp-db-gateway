#pragma once

#include <string>

class Backend;

// 根据我们之前的逻辑，从 Backend 拿 PGconn 执行 SQL，并生成文本结果
std::string execute_sql(Backend& backend, const std::string& sql);