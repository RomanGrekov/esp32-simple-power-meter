#include <Arduino.h>
#include <ArduinoLog.h>
#include "PZEM004Tv30.h"
#include <HardwareSerial.h>
#include <string.h>

#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <AsyncTCP.h>
#include "PowerJson.h"

#include <Preferences.h>

// PZEM related definitions
#define MAX_DEVS_ADDR 0xf8 // in decimal 248
#define MAX_DEVS 3
#define CMD_RIR 0X04
uint8_t sensors[MAX_DEVS];

Preferences prefs;

// AP defaults
static const char *AP_SSID = "esp32-meter";
static const char *AP_PSK = "meter12345678";

// Create AsyncWebServer object on port 80
AsyncWebServer server(80);

// Global variables to store sensor data
float voltage[MAX_DEVS] = {0.0};
float current[MAX_DEVS] = {0.0};
float power[MAX_DEVS] = {0.0};
float energy[MAX_DEVS] = {0.0};
float frequency[MAX_DEVS] = {0.0};
float pf[MAX_DEVS] = {0.0};

uint8_t search_for_device(uint8_t offset = 0, bool stop_on_first = false)
{
    // Uncomment to reset the energy counter
    // pzem.resetEnergy();

    PZEM004Tv30 pzem(&Serial2);
    uint8_t response[7];
    for (uint8_t addr = (offset + 1); addr <= MAX_DEVS_ADDR; addr++)
    {
        Log.notice("Trying address: %d" CR, addr);
        //  Init pzem
        pzem.sendCmd8(CMD_RIR, 0x00, 0x01, false, addr);
        if (pzem.recieve(response, 7) != 7)
        { // Something went wrong
            if (stop_on_first == true)
                return 0;
            delay(100);
            continue;
        }
        else
        {
            Log.notice("Found device at address: %d" CR, addr);
            return addr;
        }
        delay(10);
    }
    return 0;
}

void search_all_devices()
{

    uint8_t dev_index = 0;
    for (uint8_t addr = 1; addr <= MAX_DEVS_ADDR; addr++)
    {
        addr = search_for_device(addr - 1, true); // need -1 because function adds +1
        if (addr == 0)
            break;
        sensors[dev_index] = addr;
        if (dev_index >= MAX_DEVS - 1)
            break;
        dev_index++;
    }
}

// Simple helper: add device address to sensors[] if valid and not duplicate
bool addPzemDevice(uint8_t addr)
{
    PZEM004Tv30 pzem(&Serial2);
    bool res;
    if (addr == 0 || addr > MAX_DEVS_ADDR)
    {
        Log.warning("addPzemDevice: invalid addr=%d" CR, addr);
        return false;
    }
    res = pzem.setAddress(addr);
    if (res)
    {
        Log.notice("Set new address %d" CR, addr);
        return true;
    }
    else
    {
        Log.error("Failed to set new address %d" CR, addr);
        return false;
    }
    return true;
}

// Reset PZEM energy for specific device address
bool resetPzemEnergy(uint8_t addr)
{
    // Optional: verify this addr is in sensors[] (so we only reset known devices)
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
        // You may still proceed if the bus is shared and you trust the addr:
        // return false to require known devices
        return false;
    }

    PZEM004Tv30 pzem(&Serial2, 0);
    pzem.init(addr);
    bool ok = pzem.resetEnergy();
    if (ok)
    {
        Log.notice("resetPzemEnergy: reset done for addr=%d" CR, addr);
        // Optionally zero our cached value immediately so UI updates right away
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

static void startSoftAP()
{
    WiFi.mode(WIFI_AP_STA); // keep AP available even if STA connects later
    bool apok = WiFi.softAP(AP_SSID, AP_PSK);
    Log.notice("SoftAP %s (%s)" CR, apok ? "started" : "failed", AP_SSID);
    Log.notice("AP IP: " CR);
    Log.notice(WiFi.softAPIP());
}

static bool connectSTA(const char *ssid, const char *psk, uint32_t timeoutMs = 15000)
{
    WiFi.mode(WIFI_AP_STA); // AP+STA to keep portal accessible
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
    }
    else
    {
        Log.warning("\nSTA connect timeout/fail" CR);
    }
    return ok;
}

#include "index_html.h"

void setup()
{
    /*
        Setup logger
    */
    Serial.begin(9600);
    while (!Serial && !Serial.available())
    {
        delay(1000);
    }
    Log.begin(LOG_LEVEL_VERBOSE, &Serial);
    Log.notice("###### Start logger ######" CR);

    // Connect to WiFi
    String ss, ps;
    bool have = loadWifiCreds(ss, ps);
    if (!have)
    {
        Log.warning("No saved WiFi creds. Starting AP only." CR);
        startSoftAP();
    }
    else
    {
        // Try STA, but keep AP active as management portal
        startSoftAP();
        bool ok = connectSTA(ss.c_str(), ps.c_str(), 15000);
        if (!ok)
        {
            Log.warning("STA connection failed; AP remains available." CR);
        }
    }

    server.on("/", HTTP_GET, [](AsyncWebServerRequest *request)
              {
                  request->send_P(200, "text/html", index_html); // no processor
              });

    // Route for JSON data (streamed; no huge String allocations)
    server.on("/data", HTTP_GET, [](AsyncWebServerRequest *request)
              {
        AsyncResponseStream* res = request->beginResponseStream("application/json");
        PowerJson::writeDevicesJson(
        *res,
        sensors, MAX_DEVS,
        voltage, current, power, energy, frequency, pf
        );
        request->send(res); });

    // New: Add device endpoint (POST x-www-form-urlencoded: id=<int>)
    server.on("/add_device", HTTP_POST, [](AsyncWebServerRequest *request)
              {
        if (!request->hasParam("id", true)) {
            request->send(400, "text/plain", "Missing id");
            return;
        }
        String sid = request->getParam("id", true)->value();
        long v = sid.toInt();
        if (v < 1 || v > MAX_DEVS_ADDR) {
            request->send(400, "text/plain", "Invalid id (1-248)");
            return;
        }
        bool ok = addPzemDevice((uint8_t)v);
        if (!ok) {
            request->send(400, "text/plain", "Cannot add device");
            return;
        }
        request->send(200, "application/json", "{\"status\":\"ok\"}"); });

    // Reset energy endpoint: POST /reset_energy with form: addr=<1..248>
    server.on("/reset_energy", HTTP_POST, [](AsyncWebServerRequest *request)
              {
        if (!request->hasParam("addr", true)) {
            request->send(400, "text/plain", "Missing addr");
            return;
        }
        String saddr = request->getParam("addr", true)->value();
        long v = saddr.toInt();
        if (v < 1 || v > MAX_DEVS_ADDR) {
            request->send(400, "text/plain", "Invalid addr (1-248)");
            return;
        }
        bool ok = resetPzemEnergy((uint8_t)v);
        if (!ok) {
            request->send(400, "text/plain", "Reset failed or unknown device");
            return;
        }
        request->send(200, "application/json", "{\"status\":\"ok\"}"); });

    // Save WiFi creds: POST /save_wifi  form: ssid=<str>&psk=<str>
    server.on("/save_wifi", HTTP_POST, [](AsyncWebServerRequest *request)
              {
        if (!request->hasParam("ssid", true) || !request->hasParam("psk", true)) {
            request->send(400, "text/plain", "Missing ssid or psk");
            return;
        }
        String ss = request->getParam("ssid", true)->value();
        String ps = request->getParam("psk",  true)->value();
        if (ss.isEmpty() || ps.isEmpty()) {
            request->send(400, "text/plain", "Empty ssid/psk not allowed");
            return;
        }
        if (!saveWifiCreds(ss, ps)) {
            request->send(500, "text/plain", "Failed to save");
            return;
        }

        // Try reconnecting right away (non-blocking for long)
        WiFi.disconnect(true, false);
        delay(100);
        bool ok = connectSTA(ss.c_str(), ps.c_str(), 8000);
        // AP stays active either way

        request->send(200, "application/json", ok ? "{\"status\":\"ok\"}" : "{\"status\":\"saved\",\"sta\":\"failed\"}"); });

    // Start server
    server.begin();

    search_all_devices();
}

void loop()
{
    for (uint8_t i = 0; i < MAX_DEVS; i++)
    {
        if (sensors[i] != 0)
        {
            PZEM004Tv30 pzem(&Serial2, 0);
            pzem.init(sensors[i]);
            Log.notice("---- Reading device at address: %d ----" CR, sensors[i]);
            // Read data from the PZEM sensor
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
        }
    }
    delay(1000);
}