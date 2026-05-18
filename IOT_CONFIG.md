# CoolerTemperatureLog.com — IoT Sensor Configuration

This document describes the setup, registration, and operating modes for CoolerTemperatureLog IoT temperature sensors.

---

## Overview

Each sensor is an ESP32-based device that monitors temperature in controlled environments (walk-in coolers, freezers, refrigerated trucks, dry storage). Sensors report readings to the CoolerTemperatureLog Cloudflare Worker API over WiFi.

Setup is handled entirely through a captive portal served by the sensor itself. No app install required. Any phone or laptop with WiFi can provision a sensor.

---

## Sensor Identity

Every sensor ships with a single value burned into flash at manufacturing time:

**device_id** — unique identifier, format `ctlog-{last 4 of MAC}`

Example: `ctlog-A3F2`

The device_id is printed on the physical label alongside a QR code. It is also recorded in the D1 device manifest before the sensor ships.

**Device password** — set by the user, not pre-assigned. Before powering on the sensor, the user logs into the CoolerTemperatureLog dashboard, enters the device_id from the label, and creates a password. This password is stored (hashed) on the backend. During sensor provisioning, the user enters the same password into the captive portal. The sensor sends device_id + password to the backend for verification.

This means the user controls the credential. No secrets are burned into firmware at manufacturing time beyond the device_id itself.

---

## Operating Modes

The sensor has two modes.

### Setup Mode

Triggered when:

- First boot (no WiFi credentials stored)
- Physical reset button held for 5+ seconds
- Stored WiFi credentials fail after repeated retries
- Backend returns 401 (token revoked or expired)

Behavior:

- ESP32 starts as a WiFi access point
- SSID: `CoolerTemp-{last 4 of MAC}` (matches device_id suffix)
- Password: `coolertemp` (standard across all devices — security is handled by the user-set device password, not the AP password)
- Captive portal served at `192.168.4.1`
- LED indicator: rapid flash

The sensor remains in Setup Mode until a successful backend handshake completes.

### Normal Mode

Triggered when:

- WiFi credentials are stored AND WiFi connection succeeds AND a valid device_token exists in NVS

Behavior:

- Reads temperature sensor at configured interval (default 300 seconds)
- POSTs readings to `/v1/readings` with bearer token auth
- Buffers readings locally if WiFi drops (circular buffer, ~48 hours at default interval)
- Syncs buffered readings when connectivity restores
- LED indicator: solid

---

## Setup Process

### Step 0 — Claim Device on Dashboard

Before touching the physical sensor, log into your CoolerTemperatureLog account and navigate to **Devices → Add New Device**.

1. Enter the device_id printed on the sensor label (e.g., `ctlog-A3F2`) or scan the QR code
2. Create a device password — this is the password you will enter on the sensor during provisioning
3. Click **Claim Device**

The device now appears in your dashboard as **Claimed — Awaiting Provisioning**.

**This step must happen first.** The sensor cannot complete registration if the device_id has not been claimed on the dashboard.

### Step 1 — Power On

Plug in or battery-power the sensor. On first boot it enters Setup Mode automatically.

The LED will rapid-flash to confirm Setup Mode is active.

### Step 2 — Connect to Sensor WiFi

On your phone or laptop, open WiFi settings.

Find the network named `CoolerTemp-XXXX` where XXXX matches the device label.

Connect using the password `coolertemp`.

### Step 3 — Configure via Captive Portal

Your phone should automatically open the configuration page. If it does not, open a browser and navigate to `192.168.4.1`.

The configuration form collects:

| Field | Description | Example |
|-------|-------------|---------|
| WiFi Network | Select from scanned available networks | `RestaurantWiFi-5G` |
| WiFi Password | Password for the selected network | `********` |
| Device Password | The password you created on the dashboard for this device | `********` |
| Device Name | Human-friendly label for this sensor | `Walk-in Cooler #2` |
| Device Location | Where the sensor is physically installed | `Main Kitchen` |

The device_id is displayed on the form but is not editable. It is pre-assigned.

**Important:** Before reaching this step, the user must have already claimed the device on the CoolerTemperatureLog dashboard by entering the device_id and setting the device password. If the device_id has not been claimed, the backend will reject the registration.

### Step 4 — Submit and Wait for Handshake

Press **Connect**. The sensor will:

1. Save WiFi credentials to non-volatile storage (NVS)
2. Shut down the access point
3. Connect to the specified WiFi network
4. Send a registration request to the CoolerTemperatureLog backend
5. Receive a device_token and operating configuration from the backend
6. Store the device_token in NVS
7. Enter Normal Mode

The captive portal shows a progress indicator during this sequence. On success, the page displays a confirmation with the device_id and a prompt to close the page.

**If the handshake fails** (wrong WiFi password, no internet, backend unreachable), the sensor reverts to Setup Mode and the captive portal displays the error. The user can retry immediately.

### Step 5 — Verify in Dashboard

Log in to your CoolerTemperatureLog account. The newly registered sensor appears in your device list within 60 seconds of successful handshake. The first temperature reading arrives within one reading interval (default 5 minutes).

---

## Registration Handshake — Technical Detail

The registration handshake has two phases: dashboard claiming and sensor provisioning.

### Phase 1 — Dashboard Claiming

Before powering on the sensor, the user logs into the CoolerTemperatureLog dashboard and adds a new device:

1. Enters the device_id from the sensor label (e.g., `ctlog-A3F2`)
2. Creates a device password
3. Backend verifies the device_id exists in the device manifest and is unclaimed
4. Backend stores the hashed password and associates the device with the user's account
5. Device status changes from `unclaimed` to `claimed`

### Phase 2 — Sensor Provisioning

The sensor sends a POST to the backend during captive portal setup.

**Request:**

```
POST /v1/devices/register
Content-Type: application/json

{
  "device_id": "ctlog-A3F2",
  "mac": "AA:BB:CC:DD:EE:FF",
  "firmware_version": "1.0.3",
  "device_password": "user-set-password",
  "device_name": "Walk-in Cooler #2",
  "device_location": "Main Kitchen"
}
```

**Backend validation:**

- Looks up device_id in D1
- Verifies device has been claimed (Phase 1 completed)
- Verifies device_password matches the stored hash
- Creates or updates device record with name, location, firmware version
- Generates a device_token for subsequent API calls

**Response (success):**

```json
{
  "status": "registered",
  "device_token": "eyJhbGciOi...",
  "config": {
    "reading_interval_sec": 300,
    "alert_thresholds": {
      "temp_min_f": 33.0,
      "temp_max_f": 41.0
    },
    "retry_backoff_base_sec": 30,
    "max_retry_backoff_sec": 900
  }
}
```

The `device_token` is a bearer token used for all subsequent API calls. It is stored in NVS and never transmitted except over HTTPS to the backend.

The `config` block allows the backend to control sensor behavior remotely — reading frequency, alert thresholds, and retry timing can all be updated per-device without firmware changes.

---

## Normal Mode — Reading Submission

Once registered, the sensor operates in a loop:

1. Wake from deep sleep (or timer interrupt)
2. Read temperature (and humidity if sensor supports it)
3. POST reading to backend
4. Sleep until next interval

**Request:**

```
POST /v1/readings
Authorization: Bearer <device_token>
Content-Type: application/json

{
  "device_id": "ctlog-A3F2",
  "temperature_f": 38.2,
  "humidity": 45.1,
  "timestamp": 1716048000,
  "battery_pct": 87
}
```

**Response:**

```json
{
  "status": "ok",
  "config_updated": false
}
```

If `config_updated` is `true`, the sensor fetches its updated config from `/v1/devices/{device_id}/config` on the next cycle.

**Error handling:**

| HTTP Status | Sensor Behavior |
|-------------|-----------------|
| 200 | Reading accepted. Continue normal operation. |
| 401 | Token invalid or revoked. Wipe token from NVS. Enter Setup Mode. |
| 429 | Rate limited. Back off per retry config. |
| 5xx | Backend error. Buffer reading locally. Retry with exponential backoff. |
| No response | WiFi or DNS failure. Buffer reading. Retry. If WiFi fails persistently (>10 min), re-enter Setup Mode. |

---

## Offline Buffering

When the sensor cannot reach the backend, readings are stored in a circular buffer in flash memory.

Buffer capacity: ~48 hours of readings at the default 5-minute interval (~576 readings).

When connectivity restores, buffered readings are submitted in chronological order via batch endpoint:

```
POST /v1/readings/batch
Authorization: Bearer <device_token>
Content-Type: application/json

{
  "device_id": "ctlog-A3F2",
  "readings": [
    { "temperature_f": 38.1, "humidity": 44.8, "timestamp": 1716048000, "battery_pct": 88 },
    { "temperature_f": 38.3, "humidity": 45.2, "timestamp": 1716048300, "battery_pct": 88 }
  ]
}
```

This ensures no gaps in the compliance audit trail even during network outages — critical for HACCP and FDA FSMA reporting.

---

## Physical Reset

A recessed reset button on the sensor housing allows re-provisioning.

**Short press (< 2 seconds):** Reboot. Sensor reconnects with existing credentials.

**Long press (5+ seconds):** Factory reset. Wipes WiFi credentials and device_token from NVS. Sensor reboots into Setup Mode. The device_id is not wiped — it is burned into flash permanently. The user must re-enter the device password during re-provisioning (the password set on the dashboard remains valid unless the user changes it).

This is required when:

- The sensor moves to a new location with different WiFi
- WiFi credentials change (new router, new password)
- The device needs to be re-assigned to a different account

---

## Device Manifest — Pre-Provisioning

Before a sensor ships, its device_id must be recorded in the backend.

Each device is registered in the D1 `device_manifest` table:

| Column | Type | Description |
|--------|------|-------------|
| device_id | TEXT PRIMARY KEY | `ctlog-XXXX` |
| mac | TEXT | Full MAC address |
| firmware_version | TEXT | Version flashed at manufacturing |
| manufactured_at | INTEGER | Unix timestamp |
| status | TEXT | `unclaimed` / `claimed` / `provisioned` / `decommissioned` |
| claimed_by_account | TEXT NULL | Account ID of the user who claimed this device |
| device_password_hash | TEXT NULL | Bcrypt hash of user-set device password (set during claiming) |
| device_name | TEXT NULL | User-assigned name (set during sensor provisioning) |
| device_location | TEXT NULL | User-assigned location (set during sensor provisioning) |
| device_token | TEXT NULL | Bearer token issued after successful provisioning |
| provisioned_at | INTEGER NULL | Unix timestamp of successful handshake |

**Status lifecycle:**

`unclaimed` → device_id exists in manifest, shipped but no user has claimed it yet

`claimed` → user entered device_id on dashboard and set a password, but sensor has not completed provisioning

`provisioned` → sensor successfully completed the handshake, device_token issued, actively reporting

`decommissioned` → device removed by user or admin, token revoked

This table is the source of truth for device legitimacy. A sensor cannot register unless its device_id exists in this table and has been claimed by a user account.

---

## Security Model

- **Transport:** All sensor-to-backend communication over HTTPS (TLS 1.2+). The ESP32 validates the backend's TLS certificate against a pinned CA bundle.
- **Authentication:** Registration uses a user-set device password (entered on the dashboard and mirrored on the sensor captive portal). Post-registration, a backend-issued bearer token is used for all API calls. The device password is transmitted once during registration and never stored on the sensor.
- **Password storage:** Device passwords are hashed (bcrypt) on the backend. The plaintext password is never stored.
- **Token lifecycle:** Tokens can be revoked from the dashboard (e.g., if a device is decommissioned or compromised). Revocation triggers re-entry into Setup Mode on the next reading attempt.
- **Setup Mode exposure:** The SoftAP is only active during Setup Mode with a standard password. The captive portal is HTTP-only (local network, no internet), but the device password is only sent over HTTPS to the backend after WiFi connects. Once the handshake succeeds, the access point is torn down. No persistent open network on the device.
- **Physical security:** Factory reset via hardware button wipes WiFi credentials and token but does not wipe the device_id. A reset device must still authenticate with the correct user-set password to re-register.
- **Device claiming prevents spoofing:** A device_id must be both present in the manifest (shipped by CoolerTemperatureLog) and claimed by a user account before the sensor can register. Someone who guesses or observes a device_id cannot register it without also knowing the user-set password.

---

## LED Status Indicators

| Pattern | Meaning |
|---------|---------|
| Rapid flash | Setup Mode — waiting for configuration |
| Slow pulse | Connecting to WiFi or attempting handshake |
| Solid on | Normal Mode — connected and reporting |
| Double blink | Reading submitted successfully (momentary) |
| Alternating fast/slow | Error — WiFi connected but backend unreachable |

---

## Monitoring Subscription

Each registered sensor requires an active monitoring subscription.

**Price:** $8.99/month per device

**Includes:**

- Continuous temperature monitoring at configurable intervals
- Real-time alerts (email and SMS) for out-of-range readings
- Compliance audit trail with exportable reports (HACCP, FDA FSMA)
- Dashboard access for all registered sensors
- Remote configuration updates (thresholds, intervals)

**Billing:** Managed through Stripe. Subscription is tied to device_id. If a subscription lapses, the backend stops accepting readings from that device and returns 402. The sensor buffers locally until the subscription is reactivated.

---

## Firmware Updates (Future)

OTA firmware updates are planned but not included in v1. Initial firmware is flashed at manufacturing time. Field updates in v1 require physical access and USB flashing.

When OTA is implemented, the sensor will check for updates on a configurable schedule and download new firmware from a signed binary hosted on Cloudflare R2.

---

## Open Source

Sensor firmware and hardware schematics are open source and available on GitHub.

Users may build their own sensors using the published designs. Third-party sensors that implement the API spec above are compatible with the CoolerTemperatureLog platform — the monitoring subscription applies per device regardless of hardware source.