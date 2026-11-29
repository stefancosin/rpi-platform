#!/usr/bin/env bash
# Cross-compiles rpi-platform for the RPi (aarch64) on this desktop, installs
# it into the system locations and restarts the service. The binary is
# uploaded to a temp name and mv'd into place, since overwriting a running
# executable in-place fails with ETXTBSY.
#
# Installed locations (the TLS certificate/key and the database are NOT
# touched here, they are deployment-specific data):
#   /usr/bin/rpi-platform                     binary
#   /usr/share/rpi-platform/web               web pages
#   /etc/systemd/system/rpi-platform.service  service unit
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${PROJECT_DIR}/build-aarch64"
# Target device. Override these in scripts/deploy.env (gitignored) or the
# environment, e.g.:
#   RPI_HOST=pi@raspberrypi.local
#   RPI_USER=pi        <- the user the service runs as
if [[ -f "${PROJECT_DIR}/scripts/deploy.env" ]]; then
    source "${PROJECT_DIR}/scripts/deploy.env"
fi
RPI_HOST="${RPI_HOST:-pi@raspberrypi.local}"
RPI_USER="${RPI_USER:-pi}"
REMOTE_TMP="/tmp/rpi-platform-deploy"

echo "==> Configuring (aarch64 cross toolchain)"
cmake -S "${PROJECT_DIR}" -B "${BUILD_DIR}" \
    -DCMAKE_TOOLCHAIN_FILE="${PROJECT_DIR}/cmake/toolchain-aarch64.cmake"

echo "==> Building"
cmake --build "${BUILD_DIR}" -j"$(nproc)"

echo "==> Uploading binary, web pages and service unit"
ssh "${RPI_HOST}" "rm -rf '${REMOTE_TMP}' && mkdir -p '${REMOTE_TMP}'"
scp "${BUILD_DIR}/rpi-platform" "${RPI_HOST}:${REMOTE_TMP}/rpi-platform"
scp -r "${PROJECT_DIR}/web" "${RPI_HOST}:${REMOTE_TMP}/web"
scp "${PROJECT_DIR}/systemd/rpi-platform.service" "${RPI_HOST}:${REMOTE_TMP}/rpi-platform.service"

echo "==> Installing + restarting service on ${RPI_HOST}"
ssh "${RPI_HOST}" "
    set -e
    sudo install -m 755 '${REMOTE_TMP}/rpi-platform' /usr/bin/rpi-platform.new
    sudo mv /usr/bin/rpi-platform.new /usr/bin/rpi-platform
    sudo rm -rf /usr/share/rpi-platform/web
    sudo install -d -m 755 /usr/share/rpi-platform
    sudo cp -r '${REMOTE_TMP}/web' /usr/share/rpi-platform/web
    sed 's/^User=.*/User=${RPI_USER}/; s/^Group=.*/Group=${RPI_USER}/' \
        '${REMOTE_TMP}/rpi-platform.service' \
        | sudo tee /etc/systemd/system/rpi-platform.service > /dev/null
    sudo systemctl daemon-reload
    sudo systemctl enable rpi-platform.service
    sudo systemctl restart rpi-platform.service
    rm -rf '${REMOTE_TMP}'
    sleep 1
    sudo systemctl status rpi-platform.service --no-pager -l
"

echo "==> Done"
