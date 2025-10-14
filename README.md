# ESP32 Power Meter

Web-based monitor and control UI for PZEM004T v3.0 energy meters on ESP32.  
Supports multi-device dashboards, adding devices, resetting kWh, and Wi-Fi setup via a captive-style page.

---

## ✨ Features

- 📊 Live readings (Voltage, Current, Power, Energy, Frequency, PF) per device
- ➕ Add device addresses from the web UI
- ♻️ Per-device **Reset kWh** button
- 📶 Wi-Fi configuration stored in ESP32 flash (NVS)
- 🔌 AP + STA mode by default (config page is always reachable)

---

## 🚀 Quick Start

1. **Power on** the ESP32.
2. It starts an **Access Point**:
   - **SSID:** `esp32-meter`  
   - **Password:** `meter12345678`  
   - **AP IP:** `http://192.168.4.1`  ← *default SoftAP gateway on ESP32*
3. **Connect** to the AP and open the web UI in a browser.
4. (Optional) Click **Configure WiFi** to save your router’s SSID/Password.  
   The device will attempt to connect as a station and keep the AP running for management.

> If your AP IP is different (e.g., you changed defaults), check the serial logs.

---

## 📡 Wi-Fi Configuration

When the device boots:

- It **reads** Wi-Fi credentials (SSID, PSK) from NVS (flash).
- If **missing or invalid**, it starts the AP:
  - SSID: `esp32-meter`  
  - PSK: `meter12345678`  
  - AP IP: `192.168.4.1`
- If credentials are **present**, it:
  - Keeps the AP active (management),
  - Tries to connect to your router (STA mode).

You can change Wi-Fi creds in the web UI:
- Click **Configure WiFi** → enter **SSID** and **Password** → **Save**.  
- Credentials are saved to flash, and the device attempts to reconnect immediately.

---

## 🔧 Adding / Replacing Devices

> Works with PZEM004T v3.0 over UART/RS-485 (Modbus).

**To add a new device or replace one:**

1. **Disconnect all** existing devices from the ESP32.
2. **Connect only** the new device that you want to assign an address to.
3. Open the web page and click **Add device**.
4. Enter the **address** you want:
   - If you have 1 device and want to add a second → **enter `2`**.
   - If you already have 3 devices and want to **replace the third** → **enter `3`**.
5. Reconnect all devices and **restart** the ESP32.

**Address tips**
- Valid range: **1–248**
- Use **unique addresses** per device on the same bus.
- If a device doesn’t show up, check wiring, power, and termination.

---

## 🌐 HTTP Endpoints (for reference)

- `GET /` – Web UI (served from PROGMEM)
- `GET /data` – Live JSON with all device metrics  
  Example shape:
  ```json
  {
    "devices": [
      {
        "index": 1,
        "addr": 1,
        "voltage": "230.1",
        "current": "0.34",
        "power": "78.2",
        "energy": "1.234",
        "frequency": "50.0",
        "pf": "0.92"
      }
    ]
  }