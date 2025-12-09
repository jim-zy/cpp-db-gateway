#!/usr/bin/env python3
import socket
import sys
import time

GATEWAY_HOST = "127.0.0.1"
GATEWAY_PORT = 9000

# 每个 case: (名字, SQL 字符串)
TEST_CASES = [
    # 1) 最基础：读 + 表名
    ("simple_select",
     "SELECT * FROM users;\n"),

    # 2) 写操作
    ("simple_insert",
     "INSERT INTO users(id, name) VALUES (1, 'Alice');\n"),

    # 3) 注释 + SELECT
    ("comment_select",
     "-- get all users\nSELECT * FROM users;\n"),

    # 4) hint: 强制主库
    ("hint_primary_select",
     "/*+ TARGET=PRIMARY */ SELECT * FROM orders WHERE id = 42;\n"),

    # 5) hint: 强制从库（读）
    ("hint_replica_select",
     "/*+ TARGET=REPLICA */ SELECT * FROM orders WHERE status = 'PENDING';\n"),

    # 6) hint 但语句是写：应该被忽略
    ("hint_replica_but_write",
     "/*+ TARGET=REPLICA */ INSERT INTO logs(message) VALUES ('test');\n"),

    # 7) 多语句：读 + 写，整体应视为写
    ("multi_stmt_read_then_write",
     "SELECT * FROM users WHERE id = 1; "
     "INSERT INTO audit_log(message) VALUES ('view user 1');\n"),

    # 8) WITH + SELECT（只读）
    ("with_select",
     "WITH recent_orders AS ("
     "  SELECT * FROM orders WHERE created_at > NOW() - interval '1 day'"
     ") "
     "SELECT * FROM recent_orders;\n"),

    # 9) WITH 里包含 UPDATE（整体写）
    ("with_update",
     "WITH updated AS ("
     "  UPDATE accounts SET balance = balance - 100 WHERE id = 1 "
     "  RETURNING *"
     ") "
     "SELECT * FROM updated;\n"),

    # 10) 事务控制：BEGIN
    ("tx_begin",
     "BEGIN;\n"),

    # 11) 事务控制：COMMIT
    ("tx_commit",
     "COMMIT;\n"),

    # 12) 奇怪语句：如果 router 不认识，应回退 primary
    ("unknown_do_block",
     "DO $$ BEGIN RAISE NOTICE 'hello'; END $$;\n"),
]


def send_sql(sql: str, timeout: float = 5.0) -> str:
    """
    建立一次 TCP 连接，发送一条 SQL，读取响应并返回文本。
    你的 gateway 当前是一请求一连接模式，这样比较安全。
    """
    data = b""
    try:
        with socket.create_connection((GATEWAY_HOST, GATEWAY_PORT), timeout=timeout) as sock:
            # 发送 SQL
            sock.sendall(sql.encode("utf-8"))
            # 告诉对端我写完了
            try:
                sock.shutdown(socket.SHUT_WR)
            except OSError:
                # 有的实现可能不需要 shutdown
                pass

            # 读取响应直到对方关闭连接
            while True:
                chunk = sock.recv(4096)
                if not chunk:
                    break
                data += chunk
    except Exception as e:
        return f"[CLIENT ERROR] {e}"

    try:
        return data.decode("utf-8", errors="replace")
    except Exception:
        # 极端情况
        return repr(data)


def main():
    print(f"Connecting to gateway at {GATEWAY_HOST}:{GATEWAY_PORT}\n")

    for name, sql in TEST_CASES:
        print("=" * 60)
        print(f"Case: {name}")
        print("SQL:")
        print(sql.strip(), "\n")

        resp = send_sql(sql)
        print("Response from gateway:")
        print(resp if resp.strip() else "(empty)")
        print()

        # 给网关一点时间 flush 日志（可选）
        time.sleep(0.2)

    print("=" * 60)
    print("Done. Check gateway logs to see routing decisions / backend choices.")


if __name__ == "__main__":
    # 允许从命令行传 host / port 覆盖默认值
    if len(sys.argv) >= 2:
        GATEWAY_HOST = sys.argv[1]
    if len(sys.argv) >= 3:
        GATEWAY_PORT = int(sys.argv[2])
    main()