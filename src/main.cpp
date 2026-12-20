#include <Arduino.h>
#include <ArduinoLog.h>
#include "PZEM004Tv30.h"
#include <HardwareSerial.h>
#include <string.h>

#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <AsyncTCP.h>
#include <ArduinoOTA.h>
#include <Update.h>
#include "PowerJson.h"

#include <Preferences.h>

// PZEM related definitions
#define MAX_DEVS_ADDR 0xF8 // 248
#define MAX_DEVS 3
#define CMD_RIR 0x04
uint8_t sensors[MAX_DEVS];
uint8_t phases[MAX_DEVS];

Preferences prefs;

// AP defaults. ArduinoOTA uses the same password so a LAN client cannot flash
// the meter without it. The web UI upload is unauthenticated, same as the other routes.
static const char *AP_SSID = "esp32-meter";
static const char *AP_PSK = "meter12345678";
static const char *OTA_HOSTNAME = "esp32-meter";

// If the router link stays down this long, force a fresh connection attempt
static const uint32_t WIFI_RETRY_INTERVAL_MS = 15000;

// Wi-Fi state, shared by loop() and the web server task; guarded by wifiMutex
static SemaphoreHandle_t wifiMutex = nullptr;
static bool wifiStaMode = false; // true: router mode (keep retrying), false: own AP
static bool wifiWasConnected = false;
static uint32_t wifiLastAttemptMs = 0;
static String wifiSsid;
static String wifiPsk;

// Create AsyncWebServer object on port 80
AsyncWebServer server(80);

// Web upload and ArduinoOTA share this. loop() skips meter reads while it is set
// so a flash write is not stalled behind the 1 s polling delay.
static bool otaBusy = false;
static bool webOta = false;
static bool otaOk = false;
static uint32_t otaLastChunk = 0;
static uint32_t otaRestartAt = 0;

// Global variables to store sensor data
float voltage[MAX_DEVS] = {0.0};
float current[MAX_DEVS] = {0.0};
float power[MAX_DEVS] = {0.0};
float energy[MAX_DEVS] = {0.0};
float frequency[MAX_DEVS] = {0.0};
float pf[MAX_DEVS] = {0.0};

// A miss used to abort the whole scan, so a meter at address 3 stayed invisible
// while 1 and 2 were unplugged. Keep going, and stop once every slot is filled.
// Same 100 ms window the library uses for a real read, so a slow meter is not skipped.
static const uint16_t kProbeTimeoutMs = 100;

static bool probeAddress(PZEM004Tv30 &pzem, uint8_t addr)
{
    while (Serial2.available())
        Serial2.read();

    // sendCmd8 refuses a slave address above 247 and falls back to the
    // object's address. Point it at 248 before probing the factory address.
    if (addr > 0xF7)
        pzem.init(addr);

    uint8_t response[7];
    pzem.sendCmd8(CMD_RIR, 0x00, 0x01, false, addr);
    if (pzem.recieve(response, 7, kProbeTimeoutMs) != 7)
        return false;
    return response[0] == addr && response[1] == CMD_RIR;
}

static void clearSlot(uint8_t i)
{
    voltage[i] = NAN;
    current[i] = NAN;
    power[i] = NAN;
    energy[i] = NAN;
    frequency[i] = NAN;
    pf[i] = NAN;
    phases[i] = 0;
}

// Phase is stored by meter address, not by scan slot. A later scan still
// finds address 5 first, but the card stays "Phase 2" if that is what was set.
struct SavedPhase
{
    uint8_t addr;
    uint8_t phase;
};
static SavedPhase savedPhases[MAX_DEVS];
static bool phaseMapLoaded = false;

static void loadPhaseMap()
{
    if (phaseMapLoaded)
        return;
    phaseMapLoaded = true;
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        savedPhases[i].addr = 0;
        savedPhases[i].phase = 0;
    }
    if (!prefs.begin("phase", true))
        return;
    prefs.getBytes("map", savedPhases, sizeof(savedPhases));
    prefs.end();
}

static void savePhaseMap()
{
    if (!prefs.begin("phase", false))
    {
        Log.warning("Could not save phase map" CR);
        return;
    }
    prefs.putBytes("map", savedPhases, sizeof(savedPhases));
    prefs.end();
}

static void upsertSavedPhase(uint8_t addr, uint8_t phase)
{
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (savedPhases[i].addr == addr)
        {
            savedPhases[i].phase = phase;
            return;
        }
    }
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (savedPhases[i].addr == 0)
        {
            savedPhases[i].addr = addr;
            savedPhases[i].phase = phase;
            return;
        }
    }
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        bool live = false;
        for (uint8_t s = 0; s < MAX_DEVS; s++)
        {
            if (sensors[s] == savedPhases[i].addr)
                live = true;
        }
        if (!live)
        {
            savedPhases[i].addr = addr;
            savedPhases[i].phase = phase;
            return;
        }
    }
}

static uint8_t takePhase(uint8_t addr)
{
    loadPhaseMap();
    uint8_t want = 0;
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (savedPhases[i].addr == addr)
            want = savedPhases[i].phase;
    }
    bool used[MAX_DEVS + 1] = {};
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (phases[i] >= 1 && phases[i] <= MAX_DEVS)
            used[phases[i]] = true;
    }
    if (want >= 1 && want <= MAX_DEVS && !used[want])
        return want;
    for (uint8_t p = 1; p <= MAX_DEVS; p++)
    {
        if (!used[p])
            return p;
    }
    return 1;
}

static void bindPhase(uint8_t slot)
{
    phases[slot] = takePhase(sensors[slot]);
    upsertSavedPhase(sensors[slot], phases[slot]);
}

bool setDevicePhase(uint8_t addr, uint8_t phase)
{
    if (phase < 1 || phase > MAX_DEVS)
    {
        Log.warning("setDevicePhase: invalid phase=%d" CR, phase);
        return false;
    }
    int slot = -1;
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (sensors[i] == addr)
        {
            slot = i;
            break;
        }
    }
    if (slot < 0)
    {
        Log.warning("setDevicePhase: addr %d is not in sensors[]" CR, addr);
        return false;
    }
    if (phases[slot] == phase)
        return true;

    uint8_t previous = phases[slot];
    for (uint8_t j = 0; j < MAX_DEVS; j++)
    {
        if (j == (uint8_t)slot || !sensors[j] || phases[j] != phase)
            continue;
        if (previous >= 1 && previous <= MAX_DEVS)
            phases[j] = previous;
        else
        {
            phases[j] = 0;
            phases[slot] = phase;
            phases[j] = takePhase(sensors[j]);
        }
        upsertSavedPhase(sensors[j], phases[j]);
    }
    phases[slot] = phase;
    upsertSavedPhase(addr, phase);
    savePhaseMap();
    Log.notice("Address %d is phase %d" CR, addr, phase);
    return true;
}

// 248 is the factory address. It is only used to program a new meter, and
// must not take a dashboard slot once a real address is assigned.
static void forgetFactoryAddress()
{
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (sensors[i] == PZEM_DEFAULT_ADDR)
        {
            sensors[i] = 0;
            clearSlot(i);
        }
    }
}

static bool rememberDevice(uint8_t addr)
{
    if (addr == 0 || addr == PZEM_DEFAULT_ADDR)
        return false;

    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (sensors[i] == addr)
            return true;
    }
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (sensors[i] == 0)
        {
            sensors[i] = addr;
            clearSlot(i);
            bindPhase(i);
            savePhaseMap();
            Log.notice("Tracking device at address %d as phase %d" CR, addr, phases[i]);
            return true;
        }
    }
    Log.warning("No free slot for address %d" CR, addr);
    return false;
}

static void readSlot(PZEM004Tv30 &pzem, uint8_t slot)
{
    pzem.init(sensors[slot]);
    voltage[slot] = pzem.voltage();
    current[slot] = pzem.current();
    power[slot] = pzem.power();
    energy[slot] = pzem.energy();
    frequency[slot] = pzem.frequency();
    pf[slot] = pzem.pf();
}

void search_all_devices()
{
    uint8_t found = 0;
    PZEM004Tv30 pzem(&Serial2);

    loadPhaseMap();
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        sensors[i] = 0;
        clearSlot(i);
    }

    // Publish each hit immediately. The web server is already up, and a full
    // pass of empty addresses takes about 25 s when fewer than 3 meters answer.
    // Stop at 247. Address 248 is the factory address and is not a device to show.
    Log.notice("Scanning meter addresses 1-247" CR);
    for (uint16_t addr = 1; addr <= 0xF7 && found < MAX_DEVS; addr++)
    {
        if (!probeAddress(pzem, (uint8_t)addr))
            continue;
        Log.notice("Found device at address: %d" CR, addr);
        sensors[found] = (uint8_t)addr;
        bindPhase(found);
        readSlot(pzem, found);
        found++;
    }
    savePhaseMap();
    Log.notice("Scan done, %d device(s)" CR, found);
}

// Programs a meter that is still at the factory address (248). The page reads
// sensors[], so the new address has to be stored here or the card never appears.
// A meter already at `addr` will not answer the factory-address write; probe it
// and track it anyway.
bool addPzemDevice(uint8_t addr)
{
    if (addr < 0x01 || addr > 0xF7)
    {
        Log.warning("addPzemDevice: invalid addr=%d" CR, addr);
        return false;
    }

    PZEM004Tv30 pzem(&Serial2);
    if (pzem.setAddress(addr))
    {
        Log.notice("Set new address %d" CR, addr);
        // That meter just left the factory address. Drop the stale slot so the
        // page does not keep a card that will never answer again.
        forgetFactoryAddress();
        return rememberDevice(addr);
    }
    if (probeAddress(pzem, addr))
    {
        Log.notice("Device already at address %d" CR, addr);
        forgetFactoryAddress();
        return rememberDevice(addr);
    }

    Log.error("Failed to set new address %d" CR, addr);
    return false;
}

// Reset PZEM energy for specific device address
bool resetPzemEnergy(uint8_t addr)
{
    bool known = false;
    for (uint8_t i = 0; i < MAX_DEVS; ++i)
    {
        if (sensors[i] == addr)
        {
            known = true;
            break;
        }
    }
    if (!known)
    {
        Log.warning("resetPzemEnergy: addr %d is not in sensors[]", addr);
        return false;
    }
    PZEM004Tv30 pzem(&Serial2, 0);
    pzem.init(addr);
    bool ok = pzem.resetEnergy();
    if (ok)
    {
        Log.notice("resetPzemEnergy: reset done for addr=%d" CR, addr);
        for (uint8_t i = 0; i < MAX_DEVS; ++i)
        {
            if (sensors[i] == addr)
            {
                energy[i] = 0.0f;
                break;
            }
        }
    }
    else
    {
        Log.error("resetPzemEnergy: failed for addr=%d" CR, addr);
    }
    return ok;
}

// ---------------- WiFi helpers ----------------

// NVS helpers
static bool loadWifiCreds(String &outSsid, String &outPsk)
{
    bool ok = false;
    if (prefs.begin("wifi", true))
    {
        outSsid = prefs.getString("ssid", "");
        outPsk = prefs.getString("psk", "");
        ok = (outSsid.length() > 0 && outPsk.length() > 0);
        prefs.end();
    }
    return ok;
}

static bool saveWifiCreds(const String &ssid, const String &psk)
{
    if (!prefs.begin("wifi", false))
        return false;
    prefs.putString("ssid", ssid);
    prefs.putString("psk", psk);
    prefs.end();
    return true;
}

// AP-only mode
static void startAPOnly()
{
    wifiStaMode = false;
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, true);
    WiFi.setHostname(OTA_HOSTNAME);
    WiFi.mode(WIFI_AP);
    bool apok = WiFi.softAP(AP_SSID, AP_PSK);
    Log.notice("SoftAP %s (%s)" CR, apok ? "started" : "failed", AP_SSID);
    Log.notice("AP IP: " CR);
    Log.notice(WiFi.softAPIP());
}

// STA-only connect with timeout (does NOT enable AP)
static bool connectSTAOnly(const char *ssid, const char *psk, uint32_t timeoutMs)
{
    wifiStaMode = true;
    wifiSsid = ssid;
    wifiPsk = psk;
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, true);
    WiFi.setHostname(OTA_HOSTNAME);
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, psk);
    Log.notice("Connecting to SSID: %s" CR, ssid);

    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs)
    {
        delay(500);
        Log.notice(".");
    }
    bool ok = (WiFi.status() == WL_CONNECTED);
    if (ok)
    {
        Log.notice("\nSTA connected. IP: " CR);
        Log.notice(WiFi.localIP());
        // ensure AP is off
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
    }
    else
    {
        Log.warning("\nSTA connect timeout/fail" CR);
    }
    wifiWasConnected = ok;
    wifiLastAttemptMs = millis();
    return ok;
}

// Called from loop(): in router mode, retry forever while the link is down.
// Never starts the AP; that is only decided at boot / during initial setup.
static void maintainWifi()
{
    // Skip this round if /save_wifi is reconfiguring Wi-Fi right now
    if (xSemaphoreTake(wifiMutex, 0) != pdTRUE)
        return;

    if (wifiStaMode)
    {
        bool connected = (WiFi.status() == WL_CONNECTED);
        if (connected != wifiWasConnected)
        {
            wifiWasConnected = connected;
            wifiLastAttemptMs = millis(); // let the core's own auto-reconnect try first
            if (connected)
                Log.notice("WiFi reconnected. IP: %s" CR, WiFi.localIP().toString().c_str());
            else
                Log.warning("WiFi connection lost, reconnecting..." CR);
        }
        else if (!connected && millis() - wifiLastAttemptMs >= WIFI_RETRY_INTERVAL_MS)
        {
            wifiLastAttemptMs = millis();
            Log.notice("Retrying WiFi connection to SSID: %s" CR, wifiSsid.c_str());
            WiFi.disconnect();
            WiFi.begin(wifiSsid.c_str(), wifiPsk.c_str());
        }
    }
    xSemaphoreGive(wifiMutex);
}

#include "index_html.h"

// POST /update, multipart field "firmware". /data is left alone.
static void handleFirmwareUpload(AsyncWebServerRequest *request, const String &filename, size_t index, uint8_t *data, size_t len, bool final)
{
    (void)request;
    if (index == 0)
    {
        if (otaBusy)
            Update.abort();
        otaBusy = true;
        webOta = true;
        otaOk = false;
        otaRestartAt = 0;
        otaLastChunk = millis();
        Log.notice("OTA start: %s" CR, filename.c_str());
        if (!Update.begin(UPDATE_SIZE_UNKNOWN))
        {
            String err = Update.errorString();
            Log.error("OTA begin failed: %s" CR, err.c_str());
            return;
        }
        otaOk = true;
    }

    otaLastChunk = millis();
    if (!otaOk)
        return;

    if (len && Update.write(data, len) != len)
    {
        String err = Update.errorString();
        Log.error("OTA write failed: %s" CR, err.c_str());
        otaOk = false;
        return;
    }

    if (final)
    {
        if (!Update.end(true))
        {
            String err = Update.errorString();
            Log.error("OTA end failed: %s" CR, err.c_str());
            otaOk = false;
        }
        else
        {
            Log.notice("OTA success, %u bytes" CR, (unsigned)(index + len));
        }
    }
}

static void startArduinoOTA()
{
    ArduinoOTA.setHostname(OTA_HOSTNAME);
    ArduinoOTA.setPassword(AP_PSK);
    ArduinoOTA.onStart([]()
                       {
                           otaBusy = true;
                           webOta = false;
                           otaLastChunk = 0;
                           otaRestartAt = 0;
                           Log.notice("ArduinoOTA start" CR); });
    ArduinoOTA.onEnd([]()
                     { Log.notice("ArduinoOTA end" CR); });
    ArduinoOTA.onError([](ota_error_t err)
                       {
                           otaBusy = false;
                           webOta = false;
                           Log.error("ArduinoOTA error %u" CR, (unsigned)err); });
    ArduinoOTA.begin();
    Log.notice("ArduinoOTA ready as %s (password is the AP password)" CR, OTA_HOSTNAME);
}

void setup()
{
    Serial.begin(9600);
    while (!Serial && !Serial.available())
    {
        delay(1000);
    }
    Log.begin(LOG_LEVEL_VERBOSE, &Serial);
    Log.notice("###### Start logger ######" CR);

    wifiMutex = xSemaphoreCreateMutex();

    // ---- Wi-Fi boot logic per new requirements ----
    {
        String ss, ps;
        bool have = loadWifiCreds(ss, ps);
        if (!have)
        {
            Log.warning("No saved WiFi creds. Starting AP-only." CR);
            startAPOnly();
        }
        else
        {
            bool ok = connectSTAOnly(ss.c_str(), ps.c_str(), 60000); // 60s
            if (!ok)
            {
                Log.warning("STA connection failed; switching to AP-only." CR);
                startAPOnly();
            } // else: AP is disabled already in connectSTAOnly()
        }
    }

    // HTTP routes
    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request)
              { request->send_P(200, "text/html", index_html); });

    server.on("/data", HTTP_GET, [](AsyncWebServerRequest *request)
              {
        AsyncResponseStream* res = request->beginResponseStream("application/json");
        PowerJson::writeDevicesJson(*res, sensors, MAX_DEVS, phases, voltage, current, power, energy, frequency, pf);
        request->send(res); });

    server.on("/add_device", HTTP_POST, [](AsyncWebServerRequest *request)
              {
        if (!request->hasParam("id", true)) { request->send(400, "text/plain", "Missing id"); return; }
        String sid = request->getParam("id", true)->value();
        long v = sid.toInt();
        if (v < 1 || v > MAX_DEVS_ADDR) { request->send(400, "text/plain", "Invalid id (1-248)"); return; }
        bool ok = addPzemDevice((uint8_t)v);
        if (!ok) { request->send(400, "text/plain", "Cannot add device"); return; }
        request->send(200, "application/json", "{\"status\":\"ok\"}"); });

    server.on("/reset_energy", HTTP_POST, [](AsyncWebServerRequest *request)
              {
        if (!request->hasParam("addr", true)) { request->send(400, "text/plain", "Missing addr"); return; }
        String saddr = request->getParam("addr", true)->value();
        long v = saddr.toInt();
        if (v < 1 || v > MAX_DEVS_ADDR) { request->send(400, "text/plain", "Invalid addr (1-248)"); return; }
        bool ok = resetPzemEnergy((uint8_t)v);
        if (!ok) { request->send(400, "text/plain", "Reset failed or unknown device"); return; }
        request->send(200, "application/json", "{\"status\":\"ok\"}"); });

    // POST /set_phase  form: addr=<meter>&phase=<1-3>
    server.on("/set_phase", HTTP_POST, [](AsyncWebServerRequest *request)
              {
        if (!request->hasParam("addr", true) || !request->hasParam("phase", true)) {
            request->send(400, "text/plain", "Missing addr or phase"); return;
        }
        long addr = request->getParam("addr", true)->value().toInt();
        long phase = request->getParam("phase", true)->value().toInt();
        if (addr < 1 || addr > 0xF7) { request->send(400, "text/plain", "Invalid addr"); return; }
        if (phase < 1 || phase > MAX_DEVS) { request->send(400, "text/plain", "Invalid phase (1-3)"); return; }
        if (!setDevicePhase((uint8_t)addr, (uint8_t)phase)) {
            request->send(400, "text/plain", "Unknown device"); return;
        }
        request->send(200, "application/json", "{\"status\":\"ok\"}"); });

    // Save WiFi creds: POST /save_wifi  form: ssid=<str>&psk=<str>
    server.on("/save_wifi", HTTP_POST, [](AsyncWebServerRequest *request)
              {
        if (!request->hasParam("ssid", true) || !request->hasParam("psk", true)) {
            request->send(400, "text/plain", "Missing ssid or psk"); return;
        }
        String ss = request->getParam("ssid", true)->value();
        String ps = request->getParam("psk",  true)->value();
        if (ss.isEmpty() || ps.isEmpty()) { request->send(400, "text/plain", "Empty ssid/psk not allowed"); return; }

        if (!saveWifiCreds(ss, ps)) { request->send(500, "text/plain", "Failed to save"); return; }

        // Try connecting to the new network (8s). On failure, return to the AP only if
        // we were being set up through it; otherwise loop() keeps retrying the router.
        xSemaphoreTake(wifiMutex, portMAX_DELAY);
        bool wasStaMode = wifiStaMode;
        bool ok = connectSTAOnly(ss.c_str(), ps.c_str(), 8000);
        if (!ok && !wasStaMode) startAPOnly();
        xSemaphoreGive(wifiMutex);
        if (!ok) {
            request->send(200, "application/json", "{\"status\":\"saved\",\"sta\":\"failed\"}");
        } else {
            // STA-only now
            request->send(200, "application/json", "{\"status\":\"ok\"}");
        } });

    server.on("/update", HTTP_POST,
              [](AsyncWebServerRequest *request)
              {
                  if (!otaBusy)
                  {
                      request->send(400, "text/plain", "No firmware");
                      return;
                  }
                  if (!otaOk || Update.hasError())
                  {
                      String msg = Update.errorString();
                      Update.abort();
                      otaBusy = false;
                      webOta = false;
                      otaOk = false;
                      otaLastChunk = 0;
                      request->send(500, "text/plain", msg.length() ? msg : "Update failed");
                      return;
                  }
                  AsyncWebServerResponse *response = request->beginResponse(200, "text/plain", "OK");
                  response->addHeader("Connection", "close");
                  request->send(response);
                  otaRestartAt = millis() + 800;
              },
              handleFirmwareUpload);

    // Start server
    server.begin();
    startArduinoOTA();

    search_all_devices();
}

void loop()
{
    ArduinoOTA.handle();

    if (otaRestartAt && (int32_t)(millis() - otaRestartAt) >= 0)
        ESP.restart();

    if (otaBusy)
    {
        if (webOta && otaRestartAt == 0 && otaLastChunk && (millis() - otaLastChunk) > 15000)
        {
            Update.abort();
            otaBusy = false;
            webOta = false;
            otaOk = false;
            otaLastChunk = 0;
            Log.warning("OTA timed out, resuming meter reads" CR);
        }
        delay(10);
        return;
    }

    // After the OTA check, so a reconnect never interrupts a firmware upload
    maintainWifi();

    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (sensors[i] == PZEM_DEFAULT_ADDR)
        {
            sensors[i] = 0;
            clearSlot(i);
            continue;
        }
        if (sensors[i] != 0)
        {
            PZEM004Tv30 pzem(&Serial2, 0);
            pzem.init(sensors[i]);
            Log.notice("---- Reading device at address: %d ----" CR, sensors[i]);
            voltage[i] = pzem.voltage();
            current[i] = pzem.current();
            power[i] = pzem.power();
            energy[i] = pzem.energy();
            frequency[i] = pzem.frequency();
            pf[i] = pzem.pf();
            Log.notice("Voltage: %s V" CR, String(voltage[i]).c_str());
            Log.notice("Current: %s A" CR, String(current[i]).c_str());
            Log.notice("Power: %s W" CR, String(power[i]).c_str());
            Log.notice("Energy: %s kWh" CR, String(energy[i]).c_str());
            Log.notice("Frequency: %s Hz" CR, String(frequency[i]).c_str());
            Log.notice("Power Factor: %s" CR, String(pf[i]).c_str());
            Log.notice("------------------------" CR);
            delay(100);
            ArduinoOTA.handle();
        }
    }
    for (uint8_t n = 0; n < 10; n++)
    {
        ArduinoOTA.handle();
        delay(100);
    }
}