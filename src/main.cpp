#include <Arduino.h>
#include <ArduinoJson.h>
#include <DallasTemperature.h>
#include <HTTPClient.h>
#include <OneWire.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sleep.h>

namespace {

constexpr bool TESTING = true;
constexpr char TEST_API_URL[] = "https://coolertemperaturelog.com/api/testingapi";
constexpr uint32_t TEST_SAMPLE_INTERVAL_SECONDS = 60;

constexpr uint8_t BOOT_BUTTON_PIN = 0;
constexpr uint8_t ONE_WIRE_PIN = 4;
constexpr uint32_t RESET_HOLD_MS = 10000;
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 20000;
constexpr uint32_t SETUP_PORTAL_TIMEOUT_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t DEFAULT_SAMPLE_INTERVAL_SECONDS = 300;
constexpr uint32_t MIN_SAMPLE_INTERVAL_SECONDS = 30;
constexpr uint32_t DEFAULT_DEEP_SLEEP_SECONDS = 300;
constexpr char DEFAULT_API_URL[] = "https://CoolerTemperatureLog.com/api/iot/temperature";
constexpr char PREF_NAMESPACE[] = "cooler-iot";
constexpr char SETUP_AP_PASSWORD[] = "coolertemp";

constexpr uint32_t MAX_SLEEP_SECONDS = 3600;
constexpr uint32_t MAX_SAMPLE_INTERVAL_SECONDS = 3600;
constexpr uint16_t MAX_FIELD_LEN = 256;

// GTS Root R4 (cross-signed by GlobalSign Root CA) — anchors the chain for CoolerTemperatureLog.com.
// Retrieved 2026-05-18. Expires 2028-01-28. Update firmware before expiry.
static const char BACKEND_ROOT_CA[] = R"(-----BEGIN CERTIFICATE-----
MIIDejCCAmKgAwIBAgIQf+UwvzMTQ77dghYQST2KGzANBgkqhkiG9w0BAQsFADBX
MQswCQYDVQQGEwJCRTEZMBcGA1UEChMQR2xvYmFsU2lnbiBudi1zYTEQMA4GA1UE
CxMHUm9vdCBDQTEbMBkGA1UEAxMSR2xvYmFsU2lnbiBSb290IENBMB4XDTIzMTEx
NTAzNDMyMVoXDTI4MDEyODAwMDA0MlowRzELMAkGA1UEBhMCVVMxIjAgBgNVBAoT
GUdvb2dsZSBUcnVzdCBTZXJ2aWNlcyBMTEMxFDASBgNVBAMTC0dUUyBSb290IFI0
MHYwEAYHKoZIzj0CAQYFK4EEACIDYgAE83Rzp2iLYK5DuDXFgTB7S0md+8Fhzube
Rr1r1WEYNa5A3XP3iZEwWus87oV8okB2O6nGuEfYKueSkWpz6bFyOZ8pn6KY019e
WIZlD6GEZQbR3IvJx3PIjGov5cSr0R2Ko4H/MIH8MA4GA1UdDwEB/wQEAwIBhjAd
BgNVHSUEFjAUBggrBgEFBQcDAQYIKwYBBQUHAwIwDwYDVR0TAQH/BAUwAwEB/zAd
BgNVHQ4EFgQUgEzW63T/STaj1dj8tT7FavCUHYwwHwYDVR0jBBgwFoAUYHtmGkUN
l8qJUC99BM00qP/8/UswNgYIKwYBBQUHAQEEKjAoMCYGCCsGAQUFBzAChhpodHRw
Oi8vaS5wa2kuZ29vZy9nc3IxLmNydDAtBgNVHR8EJjAkMCKgIKAehhxodHRwOi8v
Yy5wa2kuZ29vZy9yL2dzcjEuY3JsMBMGA1UdIAQMMAowCAYGZ4EMAQIBMA0GCSqG
SIb3DQEBCwUAA4IBAQAYQrsPBtYDh5bjP2OBDwmkoWhIDDkic574y04tfzHpn+cJ
odI2D4SseesQ6bDrarZ7C30ddLibZatoKiws3UL9xnELz4ct92vID24FfVbiI1hY
+SW6FoVHkNeWIP0GCbaM4C6uVdF5dTUsMVs/ZbzNnIdCp5Gxmx5ejvEau8otR/Cs
kGN+hr/W5GvT1tMBjgWKZ1i4//emhA1JG1BbPzoLJQvyEotc03lXjTaCzv8mEbep
8RqZ7a2CPsgRbuvTPBwcOMBBmuFeU88+FSBX6+7iP0il8b4Z0QFqIwwMHfs/L6K1
vepuoxtGzi4CZ68zJpiq1UvSqTbFJjtbD4seiMHl
-----END CERTIFICATE-----
)";

struct DeviceConfig {
  String wifiSsid;
  String wifiPassword;
  String deviceId;
  String apiKey;
  String apiUrl;
  bool configured = false;
};

struct RuntimeConfig {
  uint32_t sampleIntervalSeconds = DEFAULT_SAMPLE_INTERVAL_SECONDS;
  uint32_t deepSleepSeconds = DEFAULT_DEEP_SLEEP_SECONDS;
  bool deepSleepEnabled = false;
  bool sensorReadEnabled = true;
};

Preferences preferences;
WebServer setupServer(80);
OneWire oneWire(ONE_WIRE_PIN);
DallasTemperature sensors(&oneWire);

DeviceConfig config;
RuntimeConfig runtimeConfig;
uint32_t lastSampleMs = 0;
uint32_t bootPressedSinceMs = 0;
bool resetInProgress = false;

String htmlEscape(const String &value) {
  String escaped;
  escaped.reserve(value.length());
  for (size_t i = 0; i < value.length(); i++) {
    switch (value[i]) {
      case '&':
        escaped += F("&amp;");
        break;
      case '<':
        escaped += F("&lt;");
        break;
      case '>':
        escaped += F("&gt;");
        break;
      case '"':
        escaped += F("&quot;");
        break;
      case '\'':
        escaped += F("&#39;");
        break;
      default:
        escaped += value[i];
        break;
    }
  }
  return escaped;
}

String jsonEscape(const String &value) {
  String escaped;
  escaped.reserve(value.length() + 8);
  for (size_t i = 0; i < value.length(); i++) {
    const char c = value[i];
    if (c == '"' || c == '\\') {
      escaped += '\\';
      escaped += c;
    } else if (c == '\n') {
      escaped += F("\\n");
    } else if (c == '\r') {
      escaped += F("\\r");
    } else if (c == '\t') {
      escaped += F("\\t");
    } else {
      escaped += c;
    }
  }
  return escaped;
}

String chipSuffix() {
  uint64_t mac = ESP.getEfuseMac();
  char suffix[7];
  snprintf(suffix, sizeof(suffix), "%06X", static_cast<uint32_t>(mac & 0xFFFFFF));
  return String(suffix);
}

void loadConfig() {
  preferences.begin(PREF_NAMESPACE, true);
  config.wifiSsid = preferences.getString("ssid", "");
  config.wifiPassword = preferences.getString("pass", "");
  config.deviceId = preferences.getString("device", "");
  config.apiKey = preferences.getString("api_key", "");
  config.apiUrl = preferences.getString("api_url", DEFAULT_API_URL);
  preferences.end();

  if (config.deviceId.isEmpty()) {
    config.deviceId = "cooler-" + chipSuffix();
  }

  if (TESTING) {
    config.apiUrl = TEST_API_URL;
  }

  config.configured =
      !config.wifiSsid.isEmpty() && !config.deviceId.isEmpty() && !config.apiKey.isEmpty() &&
      !config.apiUrl.isEmpty();
}

void saveConfig() {
  preferences.begin(PREF_NAMESPACE, false);
  preferences.putString("ssid", config.wifiSsid);
  preferences.putString("pass", config.wifiPassword);
  preferences.putString("device", config.deviceId);
  preferences.putString("api_key", config.apiKey);
  preferences.putString("api_url", config.apiUrl);
  preferences.end();
}

void factoryReset() {
  if (resetInProgress) {
    return;
  }

  resetInProgress = true;
  Serial.println(F("BOOT held for 10 seconds; clearing configuration and restarting."));
  preferences.begin(PREF_NAMESPACE, false);
  preferences.clear();
  preferences.end();
  WiFi.disconnect(true, true);
  delay(750);
  ESP.restart();
}

void checkFactoryResetButton() {
  const bool pressed = digitalRead(BOOT_BUTTON_PIN) == LOW;

  if (!pressed) {
    bootPressedSinceMs = 0;
    return;
  }

  if (bootPressedSinceMs == 0) {
    bootPressedSinceMs = millis();
  }

  if (millis() - bootPressedSinceMs >= RESET_HOLD_MS) {
    factoryReset();
  }
}

bool connectWiFi() {
  if (config.wifiSsid.isEmpty()) {
    return false;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(config.wifiSsid.c_str(), config.wifiPassword.c_str());
  Serial.print(F("Connecting to WiFi"));

  const uint32_t startedMs = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - startedMs < WIFI_CONNECT_TIMEOUT_MS) {
    checkFactoryResetButton();
    Serial.print('.');
    delay(500);
  }

  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(F("WiFi connected: "));
    Serial.println(WiFi.localIP());
    return true;
  }

  Serial.println(F("WiFi connection failed."));
  WiFi.disconnect(true);
  return false;
}

String setupPage(const String &message = "") {
  String page;
  page.reserve(4200);
  page += F("<!doctype html><html><head><meta name='viewport' content='width=device-width,initial-scale=1'>");
  page += F("<title>CoolerTemperatureLog Setup</title><style>");
  page += F("body{font-family:Arial,sans-serif;background:#f5f7f9;color:#17202a;margin:0;padding:24px}");
  page += F("main{max-width:520px;margin:0 auto;background:white;border:1px solid #d9e1e8;border-radius:8px;padding:22px}");
  page += F("h1{font-size:22px;margin:0 0 16px}label{display:block;font-weight:700;margin-top:14px}");
  page += F("input{box-sizing:border-box;width:100%;padding:10px;margin-top:6px;border:1px solid #b8c4ce;border-radius:6px;font-size:16px}");
  page += F("button{margin-top:18px;width:100%;padding:12px;border:0;border-radius:6px;background:#1f6feb;color:white;font-size:16px;font-weight:700}");
  page += F(".msg{padding:10px;border-radius:6px;background:#e8f3ff;margin-bottom:14px}.hint{color:#51606d;font-size:13px;line-height:1.35}");
  page += F("</style></head><body><main><h1>CoolerTemperatureLog Setup</h1>");
  if (!message.isEmpty()) {
    page += F("<div class='msg'>");
    page += htmlEscape(message);
    page += F("</div>");
  }
  page += F("<form method='post' action='/save'>");
  page += F("<label>WiFi network<input name='ssid' required value='");
  page += htmlEscape(config.wifiSsid);
  page += F("'></label>");
  page += F("<label>WiFi password<input name='pass' type='password'");
  if (config.wifiPassword.isEmpty()) {
    page += F(" required");
  } else {
    page += F(" placeholder='leave blank to keep current'");
  }
  page += F("></label>");
  page += F("<label>Device ID<input name='device' readonly style='background:#f5f7f9;color:#51606d' value='");
  page += htmlEscape(config.deviceId);
  page += F("'></label>");
  page += F("<label>API key<input name='api_key' required value='");
  page += htmlEscape(config.apiKey);
  page += F("'></label>");
  page += F("<label>API URL<input name='api_url' required value='");
  page += htmlEscape(config.apiUrl);
  page += F("'></label>");
  page += F("<button type='submit'>Save and restart</button>");
  page += F("</form><p class='hint'>The setup WiFi password is coolertemp. Temperature reading interval and deep sleep are managed from CoolerTemperatureLog.com. Hold BOOT for 10 seconds at any time to clear saved setup.</p>");
  page += F("</main></body></html>");
  return page;
}

void handleSaveConfig() {
  config.wifiSsid = setupServer.arg("ssid");
  const String newPass = setupServer.arg("pass");
  config.apiKey = setupServer.arg("api_key");
  config.apiUrl = setupServer.arg("api_url");

  config.wifiSsid.trim();
  config.apiKey.trim();
  config.apiUrl.trim();

  if (config.wifiSsid.isEmpty() || config.apiKey.isEmpty() || config.apiUrl.isEmpty()) {
    setupServer.send(400, "text/html", setupPage("Missing required fields."));
    return;
  }

  if (config.wifiSsid.length() > MAX_FIELD_LEN || config.apiKey.length() > MAX_FIELD_LEN ||
      config.apiUrl.length() > MAX_FIELD_LEN || newPass.length() > MAX_FIELD_LEN) {
    setupServer.send(400, "text/html", setupPage("Input too long."));
    return;
  }

  if (!config.apiUrl.startsWith("https://")) {
    setupServer.send(400, "text/html", setupPage("API URL must use https://"));
    return;
  }

  if (!newPass.isEmpty()) {
    config.wifiPassword = newPass;
  }

  if (config.wifiPassword.isEmpty()) {
    setupServer.send(400, "text/html", setupPage("WiFi password is required."));
    return;
  }

  saveConfig();
  setupServer.send(200, "text/html",
                   F("<!doctype html><html><body><h1>Saved</h1><p>The sensor is restarting.</p></body></html>"));
  delay(750);
  ESP.restart();
}

void startSetupPortal(const String &reason) {
  const String apSsid = "CoolerTemp-Setup-" + chipSuffix();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(apSsid.c_str(), SETUP_AP_PASSWORD);

  setupServer.on("/", HTTP_GET, [reason]() { setupServer.send(200, "text/html", setupPage(reason)); });
  setupServer.on("/save", HTTP_POST, handleSaveConfig);
  setupServer.onNotFound([]() {
    setupServer.sendHeader("Location", "/", true);
    setupServer.send(302, "text/plain", "");
  });
  setupServer.begin();

  Serial.println(F("Setup portal started."));
  Serial.print(F("Connect to WiFi network: "));
  Serial.println(apSsid);
  Serial.print(F("Setup WiFi password: "));
  Serial.println(SETUP_AP_PASSWORD);
  Serial.print(F("Open: http://"));
  Serial.println(WiFi.softAPIP());

  const uint32_t startedMs = millis();
  while (millis() - startedMs < SETUP_PORTAL_TIMEOUT_MS) {
    setupServer.handleClient();
    checkFactoryResetButton();
    delay(5);
  }

  Serial.println(F("Setup portal timed out; restarting."));
  delay(250);
  ESP.restart();
}

bool readTemperatureC(float &temperatureC) {
  sensors.requestTemperatures();
  temperatureC = sensors.getTempCByIndex(0);

  if (temperatureC == DEVICE_DISCONNECTED_C || temperatureC < -80.0f || temperatureC > 125.0f) {
    Serial.println(F("Temperature sensor read failed."));
    return false;
  }

  return true;
}

void applyBackendRuntimeConfig(const String &responseBody) {
  if (responseBody.isEmpty()) {
    return;
  }

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, responseBody);
  if (error) {
    Serial.print(F("Backend config JSON parse failed: "));
    Serial.println(error.c_str());
    return;
  }

  JsonVariantConst settings = doc["config"];
  if (settings.isNull()) {
    settings = doc.as<JsonVariantConst>();
  }

  uint32_t intervalSeconds = 0;
  if (!settings["sampleIntervalSeconds"].isNull()) {
    intervalSeconds = settings["sampleIntervalSeconds"].as<uint32_t>();
  } else if (!settings["readingIntervalSeconds"].isNull()) {
    intervalSeconds = settings["readingIntervalSeconds"].as<uint32_t>();
  }

  if (intervalSeconds > 0) {
    runtimeConfig.sampleIntervalSeconds =
        min(max(intervalSeconds, MIN_SAMPLE_INTERVAL_SECONDS), MAX_SAMPLE_INTERVAL_SECONDS);
  }

  uint32_t sleepSeconds = 0;
  if (!settings["deepSleepSeconds"].isNull()) {
    sleepSeconds = settings["deepSleepSeconds"].as<uint32_t>();
  } else if (!settings["sleepSeconds"].isNull()) {
    sleepSeconds = settings["sleepSeconds"].as<uint32_t>();
  }

  if (sleepSeconds > 0) {
    runtimeConfig.deepSleepSeconds =
        min(max(sleepSeconds, MIN_SAMPLE_INTERVAL_SECONDS), MAX_SLEEP_SECONDS);
  }

  if (!settings["deepSleepEnabled"].isNull()) {
    runtimeConfig.deepSleepEnabled = settings["deepSleepEnabled"].as<bool>();
  }

  if (!settings["sensorReadEnabled"].isNull()) {
    runtimeConfig.sensorReadEnabled = settings["sensorReadEnabled"].as<bool>();
  } else if (!settings["temperatureReadingEnabled"].isNull()) {
    runtimeConfig.sensorReadEnabled = settings["temperatureReadingEnabled"].as<bool>();
  }

  Serial.print(F("Backend runtime config: interval="));
  Serial.print(runtimeConfig.sampleIntervalSeconds);
  Serial.print(F("s, deepSleep="));
  Serial.print(runtimeConfig.deepSleepEnabled ? F("on") : F("off"));
  Serial.print(F(", sleep="));
  Serial.print(runtimeConfig.deepSleepSeconds);
  Serial.print(F("s, sensorRead="));
  Serial.println(runtimeConfig.sensorReadEnabled ? F("on") : F("off"));
}

bool postTelemetry(bool hasTemperature, float temperatureC) {
  if (WiFi.status() != WL_CONNECTED && !connectWiFi()) {
    return false;
  }

  HTTPClient http;
  WiFiClient plainClient;
  WiFiClientSecure secureClient;
  if (TESTING) {
    secureClient.setInsecure();
  } else {
    secureClient.setCACert(BACKEND_ROOT_CA);
  }

  bool httpStarted = false;
  if (config.apiUrl.startsWith("https://")) {
    httpStarted = http.begin(secureClient, config.apiUrl);
  } else {
    httpStarted = http.begin(plainClient, config.apiUrl);
  }

  if (!httpStarted) {
    Serial.println(F("Failed to start HTTP client."));
    return false;
  }

  http.addHeader("Content-Type", "application/json");
  http.addHeader("X-API-Key", config.apiKey);

  String payload;
  if (TESTING) {
    payload = "{\"deviceId\":\"" + jsonEscape(config.deviceId) + "\"}";
  } else {
    payload.reserve(240);
    payload += F("{\"deviceId\":\"");
    payload += jsonEscape(config.deviceId);
    payload += F("\",\"temperatureC\":");
    if (hasTemperature) {
      payload += String(temperatureC, 2);
    } else {
      payload += F("null");
    }
    payload += F(",\"sensorReadEnabled\":");
    payload += runtimeConfig.sensorReadEnabled ? F("true") : F("false");
    payload += F(",\"rssi\":");
    payload += String(WiFi.RSSI());
    payload += F(",\"uptimeSeconds\":");
    payload += String(millis() / 1000UL);
    payload += F("}");
  }

  const int statusCode = http.POST(payload);
  const bool ok = statusCode >= 200 && statusCode < 300;
  const String responseBody = http.getString();

  Serial.print(F("Log POST status: "));
  Serial.println(statusCode);
  if (ok) {
    applyBackendRuntimeConfig(responseBody);
  } else {
    Serial.println(responseBody);
  }

  http.end();
  return ok;
}

bool sampleAndLog() {
  if (!runtimeConfig.sensorReadEnabled) {
    Serial.println(F("Temperature reading skipped by backend config."));
    return postTelemetry(false, 0.0f);
  }

  float temperatureC = 0.0f;
  if (!readTemperatureC(temperatureC)) {
    return postTelemetry(false, 0.0f);
  }

  Serial.print(F("Temperature C: "));
  Serial.println(temperatureC, 2);
  return postTelemetry(true, temperatureC);
}

void enterDeepSleepIfEnabled() {
  if (!runtimeConfig.deepSleepEnabled) {
    return;
  }

  const uint64_t sleepUs = static_cast<uint64_t>(runtimeConfig.deepSleepSeconds) * 1000000ULL;
  Serial.print(F("Entering deep sleep for "));
  Serial.print(runtimeConfig.deepSleepSeconds);
  Serial.println(F(" seconds."));
  Serial.flush();

  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  esp_sleep_enable_timer_wakeup(sleepUs);
  esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);
  esp_deep_sleep_start();
}

}  // namespace

void setup() {
  Serial.begin(9600);
  delay(200);
  Serial.println();
  Serial.println(F("CoolerTemperatureLog ESP32 sensor starting."));

  pinMode(BOOT_BUTTON_PIN, INPUT_PULLUP);
  sensors.begin();
  loadConfig();

  if (TESTING) {
    runtimeConfig.sampleIntervalSeconds = TEST_SAMPLE_INTERVAL_SECONDS;
    Serial.println(F("TESTING mode: posting to coolertemperaturelog.com/api/testingapi every 60s."));
  }

  if (digitalRead(BOOT_BUTTON_PIN) == LOW) {
    Serial.println(F("BOOT pressed at startup. Keep holding for 10 seconds to factory reset."));
  }

  const uint32_t startupMs = millis();
  while (digitalRead(BOOT_BUTTON_PIN) == LOW && millis() - startupMs < RESET_HOLD_MS) {
    checkFactoryResetButton();
    delay(25);
  }

  if (!config.configured) {
    startSetupPortal("Setup is required before this sensor can log readings.");
  }

  if (!connectWiFi()) {
    startSetupPortal("Saved WiFi settings could not connect. Update setup and try again.");
  }

  sampleAndLog();
  enterDeepSleepIfEnabled();
  lastSampleMs = millis();
}

void loop() {
  checkFactoryResetButton();

  const uint32_t intervalMs = runtimeConfig.sampleIntervalSeconds * 1000UL;
  if (millis() - lastSampleMs >= intervalMs) {
    lastSampleMs = millis();
    sampleAndLog();
    enterDeepSleepIfEnabled();
  }

  delay(25);
}
