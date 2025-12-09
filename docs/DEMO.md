This doc describes a few small, self-contained demos that showcase the main features of the C++ Distributed Database Gateway:

1. SQL-aware routing & read/write splitting  
2. Thread pool & backpressure  
3. Failover & health checking  
4. (Optional) Metrics snapshot

All demos are designed to run locally on `localhost` using two PostgreSQL instances (primary + replica).

---

## 0. Prerequisites

- Two PostgreSQL instances (can both run on localhost with different ports):
  - `pg-primary` – e.g. `localhost:5432`
  - `pg-replica` – e.g. `localhost:5433`
- Built gateway binary (from `build/`):
  - e.g. `./db_gateway` or `./db_test`

### Example environment variables

```bash
export GATEWAY_WORKER_THREADS=8
export GATEWAY_MAX_QUEUE_SIZE=128

export PG_PRIMARY_DSN="host=localhost port=5432 dbname=test user=... password=..."
export PG_REPLICA_DSN="host=localhost port=5433 dbname=test user=... password=..."
```

Start the gateway:

```bash
./db_gateway
```

Expected startup logs:

```text
Backend pg-primary is up: localhost:5432
Backend pg-replica is up: localhost:5433
HealthChecker started.
ThreadPool with 8 workers and 128 max queue size created.
Gateway listening on port 9000...
```

---

## 1. Demo – SQL-Aware Routing & Read/Write Splitting

### Goal

- Show that the gateway:
  - Sends **pure reads** to the replica.
  - Sends **any writes / DDL / mixed batches** to the primary.
  - Respects hints:
    - `/*+ TARGET=PRIMARY */`
    - `/*+ TARGET=REPLICA */` (for read queries only).

### How to run

I keep a small Python script under `scripts/sql_router_tests.py` which:

- Opens a TCP connection to the gateway (`localhost:9000`).
- Sends a set of SQL examples one by one:
  - Simple `SELECT`
  - `INSERT`
  - Comment-only line
  - Hints with `TARGET=PRIMARY` / `TARGET=REPLICA`
  - Multi-statement: `SELECT ...; INSERT ...;`
  - `WITH` clause that is read-only
  - `WITH` clause that contains `UPDATE`
  - `BEGIN / COMMIT`
  - `DO $$ ... $$` block

Run:

```bash
python3 scripts/sql_router_tests.py
```

### What to look at

On the gateway side, I should see logs like:

```text
[ThreadPool] Prefer REPLICA backend for read SQL: SELECT * FROM users;
[ThreadPool] Final routing backend=pg-replica role=REPLICA sql=SELECT * FROM users;

[ThreadPool] Prefer PRIMARY backend for non-read SQL: INSERT INTO users(id, name) VALUES (1, 'Alice');
[ThreadPool] Final routing backend=pg-primary role=PRIMARY sql=INSERT INTO users(id, name) VALUES (1, 'Alice');

[ThreadPool] Forcing PRIMARY backend for SQL: /*+ TARGET=PRIMARY */ SELECT * FROM orders WHERE id = 42;
[ThreadPool] Final routing backend=pg-primary role=PRIMARY sql=/*+ TARGET=PRIMARY */ SELECT * FROM orders WHERE id = 42;

[ThreadPool] Ignoring force REPLICA for non-read SQL: /*+ TARGET=REPLICA */ INSERT INTO logs(message) VALUES ('test');
[ThreadPool] Final routing backend=pg-primary role=PRIMARY sql=/*+ TARGET=REPLICA */ INSERT INTO logs(message) VALUES ('test');
```

For multi-statement / WITH cases:

```text
# Multi-statement: SELECT + INSERT
[ThreadPool] Prefer REPLICA backend for read SQL: SELECT ...; INSERT ...;
[ThreadPool] Final routing backend=pg-primary role=PRIMARY sql=SELECT ...; INSERT ...;

# WITH + UPDATE should be treated as write (= primary)
[ThreadPool] Prefer REPLICA backend for read SQL: WITH updated AS (UPDATE accounts ...) SELECT * FROM updated;
[ThreadPool] Final routing backend=pg-primary role=PRIMARY sql=WITH updated AS (UPDATE accounts ...) SELECT * FROM updated;
```

If the logs match the expectations, it proves:

- The `SqlRouter` is classifying SQL correctly (including hints and complex cases).
- The ThreadPool is routing to the correct backend based on `SqlKind` + hints.


---

## 2. Demo – Thread Pool & Backpressure

### Goal

- Demonstrate:
  - Fixed-size worker pool.
  - Bounded task queue.
  - Backpressure behavior when the system is under heavy load.

### Setup

Use a small thread pool and a tiny queue to make the effect obvious:

```bash
export GATEWAY_WORKER_THREADS=4
export GATEWAY_MAX_QUEUE_SIZE=5
./db_gateway
```

### Load generator

From another terminal, send many slow queries (e.g. `pg_sleep`):

```bash
for i in $(seq 1 50); do
  echo "SELECT pg_sleep(2);" | nc localhost 9000 &
done
```

### Expected behavior

- First few requests are accepted and queued / processed.
- Once the queue is full, the gateway starts rejecting tasks and logs:

```text
[ThreadPool] Task queue full, rejected new request.
[ThreadPool] Task queue full, rejected new request.
...
[Worker 0x...] Backend pg-primary before=:0 after=1 sql=SELECT pg_sleep(2);
```

This demonstrates:

- The system does **not** spawn unbounded threads.
- Under load, it will eventually **push back** by rejecting new tasks instead of collapsing.


---

## 3. Demo – Failover & Health Checking

### Goal

- Show that:
  - The gateway tracks backend health.
  - When a backend is down, it is marked `DOWN` and avoided by the router.
  - When it recovers, it is marked `UP` and re-added to the candidates.

### Steps

1. Make sure both primary and replica PostgreSQL instances are running.
2. Start the gateway (with HealthChecker enabled).
3. Send a few normal queries to see both backends in use.

Then:

4. **Stop the primary** PostgreSQL instance (e.g. stop service or kill the process).
5. Watch the gateway logs:

```text
[Health] Backend pg-primary marked DOWN
```

6. Continue sending queries:
   - For read queries, the router should naturally use `pg-replica`.
   - For write / transaction queries:
     - Behavior depends on how strict I configured it:
       - MVP version: may fall back to any `UP` backend (including replica).
       - Production-style: should refuse or queue writes until a primary is available.

7. Restart the primary PostgreSQL instance.
8. Observe recovery logs:

```text
Backend pg-primary is up: localhost:5432
[Health] Backend pg-primary recovered and marked UP
```

Now routing should again consider `pg-primary` for write traffic.


---

## 4. Metrics Snapshot Demo

If `GatewayMetrics` / `BackendMetrics` + `MetricsExporter` are wired up:

1. Enable a periodic snapshot (e.g. every N seconds) inside the HealthChecker or a separate background thread.
2. Under load (e.g. use Demo 2’s `pg_sleep` loop), watch the metrics logs:

```text
[Metrics] Gateway snapshot:
  total_queries = ...
  total_errors  = ...
  rejected_tasks = ...
  active_connections_primary = ...
  active_connections_replica = ...
```

