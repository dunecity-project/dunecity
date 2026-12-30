# syntax=docker/dockerfile:1.7
# Self-contained headless Dune Bench container (works on Linux, macOS, and Windows via Docker Desktop).
# Build from source:
#   docker build -f tools/dune-bench/Dockerfile -t dune-bench .
# Run (8-game Lite tier with any API key or Ollama):
#   docker run --rm -it -e OPENAI_API_KEY -v "$PWD/results:/results" \
#     dune-bench --tier lite --engine openai --model gpt-5 --results /results/run1

FROM ubuntu:24.04 AS runtime-base

ENV DEBIAN_FRONTEND=noninteractive \
    PYTHONDONTWRITEBYTECODE=1 \
    SDL_VIDEODRIVER=dummy \
    SDL_AUDIODRIVER=dummy \
    SDL_RENDER_DRIVER=software

RUN apt-get update && apt-get install -y --no-install-recommends \
      python3 ca-certificates \
      libsdl2-2.0-0 libsdl2-mixer-2.0-0 libsdl2-ttf-2.0-0 \
      libcurl4t64 libssl3t64 zlib1g libminiupnpc17 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /opt/dune-bench
ENV XDG_CACHE_HOME=/cache
VOLUME ["/results", "/cache"]
ENTRYPOINT ["python3", "/opt/dune-bench/tools/dune-bench/run.py", "--runtime", "/opt/dune-bench/runtime"]
CMD ["--help"]

# Fast CI target: uses the verified native linux-x64 / linux-arm64 tarballs from dist/.
FROM runtime-base AS runtime-prebuilt
ARG TARGETARCH
COPY tools/dune-bench /opt/dune-bench/tools/dune-bench
COPY scenarios/harness /opt/dune-bench/scenarios/harness
COPY benchmarks/dune-bench /opt/dune-bench/benchmarks/dune-bench
COPY data/maps /opt/dune-bench/data/maps
COPY dist /tmp/dist
RUN set -eux; \
    case "${TARGETARCH}" in \
      amd64) ptag=linux-x64 ;; \
      arm64) ptag=linux-arm64 ;; \
      *) echo "Unsupported TARGETARCH: ${TARGETARCH}" >&2; exit 1 ;; \
    esac; \
    python3 /opt/dune-bench/tools/dune-bench/prepare.py \
      --runtime-dir /opt/dune-bench/runtime \
      --unpack-runtime "/tmp/dist/dune-bench-runtime-${ptag}.tar.gz" \
      > /opt/dune-bench/runtime-unpacked.json; \
    rm -rf /tmp/dist; \
    mkdir -p /results /cache

# Standalone source build (default target when running `docker build -f tools/dune-bench/Dockerfile .`).
FROM ubuntu:24.04 AS builder

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      git python3 cmake ninja-build ccache g++ pkg-config \
      curl ca-certificates xz-utils patchelf \
      libsdl2-dev libsdl2-mixer-dev libsdl2-ttf-dev \
      libcurl4-openssl-dev libssl-dev zlib1g-dev libminiupnpc-dev \
    && rm -rf /var/lib/apt/lists/*

ARG NODE_VERSION=22.23.5
RUN set -eux; \
    arch="$(dpkg --print-architecture)"; \
    case "$arch" in \
      arm64) node_arch=arm64; node_sha=2babb9eb5264860d540849f4b064a6fbdebcdc323657d9d382ce23d313fd5e09 ;; \
      amd64) node_arch=x64;   node_sha=cdeb8670a0c81f51b4dc4ac61919f9b1ad917b304bf8221eb939570663d240f8 ;; \
      *) echo "Unsupported arch: $arch" >&2; exit 1 ;; \
    esac; \
    curl --fail --location --proto '=https' --tlsv1.2 \
      "https://nodejs.org/dist/v${NODE_VERSION}/node-v${NODE_VERSION}-linux-${node_arch}.tar.xz" \
      -o /tmp/node.tar.xz; \
    echo "${node_sha}  /tmp/node.tar.xz" | sha256sum --check -; \
    tar -xJf /tmp/node.tar.xz -C /usr/local --strip-components=1; \
    rm -f /tmp/node.tar.xz

WORKDIR /src
COPY . /src

ARG BUILD_JOBS=4
RUN python3 tools/dune-bench/prepare.py \
      --root /src \
      --build-dir /tmp/dune-bench-build \
      --runtime-dir /tmp/dune-bench-runtime \
      --jobs "${BUILD_JOBS}" \
      > /tmp/prepared.json \
    && python3 tools/dune-bench/prepare.py \
      --runtime-dir /tmp/dune-bench-runtime \
      --package-runtime /tmp/dune-bench-runtime.tar.gz \
      > /tmp/packaged.json

FROM runtime-base AS runtime
COPY --from=builder /src/tools/dune-bench /opt/dune-bench/tools/dune-bench
COPY --from=builder /src/scenarios/harness /opt/dune-bench/scenarios/harness
COPY --from=builder /src/benchmarks/dune-bench /opt/dune-bench/benchmarks/dune-bench
COPY --from=builder /src/data/maps /opt/dune-bench/data/maps
COPY --from=builder /tmp/dune-bench-runtime.tar.gz /tmp/dune-bench-runtime.tar.gz
RUN python3 /opt/dune-bench/tools/dune-bench/prepare.py \
      --runtime-dir /opt/dune-bench/runtime \
      --unpack-runtime /tmp/dune-bench-runtime.tar.gz \
      > /opt/dune-bench/runtime-unpacked.json \
    && rm -f /tmp/dune-bench-runtime.tar.gz \
    && mkdir -p /results /cache
