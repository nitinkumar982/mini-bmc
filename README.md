# Mini BMC

A small Baseboard-Management-Controller-style firmware stack for a Raspberry Pi, written in C.
It reads environmental and power sensors over I2C, keeps a threshold-based system event log (SEL),
and exposes the data through an **IPMI-style command interface** (Unix socket) and a
**Redfish-compatible REST API** (HTTP/JSON).

It runs on any Linux machine with **simulated sensors** (no hardware needed) and switches to real
BME280 / INA219 sensors with one flag.

> **Status:** developed and tested against the built-in register-level simulator (unit tests, end-to-end smoke
> test, ASan/UBSan). The Linux `i2c-dev` backend and the real-sensor path have **not yet been validated on a
> Raspberry Pi with physical sensors**; the BME280 compensation math is checked against Bosch datasheet vectors.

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
- **System event log**: upper/lower thresholds (runtime-configurable via a config file) with edge-triggered
  assert/deassert events in a 128-entry ring, timestamped in uptime and wall-clock time
- **IPMI-style command layer** over a Unix socket with NetFn / command / completion codes
- **Redfish API** (read-only): ServiceRoot, Systems, Chassis, Thermal, Power, Sensors, Managers and a
  `LogServices/SEL` log service; health rolls up from alarms;
  offline sensors report `UnavailableOffline` instead of a stale value
- **Tests**: CMocka unit tests (datasheet vectors, driver-on-simulator, IPMI, Redfish routing, config parser, poller + fault injection),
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

Options: `--sim`, `--i2c <dev>`, `--sock <path>`, `--bind <addr>`, `--port <n>`, `--interval <ms>`, `--config <file>`.
Redfish binds to `127.0.0.1` by default; there is **no authentication or TLS**, so put it behind a reverse proxy
before exposing it.

### Threshold configuration

Defaults: temperature ≤ 60 °C, bus voltage 4.5–5.5 V, current ≤ 2500 mA. Override with `--config <file>`
(see [`config/minibmc.conf`](config/minibmc.conf)):

```ini
temperature.hi = 55        # degC
busvoltage.lo  = 4.7       # V
humidity.hi    = 85        # %RH
current.hi     = off       # disable a limit
```

Sensors are `temperature`, `pressure`, `humidity`, `busvoltage`, `current`, `power` (native units: °C, Pa, %RH, V, mA, mW).
A bad file is rejected as a whole, with the file and line number reported, and the daemon exits with status 2.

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
| `/redfish/v1/Managers/1` | BMC manager, links to its log services |
| `/redfish/v1/Managers/1/LogServices/SEL` | System event log service (128 records, wraps when full) |
| `/redfish/v1/Managers/1/LogServices/SEL/Entries[/{Id}]` | Threshold assert/deassert events with severity, UTC timestamp and message |

Only `GET` is implemented (others return 405); errors use the Redfish `error` object.

## Demo

Simulated run with `temperature.hi = 20` so the 25 °C reading trips the limit:

```console
$ ./build/minibmcd --sim --config scripts/smoke.conf &
$ ./build/bmc-cli sensors
1  Ambient Temperature        25.080 degC  [ALARM]
2  Barometric Pressure    100650.191 Pa    [ok]
3  Relative Humidity          49.152 %RH   [ok]
4  Supply Voltage              5.012 V     [ok]
5  Supply Current            592.000 mA    [ok]
6  Supply Power             2966.000 mW    [ok]

$ ./build/bmc-cli sel
SEL entries: 1
  #1  t=75.8s  Ambient Temperature  upper ASSERTED threshold  value=25.070 threshold=20.000

$ curl -s localhost:8000/redfish/v1/Chassis/1/Thermal | python3 -m json.tool
{
    "@odata.id": "/redfish/v1/Chassis/1/Thermal",
    "@odata.type": "#Thermal.v1_7_1.Thermal",
    "Temperatures": [
        {
            "MemberId": "0",
            "Name": "Ambient Temperature",
            "SensorNumber": 1,
            "ReadingCelsius": 25.08,
            "Status": { "State": "Enabled", "Health": "Critical" },
            "UpperThresholdCritical": 20.0
        }
    ]
}

$ curl -s localhost:8000/redfish/v1/Managers/1/LogServices/SEL/Entries/1 | python3 -m json.tool
{
    "@odata.id": "/redfish/v1/Managers/1/LogServices/SEL/Entries/1",
    "@odata.type": "#LogEntry.v1_4_0.LogEntry",
    "Id": "1",
    "EntryType": "SEL",
    "EntryCode": "Assert",
    "SensorType": "Temperature",
    "SensorNumber": 1,
    "Severity": "Critical",
    "Created": "2026-12-05T09:39:04Z",
    "Message": "Ambient Temperature upper critical threshold asserted: reading 25.070 degC, limit 20.000 degC"
}
```

(Output trimmed slightly for readability.)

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
scripts/           smoke test + config     deploy/     systemd unit
config/            example thresholds
.github/workflows  CI
```

## Roadmap

- Redfish `ClearLog` action and `PATCH` for thresholds (the API is read-only today)
- Authentication + TLS (or documented reverse-proxy setup)
- Cross-compile (aarch64) job in CI and a hardware-in-the-loop test on a Pi
- Feed a FastAPI/PostgreSQL telemetry service from the Redfish API

## License

MIT
