# Mini BMC

A small Baseboard-Management-Controller-style firmware stack for a Raspberry Pi, written in C.
It reads environmental and power sensors over I2C, keeps a threshold-based system event log (SEL),
and exposes the data through an **IPMI-style command interface** (Unix socket) and a
**Redfish-compatible REST API** (HTTP/JSON).

It runs on any Linux machine with **simulated sensors** (no hardware needed) and switches to real
BME280 / INA219 sensors with one flag.

```
 BME280 (0x76) ──┐                 ┌────────────────────────────── minibmcd ──────────────────────────────┐
 temp/press/hum  │   I2C HAL       │                                                                      │
                 ├── hal_i2c ──────┤  sensor poller ──► bmc_state (mutex) ──┬──► IPMI server  (Unix socket) │──► bmc-cli
 INA219 (0x40) ──┘  linux | sim    │   (thread)         readings + SEL       └──► Redfish server (HTTP)     │──► curl / Redfish clients
 volt/curr/power                   └──────────────────────────────────────────────────────────────────────┘
```

## Features

- **Register-level drivers** for BME280 (calibration parsing + Bosch integer compensation) and INA219
  (calibration register, signed current, power), built on an I2C abstraction (`i2c-dev` on hardware,
  a register-accurate simulator otherwise)
- **Multi-threaded daemon**: sensor poller, IPMI server, Redfish server (thread per connection),
  graceful shutdown on SIGINT/SIGTERM, automatic sensor re-initialisation after bus errors
- **System event log**: upper/lower thresholds with edge-triggered assert/deassert events (128-entry ring)
- **IPMI-style command layer** over a Unix socket with NetFn / command / completion codes
- **Redfish API** (read-only): ServiceRoot, Systems, Chassis, Thermal, Power, Sensors; health rolls up from alarms;
  offline sensors report `UnavailableOffline` instead of a stale value
- **Tests**: CMocka unit tests (datasheet vectors, driver-on-simulator, IPMI, Redfish routing, poller + fault injection),
  an end-to-end smoke test, and CI with AddressSanitizer + UBSan

## Build and run

```bash
sudo apt install cmake libcmocka-dev pkg-config curl     # build + test deps
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure               # unit tests
scripts/smoke_test.sh build                              # end-to-end

./build/minibmcd --sim                                   # simulated sensors
./build/bmc-cli sensors
curl -s http://127.0.0.1:8000/redfish/v1/Chassis/1/Thermal
```

Sanitizer build: `cmake -S . -B build -DMINIBMC_SANITIZE=ON`.

### On a Raspberry Pi with real sensors

| Sensor | Address | Wiring (Pi 4 header) |
|--------|---------|----------------------|
| BME280 | `0x76`  | 3V3 (pin 1), SDA (pin 3), SCL (pin 5), GND |
| INA219 | `0x40`  | VCC 3V3, SDA (pin 3), SCL (pin 5), GND; load in series through `VIN+`/`VIN-` |

```bash
sudo raspi-config nonint do_i2c 0       # enable I2C
sudo i2cdetect -y 1                     # expect 0x40 and 0x76
./build/minibmcd --i2c /dev/i2c-1
```

The INA219 driver assumes a 0.1 Ω shunt (the common breakout board), giving a 0.1 mA current LSB and a
3.2 A range. A systemd unit is in `deploy/minibmcd.service`.

Options: `--sim`, `--i2c <dev>`, `--sock <path>`, `--bind <addr>`, `--port <n>`, `--interval <ms>`.
Redfish binds to `127.0.0.1` by default; there is **no authentication or TLS**, so put it behind a reverse proxy
before exposing it.

## IPMI-style protocol

Borrows IPMI's NetFn/command/completion-code model and several standard command numbers. It is **not**
wire-compatible with real IPMI (no LAN/KCS framing, checksums or sessions).

```
Request  : [netfn][cmd][len][data...]
Response : [netfn|1][cmd][completion][len][data...]
```

| NetFn | Cmd | Name | Request data | Response data |
|-------|-----|------|--------------|---------------|
| `0x06` App | `0x01` | Get Device ID | – | 11 bytes (id, rev, fw, IPMI 2.0, mfg, product) |
| `0x04` Sensor | `0x2D` | Get Sensor Reading | sensor number (1–6) | value (int32 LE, milli-units), alarm flags, valid |
| `0x0A` Storage | `0x40` | Get SEL Info | – | entry count (u16 LE) |
| `0x0A` Storage | `0x43` | Get SEL Entry | index (u16 LE) | id, uptime ms, sensor, flags, value, threshold |
| `0x0A` Storage | `0x47` | Clear SEL | – | – |

Sensors: 1 temperature (°C), 2 pressure (Pa), 3 humidity (%RH), 4 bus voltage (V), 5 current (mA), 6 power (mW).
Completion codes: `0x00` OK, `0xC1` invalid command, `0xC7` invalid length, `0xC9` out of range, `0xCB` sensor not present.

```
$ bmc-cli sensors
1  Ambient Temperature        25.080 degC  [ok]
2  Barometric Pressure    100650.191 Pa    [ok]
...
$ bmc-cli sel
$ bmc-cli sensor 1
```

## Redfish endpoints

| Path | Description |
|------|-------------|
| `/redfish/v1/` | Service root |
| `/redfish/v1/Systems`, `/Systems/1` | Computer system, power state, rolled-up health |
| `/redfish/v1/Chassis`, `/Chassis/1` | Chassis with links to Thermal, Power, Sensors |
| `/redfish/v1/Chassis/1/Thermal` | `Temperatures[]` with `ReadingCelsius` and thresholds |
| `/redfish/v1/Chassis/1/Power` | `Voltages[]`, `PowerControl[].PowerConsumedWatts` |
| `/redfish/v1/Chassis/1/Sensors/{Id}` | `Temperature`, `Pressure`, `Humidity`, `BusVoltage`, `Current`, `Power` |

Only `GET` is implemented (others return 405); errors use the Redfish `error` object.

## Design notes

- **Pure core, thin I/O**: `ipmi_handle()` and `redfish_route()` take state and return a response with no sockets involved,
  which is what makes them directly unit-testable.
- **Simulator exercises the real drivers**: it models the chips at register level (real calibration blob, raw ADC values,
  INA219 current/power derived from the calibration register), so compensation math and register handling are tested
  rather than bypassed.
- **Fault injection**: `i2c_sim_force_bme()` / `i2c_sim_force_ina()` pin readings so tests can drive threshold crossings.
- **Failure handling**: a failed read marks that sensor group invalid (Redfish reports `UnavailableOffline`, alarms are not
  evaluated on stale data) and the poller re-initialises the device on the next cycle.

## Layout

```
include/minibmc/   public headers          src/        library + daemon
tools/bmc_cli.c    IPMI client             tests/      CMocka unit tests
scripts/           smoke test              deploy/     systemd unit
.github/workflows  CI
```

## Roadmap

- Redfish `LogServices` exposing the SEL; `PATCH` for thresholds
- Authentication + TLS (or documented reverse-proxy setup)
- Cross-compile (aarch64) job in CI and a hardware-in-the-loop test on a Pi
- Feed a FastAPI/PostgreSQL telemetry service from the Redfish API

## License

MIT
