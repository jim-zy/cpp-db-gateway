A lightweight C++ gateway that sits in front of PostgreSQL. It accepts TCP client connections, routes SQL to primary / replica backends, and adds connection pooling, thread pooling, and basic failover/health-check logic. The project is inspired by real-world distributed databases and proxies (e.g. TiDB / TiProxy), but implemented as a minimal demo that runs on a single laptop or as a tiny docker-compose stack.

---

## Overview

The gateway sits between clients and one or more PostgreSQL backends:

- Accepts **TCP connections** from clients on a single gateway port.
- Parses incoming **SQL strings** and classifies them as read / write / transaction control.
- Routes each request to the appropriate backend (primary or replica).
- Uses a **thread pool** and per-backend **connection pools** to handle concurrency.
- Tracks backend health and performs simple **failover**.

The goal is to simulate a small distributed database gateway and demonstrate:

- SQL-aware routing (read/write splitting, hints).
- Multi-threaded scheduling with backpressure.
- Basic failover and health-check logic.
- Hooks for simple in-process metrics.

---

## Architecture

- **TCP Server**
  - Listens on a configurable port (e.g. `9000`).
  - Accepts client connections and reads one SQL statement per connection.
  - Hands each request `(client_fd, raw_sql)` to the `ThreadPool`.

- **ThreadPool**
  - Fixed number of worker threads (`GATEWAY_WORKER_THREADS`).
  - Bounded task queue (`GATEWAY_MAX_QUEUE_SIZE`) for backpressure.
  - Each worker:
    - Uses `SqlRouter` to classify SQL (read/write/transaction).
    - Picks a backend (primary or replica) using a **least-connections** policy, ignoring `DOWN` backends.
    - Uses the backend's `ConnectionPool` to execute the SQL and send the result back to the client.

- **Backend**
  - Represents a PostgreSQL node (primary or replica).
  - Holds:
    - Host / port / DB credentials.
    - Role: `PRIMARY` or `REPLICA`.
    - Health state: `UP` / `DOWN`.
    - A `ConnectionPool` and an active-connection counter.

- **ConnectionPool**
  - One pool per backend.
  - Manages a set of PostgreSQL connections (min/max size).
  - Provides `acquire()` / `release()` via an RAII guard.
  - Performs simple reconnection on error.

- **SqlRouter**
  - Lightweight SQL classifier:
    - Skips leading hints / comments.
    - Classifies as **Read / Write / Unknown**.
    - Supports hints:
      - `/*+ TARGET=PRIMARY */`
      - `/*+ TARGET=REPLICA */` (for read queries).
    - Scans the *entire* SQL (skipping comments/strings) and:
      - If any mutating keyword appears (`INSERT`, `UPDATE`, `DELETE`, DDL…), the whole batch is treated as **Write** and forced to primary.

- **HealthChecker**
  - Periodically probes each backend (e.g. `SELECT 1`).
  - Marks backend as `DOWN` on repeated failures and `UP` again on success.
  - The load balancer avoids `DOWN` backends automatically.

---

## Key Features

- **Distributed gateway abstraction**
  - Multiple backends (primary + replica) behind a single TCP endpoint.
  - Backend roles and health are integrated into routing decisions.

- **SQL-aware routing**
  - Pure reads → prefer replica.
  - Any write / DDL anywhere in the batch → primary.
  - Safe handling of hints:
    - `/*+ TARGET=PRIMARY */` → force primary.
    - `/*+ TARGET=REPLICA */` → prefer replica, but only for read queries.

- **Multi-threaded query scheduling**
  - Fixed-size worker pool.
  - Bounded queue with backpressure (`Task queue full` log when overloaded).

- **Per-backend connection pooling**
  - Min/max connections per backend.
  - Reuse connections for better performance under concurrency.
  - Simple reconnection on failure.

- **Failover & health checks**
  - Backends marked `DOWN` on failing health checks.
  - Routing avoids `DOWN` nodes; recovered nodes are added back.

- **Metrics hooks**
  - Simple counters for:
    - Total queries, errors, rejected tasks, etc.
  - A `MetricsExporter` can periodically log snapshots.

---

## Quick Start

You can run the gateway either directly on `localhost` with two PostgreSQL instances, or as a tiny docker-compose stack.

- `pg-primary` (e.g. `localhost:5432` or container `db-primary:5432`)
- `pg-replica` (e.g. `localhost:5433` or container `db-replica:5432`)

### 1. Build (both local and Docker)

```bash
mkdir build && cd build
cmake ..
make -j
```

> When building inside Docker, the Dockerfile already runs these commands in the image.

### 2. Option A: run directly on localhost

Start two PostgreSQL instances on the host (for example on ports `5432` and `5433`), then set environment variables:

```bash
export GATEWAY_WORKER_THREADS=8
export GATEWAY_MAX_QUEUE_SIZE=128

export PG_PRIMARY_HOST=localhost
export PG_PRIMARY_PORT=5432
export PG_PRIMARY_DB=test
export PG_PRIMARY_USER=...
export PG_PRIMARY_PASS=...

export PG_REPLICA_HOST=localhost
export PG_REPLICA_PORT=5433
export PG_REPLICA_DB=test
export PG_REPLICA_USER=...
export PG_REPLICA_PASS=...
```

Start the gateway binary:

```bash
./db_gateway      # or ./db_test, depending on your target name
```

You should see logs similar to:

```text
Backend pg-primary is up: localhost:5432
Backend pg-replica is up: localhost:5433
HealthChecker started.
ThreadPool with 8 workers and 128 max queue size created.
Gateway listening on port 9000...
```

Send a simple query from another terminal:

```bash
echo "SELECT 1;" | nc localhost 9000
```

### 3. Option B: run with docker-compose

The repository also includes a `Dockerfile` and `docker-compose.yml` that spin up:

- `db-primary` (PostgreSQL primary)
- `db-replica` (PostgreSQL replica placeholder)
- `db-gateway` (this C++ gateway)

From the project root:

```bash
docker compose up --build
```

Once all services are up, test the gateway from the host:

```bash
echo "SELECT 1;" | nc localhost 9000
```

You should see the gateway logs showing SQL routing to `pg-primary` / `pg-replica` based on the query type.

For more advanced scenarios (read/write splitting, backpressure, failover), you can use small scripts or manual testing to send different SQL statements and observe the routing and logs.