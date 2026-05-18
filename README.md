# CoolerTemperatureLog — ESP32 IoT Sensor

ESP32-based temperature sensor that reports readings to the CoolerTemperatureLog API. Built with PlatformIO / Arduino framework.

---

## Hardware

| Component | Detail |
|-----------|--------|
| Board | NodeMCU-32S (ESP32) |
| Temperature sensor | DS18B20 on GPIO 4 |
| Reset button | BOOT button (GPIO 0) |

---

## First-Time Setup

The sensor has no configuration burned in at the factory (except the device ID derived from the MAC address). On first boot it enters **Setup Mode** automatically.

### 1. Power on the sensor

The LED will rapid-flash indicating Setup Mode is active.

### 2. Connect to the sensor's WiFi

| Field | Value |
|-------|-------|
| SSID | `CoolerTemp-Setup-XXXXXX` (last 6 of MAC) |
| Password | `coolertemp` |

### 3. Open the captive portal

Navigate to **http://192.168.4.1** (most phones open it automatically).

Fill in the form:

| Field | Description |
|-------|-------------|
| WiFi network | Your local WiFi SSID |
| WiFi password | Your local WiFi password |
| Device ID | Pre-filled (read-only) — `cooler-XXXXXX` |
| API key | Key issued from the CoolerTemperatureLog dashboard |
| API URL | Endpoint to POST readings to (default: `https://CoolerTemperatureLog.com/api/iot/temperature`) |

Click **Save and restart**. The sensor connects to your WiFi and begins logging.

### Factory Reset

Hold the **BOOT button for 10 seconds**. This clears all stored WiFi credentials and API config from NVS and reboots into Setup Mode. The device ID is not wiped.

---

## Normal Operation

Once configured the sensor:

1. Reads the DS18B20 temperature sensor
2. POSTs a telemetry payload to the configured API URL
3. Applies any runtime config returned in the response
4. Either deep sleeps (if enabled by backend) or waits for the next interval

Default reading interval: **300 seconds (5 minutes)**

---

## JSON Formats

### Telemetry POST request

Sent to the configured API URL with header `X-API-Key: <api_key>`.

```json
{
  "deviceId": "cooler-A3F2C1",
  "temperatureC": 3.75,
  "sensorReadEnabled": true,
  "rssi": -62,
  "uptimeSeconds": 1830
}
```

| Field | Type | Description |
|-------|------|-------------|
| `deviceId` | string | Device identifier (`cooler-{last 6 of MAC}`) |
| `temperatureC` | number \| null | Temperature in Celsius; `null` if sensor read failed or disabled |
| `sensorReadEnabled` | boolean | Whether the sensor read was attempted |
| `rssi` | number | WiFi signal strength (dBm) |
| `uptimeSeconds` | number | Seconds since last boot |

### Backend config response

The API response body may include a `config` object to update runtime behavior without a firmware flash. All fields are optional.

```json
{
  "config": {
    "sampleIntervalSeconds": 300,
    "deepSleepSeconds": 300,
    "deepSleepEnabled": false,
    "sensorReadEnabled": true
  }
}
```

| Field | Type | Default | Description |
|-------|------|---------|-------------|
| `sampleIntervalSeconds` | number | 300 | How often to take a reading (30–3600 s) |
| `deepSleepSeconds` | number | 300 | Deep sleep duration when deep sleep is enabled (30–3600 s) |
| `deepSleepEnabled` | boolean | false | Put the ESP32 into deep sleep between readings |
| `sensorReadEnabled` | boolean | true | If false, sensor is skipped but telemetry POST still fires |

Accepted aliases: `readingIntervalSeconds` → `sampleIntervalSeconds`, `sleepSeconds` → `deepSleepSeconds`, `temperatureReadingEnabled` → `sensorReadEnabled`.

---

## LED Indicators

| Pattern | Meaning |
|---------|---------|
| Rapid flash | Setup Mode — waiting for configuration |
| Solid on | Normal Mode — connected and reporting |

---

## Building & Flashing

```bash
# Install dependencies and build
pio run

# Upload firmware
pio run --target upload

# Monitor serial output (9600 baud)
pio device monitor
```

---

## Serial Output

Example boot sequence:

```
CoolerTemperatureLog ESP32 sensor starting.
Connecting to WiFi.....
WiFi connected: 192.168.1.42
Temperature C: 3.75
Log POST status: 200
Backend runtime config: interval=300s, deepSleep=off, sleep=300s, sensorRead=on
```
