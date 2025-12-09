// SqlRouter.h

#pragma once
#include <string>
#include <optional>

enum class SqlKind {
    Read,
    Write,
    Unknown
};

enum class TxControlKind {
    None,
    Begin,
    Commit,
    Rollback,
    Other
};

struct SqlAnalysis {
    SqlKind kind;                       // 仍然是读/写/Unknown 的粗分类
    TxControlKind tx_control;           // 是否是事务控制语句
    std::optional<std::string> table;   // 解析到的首个表名（如果有）
    bool force_primary = false;         // 来自 hint 的强制主库路由
    bool force_replica = false;         // 来自 hint 的强制从库路由
};

class SqlRouter {
public:
    // 原来的接口：保持不动，让旧代码照常用
    static SqlKind classify(const std::string& sql);

    // 新增：更丰富的分析结果，供你后面渐进式接入
    static SqlAnalysis analyze(const std::string& sql);

private:
    static std::string extract_first_word(const std::string& sql, std::size_t& pos);
    static void parse_hint(const std::string& sql, SqlAnalysis& out);
    static void parse_tx_control(const std::string& first_word, SqlAnalysis& out);
    static void parse_table_name(const std::string& sql,
                                 const std::string& first_word,
                                 std::size_t pos_after_first_word,
                                 SqlAnalysis& out);
};