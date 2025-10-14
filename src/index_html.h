const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE HTML>
<html>

<head>
    <title>ESP32 Power Monitor</title>
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <link rel="stylesheet" href="https://cdnjs.cloudflare.com/ajax/libs/font-awesome/6.0.0/css/all.min.css">
    <style>
        body {
            font-family: Arial, sans-serif;
            margin: 0;
            padding: 20px;
            background-color: #f0f0f0;
        }

        .topbar {
            max-width: 1200px;
            margin: 0 auto 20px;
            display: flex;
            align-items: center;
            gap: 12px;
            justify-content: space-between;
        }

        .btn {
            background: #2c3e50;
            color: #fff;
            border: none;
            padding: 10px 14px;
            border-radius: 8px;
            cursor: pointer;
            font-weight: 600;
        }

        .btn:hover {
            filter: brightness(1.05);
        }

        .btn.secondary {
            background: #95a5a6;
        }

        h1 {
            margin: 0;
            color: #2c3e50;
            font-size: 24px;
            display: flex;
            align-items: center;
            gap: 10px;
        }

        .grid {
            display: grid;
            grid-template-columns: repeat(auto-fit, minmax(300px, 1fr));
            gap: 20px;
            max-width: 1200px;
            margin: 0 auto;
        }

        .card {
            background: #fff;
            border-radius: 15px;
            padding: 25px;
            box-shadow: 0 4px 8px rgba(0, 0, 0, 0.1);
            display: flex;
            align-items: center;
            text-align: left;
        }

        .icon {
            font-size: 40px;
            margin-right: 25px;
            min-width: 50px;
            text-align: center;
        }

        .content {
            display: flex;
            flex-direction: column;
        }

        .label {
            font-size: 16px;
            color: #7f8c8d;
            margin-bottom: 5px;
            font-weight: bold;
        }

        .value {
            font-size: 24px;
            color: #2c3e50;
            display: flex;
            align-items: baseline;
        }

        .unit {
            font-size: 16px;
            color: #95a5a6;
            margin-left: 5px;
        }

        .fa-bolt {
            color: #f1c40f;
        }

        .fa-exchange-alt {
            color: #3498db;
        }

        .fa-plug {
            color: #e74c3c;
        }

        .fa-chart-line {
            color: #2ecc71;
        }

        .fa-wave-square {
            color: #9b59b6;
        }

        .fa-percent {
            color: #e67e22;
        }

        /* vertical device list */
        #devices-grid {
            display: flex;
            flex-direction: column;
            gap: 20px;
            max-width: 900px;
            margin: 0 auto;
        }

        .device-block {
            background: #fff;
            border-radius: 12px;
            box-shadow: 0 4px 8px rgba(0, 0, 0, 0.1);
            padding: 20px;
        }

        .device-header h2 {
            margin: 0 0 10px 0;
            color: #2c3e50;
            font-size: 18px;
        }

        .metrics {
            display: flex;
            flex-direction: column;
            gap: 8px;
        }

        .metric {
            display: flex;
            align-items: center;
            font-size: 16px;
            color: #2c3e50;
        }

        .metric .icon {
            font-size: 20px;
            min-width: 24px;
            margin-right: 8px;
        }

        .metric .label {
            width: 150px;
            margin: 0 8px 0 0;
            color: #7f8c8d;
            font-weight: bold;
            font-size: 15px;
        }

        .device-header .btn {
            padding: 8px 12px;
            font-size: 14px;
        }

        /* Modal */
        .modal-backdrop {
            position: fixed;
            inset: 0;
            background: rgba(0, 0, 0, 0.45);
            display: none;
            align-items: center;
            justify-content: center;
            z-index: 2000;
            /* ensure on top */
        }

        .modal {
            background: #fff;
            width: 90%;
            max-width: 420px;
            border-radius: 12px;
            box-shadow: 0 10px 24px rgba(0, 0, 0, .2);
        }

        .modal-header {
            padding: 16px 20px;
            border-bottom: 1px solid #eee;
            font-weight: 700;
            color: #2c3e50;
        }

        .modal-body {
            padding: 18px 20px;
        }

        .modal-actions {
            padding: 14px 20px;
            display: flex;
            gap: 10px;
            justify-content: flex-end;
            border-top: 1px solid #eee;
        }

        .input-row {
            display: flex;
            flex-direction: column;
            gap: 6px;
        }

        .input-row label {
            font-weight: 600;
            color: #34495e;
        }

        .input-row input {
            padding: 10px 12px;
            border: 1px solid #dcdcdc;
            border-radius: 8px;
            font-size: 16px;
            outline: none;
            background: #fff;
        }

        .hint {
            color: #7f8c8d;
            font-size: 13px;
            margin-top: 6px;
        }

        .toast {
            position: fixed;
            bottom: 18px;
            right: 18px;
            background: #2ecc71;
            color: #fff;
            padding: 10px 14px;
            border-radius: 8px;
            display: none;
            z-index: 1000;
        }

        .toast.error {
            background: #e74c3c;
        }
    </style>

    <script>
        function qs(id) { return document.getElementById(id); }

        function openAddDevice() { qs('add-modal-backdrop').style.display = 'flex'; qs('device-id').value = ''; setTimeout(() => qs('device-id').focus(), 50); }
        function closeAddDevice() { qs('add-modal-backdrop').style.display = 'none'; }

        async function saveDevice() {
            const v = qs('device-id').value.trim(); const idNum = Number(v);
            if (!v || !Number.isInteger(idNum) || idNum < 1 || idNum > 248) { showToast('Please enter an integer ID between 1 and 248', true); return; }
            try {
                const body = new URLSearchParams({ id: String(idNum) }).toString();
                const res = await fetch('/add_device', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
                if (!res.ok) { showToast('Failed: ' + await res.text(), true); return; }
                showToast('Device ' + idNum + ' added'); closeAddDevice();
            } catch (e) { showToast('Network error', true); }
        }

        function showToast(msg, isErr) { const t = qs('toast'); t.textContent = msg; t.className = isErr ? 'toast error' : 'toast'; t.style.display = 'block'; setTimeout(() => t.style.display = 'none', 2000); }

        async function resetKwh(addr) {
            const btn = document.getElementById(`reset-btn-${addr}`);
            if (btn) { btn.disabled = true; btn.innerHTML = '<i class="fa fa-rotate"></i> Resetting...'; }
            try {
                const body = new URLSearchParams({ addr: String(addr) }).toString();
                const res = await fetch('/reset_energy', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
                if (!res.ok) { showToast('Reset failed: ' + await res.text(), true); } else { showToast('kWh reset for addr ' + addr); }
            } catch (e) { showToast('Network error', true); }
            finally { if (btn) { btn.disabled = false; btn.innerHTML = '<i class="fa fa-rotate"></i> Reset kWh'; } setTimeout(updateData, 300); }
        }

        function deviceCardTpl(d) {
            const i = d.index; const addr = d.addr ?? i;
            return `
        <div class="device-block" id="dev-${i}">
          <div class="device-header" style="display:flex;align-items:center;justify-content:space-between;gap:8px;">
            <h2 style="margin:0">Phase #${i}${addr !== undefined ? ` (addr ${addr})` : ''}</h2>
            <button class="btn" onclick="resetKwh(${addr})" id="reset-btn-${addr}">
              <i class="fa fa-rotate"></i> Reset kWh
            </button>
          </div>
          <div class="metrics">
            <div class="metric"><i class="fas fa-bolt icon"></i><span class="label">Voltage:</span> <span id="voltage-${i}">--</span></div>
            <div class="metric"><i class="fas fa-exchange-alt icon"></i><span class="label">Current:</span> <span id="current-${i}">--</span></div>
            <div class="metric"><i class="fas fa-plug icon"></i><span class="label">Power:</span> <span id="power-${i}">--</span></div>
            <div class="metric"><i class="fas fa-chart-line icon"></i><span class="label">Energy:</span> <span id="energy-${i}">--</span></div>
            <div class="metric"><i class="fas fa-wave-square icon"></i><span class="label">Frequency:</span> <span id="frequency-${i}">--</span></div>
            <div class="metric"><i class="fas fa-percent icon"></i><span class="label">Power Factor:</span> <span id="pf-${i}">--</span></div>
          </div>
        </div>`;
        }

        function renderAndUpdate(devices) {
            const grid = document.getElementById('devices-grid');
            devices.forEach(d => { const i = d.index; if (!document.getElementById(`dev-${i}`)) grid.insertAdjacentHTML('beforeend', deviceCardTpl(d)); });
            devices.forEach(d => {
                const i = d.index;
                const set = (id, val, unit) => { const el = document.getElementById(`${id}-${i}`); if (!el) return; const v = (val === undefined || val === null) ? '--' : String(val); el.innerHTML = unit ? `${v}<span class="unit">${unit}</span>` : v; };
                set('voltage', d.voltage, 'V'); set('current', d.current, 'A'); set('power', d.power, 'W');
                set('energy', d.energy, 'kWh'); set('frequency', d.frequency, 'Hz'); set('pf', d.pf, '');
            });
        }

        async function updateData() {
            try {
                const res = await fetch('/data', { cache: 'no-store' });
                if (!res.ok) return;
                const data = await res.json();
                if (Array.isArray(data.devices)) renderAndUpdate(data.devices);
                else renderAndUpdate([{ index: 1, addr: 1, voltage: data.voltage, current: data.current, power: data.power, energy: data.energy, frequency: data.frequency, pf: data.pf }]);
            } catch (e) { /* ignore */ }
        }

        /* WiFi modal controls */
        function openWifiModal() { qs('wifi-modal-backdrop').style.display = 'flex'; setTimeout(() => qs('wifi-ssid').focus(), 50); }
        function closeWifiModal() { qs('wifi-modal-backdrop').style.display = 'none'; }
        async function saveWifi() {
            const ssid = qs('wifi-ssid').value.trim(); const psk = qs('wifi-psk').value.trim();
            if (!ssid || !psk) { showToast('SSID and password are required', true); return; }
            try {
                const body = new URLSearchParams({ ssid, psk }).toString();
                const res = await fetch('/save_wifi', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
                if (!res.ok) { showToast('Save failed: ' + await res.text(), true); return; }
                const json = await res.json().catch(() => ({}));
                if (json.sta === 'failed') showToast('Saved, but STA connect failed. AP still available.', true);
                else showToast('WiFi saved. Connecting…');
                closeWifiModal();
                setTimeout(() => location.reload(), 2000);
            } catch (e) { showToast('Network error', true); }
        }

        setInterval(updateData, 2000);
        window.onload = updateData;
    </script>
</head>

<body>
    <div class="topbar">
        <h1><i class="fas fa-plug"></i> ESP32 Power Monitor</h1>
        <div style="display:flex; gap:10px">
            <button class="btn" onclick="openWifiModal()"><i class="fa fa-wifi"></i> Configure WiFi</button>
            <button class="btn" onclick="openAddDevice()"><i class="fa fa-plus"></i> Add device</button>
        </div>
    </div>

    <div id="devices-grid"></div>

    <!-- Add Device Modal -->
    <div class="modal-backdrop" id="add-modal-backdrop">
        <div class="modal" role="dialog" aria-modal="true" aria-labelledby="add-title">
            <div class="modal-header" id="add-title">Add device</div>
            <div class="modal-body">
                <div class="input-row">
                    <label for="device-id">Device address (1-248)</label>
                    <input id="device-id" type="number" min="1" max="248" inputmode="numeric" placeholder="e.g. 5">
                    <div class="hint">Enter PZEM address to add</div>
                </div>
            </div>
            <div class="modal-actions">
                <button class="btn secondary" onclick="closeAddDevice()">Cancel</button>
                <button class="btn" onclick="saveDevice()"><i class="fa fa-save"></i> Save</button>
            </div>
        </div>
    </div>

    <!-- Configure WiFi Modal (TOP-LEVEL, not nested) -->
    <div class="modal-backdrop" id="wifi-modal-backdrop">
        <div class="modal" role="dialog" aria-modal="true" aria-labelledby="wifi-title">
            <div class="modal-header" id="wifi-title">Configure WiFi</div>
            <div class="modal-body">
                <div class="input-row">
                    <label for="wifi-ssid">SSID</label>
                    <input id="wifi-ssid" type="text" placeholder="Your WiFi name" maxlength="64">
                </div>
                <div class="input-row">
                    <label for="wifi-psk">Password</label>
                    <input id="wifi-psk" type="password" placeholder="Your WiFi password" maxlength="64">
                    <div class="hint">AP fallback is always available as <b>esp32-meter</b> / <b>meter12345678</b></div>
                </div>
            </div>
            <div class="modal-actions">
                <button class="btn secondary" onclick="closeWifiModal()">Cancel</button>
                <button class="btn" onclick="saveWifi()"><i class="fa fa-save"></i> Save</button>
            </div>
        </div>
    </div>

    <div class="toast" id="toast"></div>
</body>

</html>
)rawliteral";
