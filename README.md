# rpi-platform

C++ MQTT/HTTPS server that runs on a Raspberry Pi and acts as the bridge between an ESP32-based smart incubator and a web dashboard: it subscribes to the ESP32's sensor/actuator MQTT topics, persists everything in SQLite, and serves a control panel for monitoring and manual overrides.

Part of a larger system - see [`incubator-node`](https://github.com/stefancosin/incubator-node) for the ESP32 firmware this talks to.

## Architecture

```
ESP32 (incubator-node)  <--MQTT-->  Mosquitto broker  <--MQTT-->  rpi-platform  <--HTTPS-->  Browser
                                                                        |
                                                                     SQLite
```

- **MqttClient** - subscribes to `incubator/sensors/+` and `incubator/peripherals/+/state`, writes every message to the database. Also publishes commands to `incubator/peripherals/<name>/set` on behalf of the HTTP layer.
- **Database** - SQLite (via SQLiteCpp), WAL mode so the MQTT thread and the HTTP thread pool don't block each other. Two tables: `sensors` (append-only log of readings) and `peripherals` (latest state per name, upserted).
- **HttpServer** - HTTPS (via cpp-httplib + OpenSSL), serves the dashboard pages and a small JSON API the pages poll.

### MQTT topic scheme

| Topic | Direction | Payload | Meaning |
|---|---|---|---|
| `incubator/sensors/<name>` | ESP32 → RPi | plain number | A sensor reading (`temperature`, `humidity`) |
| `incubator/peripherals/<name>/state` | ESP32 → RPi | string | Current state of a peripheral, reported by the ESP32 |
| `incubator/peripherals/<name>/set` | RPi → ESP32 | string | Command to a peripheral, published when `/set-peripheral` is called |

`<name>` covers both real actuators (`heater`, `cooler`, `alarm`, `motor`) and two pseudo-peripherals that ride the same scheme: `mode` (`auto`/`manual`) and the AUTO thresholds `temp_low`/`temp_high` (plain numbers). Using the same topic shape for all of these means the server needed zero special-casing to support the AUTO/MANUAL switch or runtime-configurable thresholds - they're just another named peripheral as far as this code is concerned.

### HTTP API

| Route | Method | Purpose |
|---|---|---|
| `/` | GET | Home page |
| `/sensors` | GET | Sensor log dashboard |
| `/control` | GET | Manual control panel (AUTO/MANUAL switch + actuator toggles) |
| `/auto-config` | GET | AUTO-mode threshold configuration page |
| `/health` | GET | `{"status":"ok"}` liveness check |
| `/get-sensors` | GET | The latest 10 sensor readings, oldest first, as JSON |
| `/peripheral-state?name=<name>` | GET | Last state the ESP32 reported for one peripheral |
| `/set-peripheral?name=<name>&state=<state>` | POST | Publishes the MQTT command for the peripheral; the database changes only when the ESP32 reports the new state |

## Building

### Dependencies (Debian/Raspberry Pi OS package names)

- `libsqlitecpp-dev`
- `libcpp-httplib-dev` (built with OpenSSL support)
- `libpaho-mqttpp-dev` (pulls in `libpaho-mqtt-dev`)
- `libssl-dev`
- `pkg-config`, `cmake`, a C++17 compiler

### Native (on the RPi itself)

```bash
cmake -S . -B build
cmake --build build -j"$(nproc)"
```

### Cross-compiling (from an x86_64 dev machine targeting an aarch64 RPi)

Only works when the host and target run the *same* Debian release, so the target's `:arm64` packages are ABI-compatible drop-ins (see `cmake/toolchain-aarch64.cmake`):

```bash
sudo dpkg --add-architecture arm64 && sudo apt update
sudo apt install -y crossbuild-essential-arm64 pkg-config \
    libsqlitecpp-dev:arm64 libcpp-httplib-dev:arm64 \
    libpaho-mqttpp-dev:arm64 libpaho-mqtt-dev:arm64 libssl-dev:arm64

cmake -S . -B build-aarch64 -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-aarch64.cmake
cmake --build build-aarch64 -j"$(nproc)"
```

## Deploying

`scripts/build-and-deploy.sh` does the full cycle: cross-compile locally, ship the binary, web pages and service unit to the RPi over `scp`, install them into the system locations below, and restart the systemd service. Set `RPI_HOST` and `RPI_USER` (the user the service runs as) for your device in a gitignored `scripts/deploy.env` (or in the environment), then:

```bash
./scripts/build-and-deploy.sh
```

The binary is uploaded to a temp name and `mv`'d into place, since overwriting a running executable's file in-place fails with `ETXTBSY`. The TLS certificate/key and the database are deployment-specific and are never touched by the script.

## Runtime layout

The service does not depend on its working directory; everything lives at a fixed system path (the paths are `#define`s in the headers):

| Path | Content |
|---|---|
| `/usr/bin/rpi-platform` | the binary |
| `/usr/share/rpi-platform/web/*.html` | web pages, served as-is from disk on every request |
| `/etc/rpi-platform/server.crt`, `server.key` | TLS certificate and private key (not in git; the key must be readable by the service user) |
| `/var/lib/rpi-platform/rpi-platform.db` | SQLite database (not in git, created on first run; the directory is created by systemd's `StateDirectory=`) |
