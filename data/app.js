let state = { files: [], map: [], button_count: 7 };

const rows = document.getElementById("rows");
const statusEl = document.getElementById("status");
const mdnsLine = document.getElementById("mdnsLine");
const ipLine = document.getElementById("ipLine");
const btLine = document.getElementById("btLine");
const preferredBtLine = document.getElementById("preferredBtLine");
const scanBtBtn = document.getElementById("scanBtBtn");
const btScanStatusEl = document.getElementById("btScanStatus");
const btDeviceListEl = document.getElementById("btDeviceList");

const PREVIEW_STORAGE_KEY = "smartdose_preview_map";
const PREVIEW_FILES = [
  "/audio/paracetamol.wav",
  "/audio/amoxicillin.wav",
  "/audio/vitamin_c.wav",
  "/audio/metformin.wav",
  "/audio/lisinopril.wav",
  "/audio/omeprazole.wav",
  "/audio/atorvastatin.wav"
];

const PREVIEW_BT_DEVICES = [
  { name: "JBL GO 3", address: "AA:BB:CC:11:22:33", speaker_candidate: true, preferred_match: true, rssi: -52 },
  { name: "Sony SRS-XB13", address: "AA:BB:CC:44:55:66", speaker_candidate: true, rssi: -61 },
  { name: "Unknown Device", address: "AA:BB:CC:77:88:99", speaker_candidate: false, rssi: -75 }
];

const isLiveServerPreview = (() => {
  const host = window.location.hostname;
  return window.location.protocol === "file:" || host === "localhost" || host === "127.0.0.1" || host === "::1";
})();

function fileLabel(path) {
  const base = path.split("/").pop() || path;
  return base.replace(/\.[^.]+$/, "").replace(/[_-]+/g, " ");
}

function setStatus(message, isError = false) {
  statusEl.textContent = message;
  statusEl.style.color = isError ? "#a23f33" : "#6f452b";
}

function setBtScanStatus(message, isError = false) {
  if (!btScanStatusEl) {
    return;
  }
  btScanStatusEl.textContent = message;
  btScanStatusEl.style.color = isError ? "#a23f33" : "#6f452b";
}

async function parseErrorMessage(response, fallback) {
  try {
    const maybeJson = await response.json();
    if (maybeJson && maybeJson.error) {
      return maybeJson.error;
    }
  } catch (_ignored) {
    try {
      const maybeText = await response.text();
      if (maybeText) {
        return maybeText;
      }
    } catch (_ignoredText) {
      return fallback;
    }
  }
  return fallback;
}

function createSelect(index) {
  const select = document.createElement("select");
  select.dataset.index = String(index);

  const none = document.createElement("option");
  none.value = "";
  none.textContent = "-- Not Assigned --";
  select.appendChild(none);

  for (const file of state.files) {
    const option = document.createElement("option");
    option.value = file;
    option.textContent = fileLabel(file);
    select.appendChild(option);
  }

  select.value = state.map[index] || "";
  return select;
}

function readPreviewMap(buttonCount) {
  try {
    const raw = localStorage.getItem(PREVIEW_STORAGE_KEY);
    if (!raw) {
      return new Array(buttonCount).fill("");
    }
    const parsed = JSON.parse(raw);
    if (!Array.isArray(parsed)) {
      return new Array(buttonCount).fill("");
    }
    const out = new Array(buttonCount).fill("");
    for (let i = 0; i < buttonCount; i += 1) {
      out[i] = typeof parsed[i] === "string" ? parsed[i] : "";
    }
    return out;
  } catch (_ignored) {
    return new Array(buttonCount).fill("");
  }
}

function savePreviewMap(map) {
  localStorage.setItem(PREVIEW_STORAGE_KEY, JSON.stringify(map));
}

function buildPreviewState() {
  const buttonCount = 7;
  const map = readPreviewMap(buttonCount);
  return {
    files: PREVIEW_FILES.slice(),
    map,
    button_count: buttonCount,
    mdns_url: "http://smartdose.local",
    mdns_ready: false,
    ip: "192.168.4.1",
    bluetooth_name: "Smartdose",
    bluetooth_ready: false,
    bluetooth_scan_supported: false,
    preferred_speaker_name: "JBL GO 3",
    preferred_speaker_address: ""
  };
}

function updateConnectionLabels() {
  const mdnsUrl = state.mdns_url || "";
  const mdnsReady = Boolean(state.mdns_ready);

  if (isLiveServerPreview) {
    mdnsLine.textContent = `Preview mode (Go Live): ESP API is not connected`;
    ipLine.textContent = `Use real device URL: ${mdnsUrl || "http://smartdose.local"}`;
    btLine.textContent = `Bluetooth: preview list only`;
    preferredBtLine.textContent = `Preferred speaker (hardwired): ${state.preferred_speaker_name || "not set"}`;
    return;
  }

  mdnsLine.textContent = mdnsReady
    ? `Local name: ${mdnsUrl} (same network only)`
    : "Local name unavailable, use IP below";
  ipLine.textContent = `Device IP: ${state.ip || "unknown"}`;
  btLine.textContent = state.bluetooth_scan_supported
    ? "Bluetooth: scan-only mode (speaker discovery)"
    : state.bluetooth_name
      ? `Bluetooth A2DP source: ${state.bluetooth_name} (${state.bluetooth_ready ? "connected" : "searching for speaker"})`
      : "Bluetooth: not available";
  if (state.preferred_speaker_address) {
    preferredBtLine.textContent = `Preferred speaker (hardwired): ${state.preferred_speaker_address}`;
  } else {
    preferredBtLine.textContent = `Preferred speaker (hardwired): ${state.preferred_speaker_name || "not set"}`;
  }
}

function renderBtDevices(devices) {
  if (!btDeviceListEl) {
    return;
  }

  btDeviceListEl.innerHTML = "";
  if (!Array.isArray(devices) || devices.length === 0) {
    const emptyItem = document.createElement("li");
    emptyItem.className = "bt-device-item";
    emptyItem.textContent = "No nearby Bluetooth devices found.";
    btDeviceListEl.appendChild(emptyItem);
    return;
  }

  const sorted = [...devices].sort((left, right) => {
    const leftPreferred = left && left.preferred_match ? 1 : 0;
    const rightPreferred = right && right.preferred_match ? 1 : 0;
    if (rightPreferred !== leftPreferred) {
      return rightPreferred - leftPreferred;
    }
    const leftSpeaker = left && left.speaker_candidate ? 1 : 0;
    const rightSpeaker = right && right.speaker_candidate ? 1 : 0;
    return rightSpeaker - leftSpeaker;
  });

  sorted.forEach((device) => {
    const item = document.createElement("li");
    item.className = "bt-device-item";

    const title = document.createElement("div");
    title.className = "bt-device-title";
    title.textContent = device.name || "Unnamed device";
    item.appendChild(title);

    if (device.preferred_match) {
      const preferredBadge = document.createElement("span");
      preferredBadge.className = "bt-preferred-badge";
      preferredBadge.textContent = "Preferred Target";
      item.appendChild(preferredBadge);
    }

    if (device.speaker_candidate) {
      const badge = document.createElement("span");
      badge.className = "bt-speaker-badge";
      badge.textContent = "Speaker Candidate";
      item.appendChild(badge);
    }

    const meta = document.createElement("div");
    meta.className = "bt-device-meta";
    const rssiText = typeof device.rssi === "number" ? ` RSSI ${device.rssi} dBm` : "";
    meta.textContent = `${device.address || "unknown"}${rssiText}`;
    item.appendChild(meta);

    btDeviceListEl.appendChild(item);
  });
}

async function scanBluetoothDevices() {
  if (isLiveServerPreview) {
    renderBtDevices(PREVIEW_BT_DEVICES);
    setBtScanStatus("Preview mode: showing sample Bluetooth devices.");
    return;
  }

  if (!state.bluetooth_scan_supported) {
    setBtScanStatus("Bluetooth scanning is disabled in firmware.", true);
    return;
  }

  setBtScanStatus("Scanning nearby Bluetooth devices...");
  if (scanBtBtn) {
    scanBtBtn.disabled = true;
  }

  try {
    const response = await fetch("/api/bluetooth/scan", { method: "POST" });
    if (!response.ok) {
      throw new Error(await parseErrorMessage(response, "Bluetooth scan failed"));
    }
    const payload = await response.json();
    const devices = Array.isArray(payload.devices) ? payload.devices : [];
    renderBtDevices(devices);
    setBtScanStatus(`Scan complete: ${devices.length} device(s) found.`);
  } catch (error) {
    setBtScanStatus(error.message || "Bluetooth scan failed", true);
  } finally {
    if (scanBtBtn) {
      scanBtBtn.disabled = false;
    }
  }
}

async function playPath(path, buttonLabel) {
  if (isLiveServerPreview) {
    setStatus(`Preview mode: simulated playback for ${buttonLabel}`);
    return;
  }

  const response = await fetch(`/api/play?path=${encodeURIComponent(path)}`, {
    method: "POST"
  });
  if (!response.ok) {
    const errorMessage = await parseErrorMessage(response, "Preview failed");
    throw new Error(errorMessage);
  }
}

function render() {
  rows.innerHTML = "";
  const buttonCount = Number(state.button_count || 7);

  for (let i = 0; i < buttonCount; i += 1) {
    const tr = document.createElement("tr");

    const buttonCell = document.createElement("td");
    buttonCell.textContent = `Button ${i + 1}`;
    tr.appendChild(buttonCell);

    const selectCell = document.createElement("td");
    selectCell.appendChild(createSelect(i));
    tr.appendChild(selectCell);

    const previewCell = document.createElement("td");
    const previewBtn = document.createElement("button");
    previewBtn.type = "button";
    previewBtn.textContent = "Play";
    previewBtn.addEventListener("click", async () => {
      const select = tr.querySelector("select");
      const selectedPath = select ? select.value : "";
      if (!selectedPath) {
        setStatus(`Button ${i + 1}: no file selected`, true);
        return;
      }

      try {
        await playPath(selectedPath, `Button ${i + 1}`);
        setStatus(`Playing Button ${i + 1}`);
      } catch (error) {
        setStatus(`Button ${i + 1}: ${error.message || "Preview failed"}`, true);
      }
    });
    previewCell.appendChild(previewBtn);
    tr.appendChild(previewCell);

    rows.appendChild(tr);
  }
}

async function loadState() {
  if (isLiveServerPreview) {
    state = buildPreviewState();
    updateConnectionLabels();
    render();
    renderBtDevices(PREVIEW_BT_DEVICES);
    setBtScanStatus("Preview mode: sample Bluetooth scan results.");
    setStatus("Go Live preview mode active. Mapping is saved in this browser.");
    return;
  }

  const response = await fetch("/api/state");
  if (!response.ok) {
    throw new Error("Failed to load state");
  }
  state = await response.json();
  updateConnectionLabels();
  render();
  renderBtDevices([]);
  if (state.bluetooth_scan_supported) {
    setBtScanStatus("Tap scan to detect nearby Bluetooth speakers.");
  } else {
    setBtScanStatus("Bluetooth scan is off. A2DP auto-connect is active.");
  }

  if (scanBtBtn) {
    scanBtBtn.disabled = !state.bluetooth_scan_supported;
  }
}

async function saveMapping() {
  const map = [];
  rows.querySelectorAll("select").forEach((select) => {
    map[Number(select.dataset.index)] = select.value;
  });

  if (isLiveServerPreview) {
    savePreviewMap(map);
    state.map = map;
    setStatus("Preview mapping saved in browser.");
    return;
  }

  const response = await fetch("/api/config", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ map })
  });
  if (!response.ok) {
    throw new Error(await parseErrorMessage(response, "Save failed"));
  }
  setStatus("Mapping saved.");
}

async function rescanFiles() {
  if (isLiveServerPreview) {
    state = buildPreviewState();
    updateConnectionLabels();
    render();
    setStatus("Preview file list refreshed.");
    return;
  }

  const response = await fetch("/api/rescan", { method: "POST" });
  if (!response.ok) {
    throw new Error(await parseErrorMessage(response, "Rescan failed"));
  }
  await loadState();
  setStatus("Audio file list updated.");
}

document.getElementById("saveBtn").addEventListener("click", async () => {
  try {
    await saveMapping();
  } catch (error) {
    setStatus(error.message || "Save failed", true);
  }
});

document.getElementById("rescanBtn").addEventListener("click", async () => {
  try {
    await rescanFiles();
  } catch (error) {
    setStatus(error.message || "Rescan failed", true);
  }
});

if (scanBtBtn) {
  scanBtBtn.addEventListener("click", async () => {
    await scanBluetoothDevices();
  });
}

loadState().catch((error) => {
  setStatus(error.message || "Failed to load", true);
});
