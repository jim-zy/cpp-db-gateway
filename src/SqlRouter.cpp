#include "SqlRouter.h"

#include <cctype>
#include <algorithm>

// 提取 SQL 语句的第一个单词，更新 pos 到下一个位置
std::string SqlRouter::extract_first_word(const std::string& sql, std::size_t& pos) {
    const std::size_t n = sql.size();
    // 跳过前导空白
    while (pos < n && std::isspace(static_cast<unsigned char>(sql[pos]))) {
        ++pos;
    }
    // 跳过前导注释（只处理 /* ... */ 这种简单情况）
    if (pos + 1 < n && sql[pos] == '/' && sql[pos + 1] == '*') {
        // 找到 "*/"
        std::size_t end = sql.find("*/", pos + 2);
        if (end != std::string::npos) {
            pos = end + 2;
            // 再次跳过空白
            while (pos < n && std::isspace(static_cast<unsigned char>(sql[pos]))) {
                ++pos;
            }
        }
    }

    std::string word;
    while (pos < n && std::isalpha(static_cast<unsigned char>(sql[pos]))) {
        char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(sql[pos])));
        word.push_back(ch);
        ++pos;
    }
    return word;
}

// 解析事务控制语句
void SqlRouter::parse_hint(const std::string& sql, SqlAnalysis& out) {
    std::size_t pos = 0;
    const std::size_t n = sql.size();

    // 找第一个 /*+ ... */ 样式的 hint
    while (pos < n && std::isspace(static_cast<unsigned char>(sql[pos]))) {
        ++pos;
    }
    if (!(pos + 2 < n && sql[pos] == '/' && sql[pos + 1] == '*')) {
        return;
    }

    std::size_t end = sql.find("*/", pos + 2);
    if (end == std::string::npos) {
        return; // 不完整的注释，不处理
    }

    std::string hint_body = sql.substr(pos + 2, end - (pos + 2));
    // 全部转大写，方便匹配
    std::transform(hint_body.begin(), hint_body.end(), hint_body.begin(),
                   [](unsigned char c){ return static_cast<char>(std::toupper(c)); });

    if (hint_body.find("TARGET=PRIMARY") != std::string::npos) {
        out.force_primary = true;
        out.force_replica = false;
    } else if (hint_body.find("TARGET=REPLICA") != std::string::npos ||
               hint_body.find("TARGET=READONLY") != std::string::npos) {
        out.force_replica = true;
        out.force_primary = false;
    }
}

// 解析事务控制语句
void SqlRouter::parse_tx_control(const std::string& first_word, SqlAnalysis& out) {
    if (first_word == "BEGIN" ||
        first_word == "START") {
        out.tx_control = TxControlKind::Begin;
        return;
    }
    if (first_word == "COMMIT") {
        out.tx_control = TxControlKind::Commit;
        return;
    }
    if (first_word == "ROLLBACK") {
        out.tx_control = TxControlKind::Rollback;
        return;
    }
    if (first_word == "SET") {
        // SET TRANSACTION ... 也可以视作事务相关，不过这里只做简单标记
        out.tx_control = TxControlKind::Other;
        return;
    }
    out.tx_control = TxControlKind::None;
}

// 解析首个表名（简单处理）
void SqlRouter::parse_table_name(const std::string& sql,
                                 const std::string& first_word,
                                 std::size_t pos_after_first_word,
                                 SqlAnalysis& out) {
    const std::size_t n = sql.size();
    auto skip_spaces = [&](std::size_t& p) {
        while (p < n && std::isspace(static_cast<unsigned char>(sql[p]))) {
            ++p;
        }
    };

    std::size_t p = pos_after_first_word;

    auto read_identifier = [&](std::size_t& p) -> std::string {
        skip_spaces(p);
        std::string id;
        // 简单处理：连续的 字母/数字/下划线
        while (p < n &&
               (std::isalnum(static_cast<unsigned char>(sql[p])) || sql[p] == '_' || sql[p] == '.')) {
            id.push_back(sql[p]);
            ++p;
        }
        return id;
    };

    if (first_word == "SELECT" || first_word == "WITH") {
        // 找 FROM
        std::string upper_sql = sql;
        std::transform(upper_sql.begin(), upper_sql.end(), upper_sql.begin(),
                       [](unsigned char c){ return static_cast<char>(std::toupper(c)); });

        std::size_t from_pos = upper_sql.find(" FROM ", pos_after_first_word);
        if (from_pos == std::string::npos) {
            return;
        }
        std::size_t table_pos = from_pos + 6; // 跳过 " FROM "
        out.table = read_identifier(table_pos);
        return;
    }

    if (first_word == "INSERT") {
        // 期望 "INSERT INTO table ..."
        std::string upper_sql = sql;
        std::transform(upper_sql.begin(), upper_sql.end(), upper_sql.begin(),
                       [](unsigned char c){ return static_cast<char>(std::toupper(c)); });
        std::size_t into_pos = upper_sql.find("INTO", pos_after_first_word);
        if (into_pos == std::string::npos) return;
        std::size_t table_pos = into_pos + 4;
        out.table = read_identifier(table_pos);
        return;
    }

    if (first_word == "UPDATE") {
        // UPDATE table SET ...
        std::size_t table_pos = pos_after_first_word;
        out.table = read_identifier(table_pos);
        return;
    }

    if (first_word == "DELETE") {
        // DELETE FROM table ...
        std::string upper_sql = sql;
        std::transform(upper_sql.begin(), upper_sql.end(), upper_sql.begin(),
                       [](unsigned char c){ return static_cast<char>(std::toupper(c)); });
        std::size_t from_pos = upper_sql.find("FROM", pos_after_first_word);
        if (from_pos == std::string::npos) return;
        std::size_t table_pos = from_pos + 4;
        out.table = read_identifier(table_pos);
        return;
    }

    // 其他语句先不解析
}

// 在整条 SQL 中做一次保守的写语句扫描：
// 只要在非注释/非字符串区域出现 INSERT/UPDATE/DELETE/... 就认为包含写操作。
static bool contains_write_keyword_anywhere(const std::string& sql) {
    // 要匹配的写关键字（全部大写）
    static const char* WRITE_KEYWORDS[] = {
        "INSERT", "UPDATE", "DELETE", "REPLACE",
        "MERGE", "CREATE", "ALTER", "DROP",
        "TRUNCATE", "GRANT", "REVOKE"
    };
    const std::size_t n = sql.size();

    bool in_single_quote = false;
    bool in_line_comment = false;
    bool in_block_comment = false;

    for (std::size_t i = 0; i < n; ++i) {
        unsigned char ch = static_cast<unsigned char>(sql[i]);

        // 行注释结束
        if (in_line_comment) {
            if (ch == '\n' || ch == '\r') {
                in_line_comment = false;
            }
            continue;
        }

        // 块注释结束
        if (in_block_comment) {
            if (ch == '*' && i + 1 < n && sql[i + 1] == '/') {
                in_block_comment = false;
                ++i; // 跳过 '/'
            }
            continue;
        }

        // 字符串内部
        if (in_single_quote) {
            if (ch == '\'') {
                // 处理 SQL 里的 '' 转义
                if (i + 1 < n && sql[i + 1] == '\'') {
                    ++i; // 跳过第二个 '
                } else {
                    in_single_quote = false;
                }
            }
            continue;
        }

        // 此时不在注释/字符串中，先看是否进入注释/字符串

        // 行注释 -- ...
        if (ch == '-' && i + 1 < n && sql[i + 1] == '-') {
            in_line_comment = true;
            ++i;
            continue;
        }

        // 块注释 /* ... */
        if (ch == '/' && i + 1 < n && sql[i + 1] == '*') {
            in_block_comment = true;
            ++i;
            continue;
        }

        // 单引号字符串
        if (ch == '\'') {
            in_single_quote = true;
            continue;
        }

        // 在普通代码区域里，尝试匹配写关键字
        if (std::isalpha(ch)) {
            // 拿出从 i 开始的一个“单词”并转大写
            std::size_t start = i;
            std::string word;
            while (i < n &&
                   (std::isalpha(static_cast<unsigned char>(sql[i])) || sql[i] == '_')) {
                char up = static_cast<char>(std::toupper(static_cast<unsigned char>(sql[i])));
                word.push_back(up);
                ++i;
            }
            // i 此时已经指向单词后面的第一个非字母/下划线字符
            // 回退一位，因为 for 循环还会 ++i
            if (i > 0) {
                --i;
            }

            for (const char* kw : WRITE_KEYWORDS) {
                if (word == kw) {
                    return true;
                }
            }
        }
    }

    return false;
}

SqlKind SqlRouter::classify(const std::string& sql) {
    // 使用 extract_first_word，确保会跳过前导注释和 hint
    std::size_t pos = 0;
    std::string word = extract_first_word(sql, pos);
    if (word.empty()) {
        return SqlKind::Unknown;
    }

    // ---- 基于首个关键字的初步分类 ----
    auto is_read_keyword = [](const std::string& w) {
        return w == "SELECT"   ||
               w == "SHOW"     ||
               w == "DESCRIBE" ||
               w == "DESC"     ||
               w == "EXPLAIN"  ||
               w == "WITH";      // WITH 通常是查询入口，后面还会再做全局扫描
    };

    auto is_write_keyword = [](const std::string& w) {
        return w == "INSERT"   ||
               w == "UPDATE"   ||
               w == "DELETE"   ||
               w == "REPLACE"  ||
               w == "MERGE"    ||
               w == "CREATE"   ||
               w == "ALTER"    ||
               w == "DROP"     ||
               w == "TRUNCATE" ||
               w == "GRANT"    ||
               w == "REVOKE";
    };

    // 首关键字就是写操作 / DDL：直接认为是写
    if (is_write_keyword(word)) {
        return SqlKind::Write;
    }

    // ---- 全局扫描：只要出现写关键字，就一律视为写 ----
    // 这一步会覆盖 “SELECT + INSERT ...” 多语句、
    // 以及 WITH 子句中包含 UPDATE/INSERT/DELETE 的情况。
    if (contains_write_keyword_anywhere(sql)) {
        return SqlKind::Write;
    }

    // ---- 没有任何写关键字，再根据首关键字判断读 / Unknown ----
    if (is_read_keyword(word)) {
        return SqlKind::Read;
    }

    // 其他关键字归为 Unknown，后续路由层会保守地走 Primary
    return SqlKind::Unknown;
}

// 更丰富的 SQL 分析
SqlAnalysis SqlRouter::analyze(const std::string& sql) {
    SqlAnalysis result;
    result.kind = SqlKind::Unknown;
    result.tx_control = TxControlKind::None;
    result.force_primary = false;
    result.force_replica = false;

    // 1. 先解析 hint
    parse_hint(sql, result);

    // 2. 提取第一个单词（会跳过前导注释）
    std::size_t pos = 0;
    std::string first_word = extract_first_word(sql, pos);
    if (first_word.empty()) {
        return result;
    }

    // 3. 用原来的逻辑做读/写分类
    //    （你可以直接调用 classify，也可以 inline 一份现有逻辑）
    SqlKind base_kind = SqlRouter::classify(sql);
    result.kind = base_kind;

    // 4. 标记事务控制类型
    parse_tx_control(first_word, result);

    // 5. 尝试解析表名
    parse_table_name(sql, first_word, pos, result);

    return result;
}