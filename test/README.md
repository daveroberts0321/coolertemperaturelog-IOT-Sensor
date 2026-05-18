ii# CoolerTemperatureLog ESP32 Test Checklist

These tests require an ESP32 board, serial monitor, DS18B20 sensor on GPIO 4, and a backend or mock HTTP endpoint.

## Initial Setup Portal

1. Flash the firmware to a blank ESP32 or hold BOOT for 10 seconds to clear saved setup.
2. Confirm serial output shows a setup network named `CoolerTemp-Setup-<chip suffix>`.
3. Connect to that WiFi network with password `coolertemp`.
4. Open `http://192.168.4.1`.
5. Confirm the form only asks for WiFi network, WiFi password, Device ID, API key, and API URL.
6. Save valid settings and confirm the device restarts.

## Backend Runtime Settings

Use an API response shaped like this:

```json
{
  "config": {
    "sampleIntervalSeconds": 60,
    "deepSleepEnabled": false,
    "deepSleepSeconds": 300,
    "sensorReadEnabled": true
  }
}
```

Confirm:

- The telemetry request includes `deviceId`, `temperatureC`, `sensorReadEnabled`, `rssi`, and `uptimeSeconds`.
- `sampleIntervalSeconds` changes the next reading interval.
- `sensorReadEnabled: false` causes the next request to send `"temperatureC": null`.
- `deepSleepEnabled: true` makes the device sleep after posting telemetry.
- BOOT wakes the device from deep sleep.

## Factory Reset

1. With the device awake, hold BOOT for 10 seconds.
2. Confirm serial output says configuration is being cleared.
3. Confirm the device restarts into the setup portal.
4. Repeat while deep sleep is enabled: press BOOT to wake, keep holding for 10 seconds, and confirm setup mode returns.
