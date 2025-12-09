# ==== Build stage ====
FROM debian:bookworm AS build

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        g++ cmake make libpq-dev && \
    rm -rf /var/lib/apt/lists/*

WORKDIR /app

# 把当前项目拷进镜像
COPY . .

# 生成 build 目录并编译
RUN rm -rf build && mkdir -p build && cd build && \
    cmake .. && \
    make -j

# ==== Runtime stage ====
FROM debian:bookworm-slim

RUN apt-get update && \
    apt-get install -y --no-install-recommends \
        libpq5 netcat-openbsd && \
    rm -rf /var/lib/apt/lists/*

WORKDIR /app

# 从编译阶段拷贝可执行文件
COPY --from=build /app/build/db_test /usr/local/bin/db_gateway

EXPOSE 9000

ENTRYPOINT ["/usr/local/bin/db_gateway"]