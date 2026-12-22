// Global state
let logAutoScroll = true;
let currentSection = 'bridge';
let otaApiKey = null; // Store OTA API key

// Navigation functions
function switchSection(sectionId) {
  // Hide all sections
  document.querySelectorAll('.section-content').forEach(section => {
    section.classList.remove('active');
  });
  
  // Show selected section
  const targetSection = document.getElementById(sectionId + '-section');
  if (targetSection) {
    targetSection.classList.add('active');
  }
  
  // Update desktop menu items
  document.querySelectorAll('.menu-item').forEach(item => {
    item.classList.remove('active');
  });
  
  // Update mobile menu items
  document.querySelectorAll('.mobile-menu-item').forEach(item => {
    item.classList.remove('active');
  });
  
  // Set active menu item (both desktop and mobile)
  const targetMenuItem = document.querySelector(`.menu-item[data-section="${sectionId}"]`);
  const targetMobileMenuItem = document.querySelector(`.mobile-menu-item[data-section="${sectionId}"]`);
  
  if (targetMenuItem) {
    targetMenuItem.classList.add('active');
  }
  if (targetMobileMenuItem) {
    targetMobileMenuItem.classList.add('active');
  }
  
  currentSection = sectionId;
  
  // Close mobile menu
  closeMobileMenu();
}

function toggleMobileMenu() {
  const mobileMenu = document.getElementById('mobile-menu');
  const menuToggle = document.getElementById('menu-toggle');
  
  if (mobileMenu && menuToggle) {
    mobileMenu.classList.toggle('show');
    menuToggle.classList.toggle('active');
    
    // Prevent body scroll when menu is open
    if (mobileMenu.classList.contains('show')) {
      document.body.style.overflow = 'hidden';
    } else {
      document.body.style.overflow = '';
    }
  }
}

function closeMobileMenu() {
  const mobileMenu = document.getElementById('mobile-menu');
  const menuToggle = document.getElementById('menu-toggle');
  
  if (mobileMenu && menuToggle) {
    mobileMenu.classList.remove('show');
    menuToggle.classList.remove('active');
    document.body.style.overflow = '';
  }
}

function initNavigation() {
  // Add click handlers for desktop menu items
  document.querySelectorAll('.menu-item').forEach(item => {
    item.addEventListener('click', () => {
      const sectionId = item.dataset.section;
      switchSection(sectionId);
    });
  });
  
  // Add click handlers for mobile menu items
  document.querySelectorAll('.mobile-menu-item').forEach(item => {
    item.addEventListener('click', () => {
      const sectionId = item.dataset.section;
      switchSection(sectionId);
    });
  });
  
  // Add click handler for mobile menu toggle
  const menuToggle = document.getElementById('menu-toggle');
  if (menuToggle) {
    menuToggle.addEventListener('click', toggleMobileMenu);
  }
  
  // Close mobile menu when clicking on overlay
  document.addEventListener('click', (e) => {
    const mobileMenu = document.getElementById('mobile-menu');
    const mobileMenuContent = mobileMenu ? mobileMenu.querySelector('.mobile-menu-content') : null;
    const menuToggle = document.getElementById('menu-toggle');
    
    if (mobileMenu && menuToggle && 
        mobileMenu.classList.contains('show') &&
        !menuToggle.contains(e.target)) {
      
      // If clicking on the overlay (not the content), close the menu
      if (e.target === mobileMenu || (!mobileMenuContent || !mobileMenuContent.contains(e.target))) {
        closeMobileMenu();
      }
    }
  });
  
  // Initialize with the Bridge section active
  switchSection('bridge');
}

// Node name editing functions
function startEditingNodeName(nameElement) {
  const container = nameElement.closest('.node-name-container');
  const input = container.querySelector('.node-name-input');
  const editButtons = container.querySelector('.edit-buttons');
  
  // Hide the name span and show input + buttons
  nameElement.hidden = true;
  input.hidden = false;
  editButtons.hidden = false;

  // Focus and select the input text
  input.focus();
  input.select();
  
  // Add keydown handler for Enter/Escape
  input.addEventListener('keydown', handleEditKeydown);
}

function handleEditKeydown(e) {
  if (e.key === 'Enter') {
    e.preventDefault();
    acceptNameEdit(e.target);
  } else if (e.key === 'Escape') {
    e.preventDefault();
    discardNameEdit(e.target);
  }
}

function acceptNameEdit(input) {
  const container = input.closest('.node-name-container');
  const nameElement = container.querySelector('.node-name');
  const editButtons = container.querySelector('.edit-buttons');
  const nodeEl = container.closest('.node');
  const uuid = nodeEl.dataset.uuid;
  const newName = input.value.trim();
  
  if (!newName) {
    showToast('Please enter a name', 'warning');
    return;
  }
  
  // Disable buttons during API call
  const acceptBtn = container.querySelector('.accept-btn');
  const discardBtn = container.querySelector('.discard-btn');
  acceptBtn.disabled = true;
  discardBtn.disabled = true;
  acceptBtn.textContent = '⏳';
  
  // Make API call to rename node
  fetch("/node/rename", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ uuid, name: newName })
  }).then(res => {
    if (res.ok) {
      // Update the display name and original name
      nameElement.textContent = newName;
      nameElement.dataset.originalName = newName;
      finishEditing(container, false);
      showToast('Node renamed successfully', 'success');
    } else {
      showToast('Failed to rename node', 'error');
      finishEditing(container, true);
    }
  }).catch(err => {
    showToast('Network error renaming node', 'error');
    finishEditing(container, true);
  });
}

function discardNameEdit(input) {
  const container = input.closest('.node-name-container');
  finishEditing(container, true);
}

function finishEditing(container, restore) {
  const nameElement = container.querySelector('.node-name');
  const input = container.querySelector('.node-name-input');
  const editButtons = container.querySelector('.edit-buttons');
  const acceptBtn = container.querySelector('.accept-btn');
  const discardBtn = container.querySelector('.discard-btn');
  
  if (restore) {
    // Restore original value
    const originalName = nameElement.dataset.originalName;
    input.value = originalName;
  }
  
  // Show name span, hide input and buttons
  nameElement.hidden = false;
  input.hidden = true;
  editButtons.hidden = true;
  
  // Reset buttons
  acceptBtn.disabled = false;
  discardBtn.disabled = false;
  acceptBtn.textContent = '✓';
  
  // Remove keydown handler
  input.removeEventListener('keydown', handleEditKeydown);
}

// Utility functions
function showToast(message, type = 'info') {
  console.log(`[${type.toUpperCase()}] ${message}`);

  const container = document.getElementById('toast-container');
  if (!container) return;

  const icons = { success: '✓', error: '✕', warning: '⚠', info: 'ℹ' };
  const toast = document.createElement('div');
  toast.className = `toast toast-${type}`;
  toast.innerHTML = `<span class="toast-icon">${icons[type] || icons.info}</span><span class="toast-msg"></span>`;
  toast.querySelector('.toast-msg').textContent = message;
  container.appendChild(toast);

  // enter
  requestAnimationFrame(() => toast.classList.add('show'));

  const remove = () => {
    toast.classList.remove('show');
    toast.addEventListener('transitionend', () => toast.remove(), { once: true });
    setTimeout(() => toast.remove(), 400);
  };
  toast.addEventListener('click', remove);
  setTimeout(remove, type === 'error' ? 6000 : 3500);
}

// Collapsible log dock
function toggleLogDock(forceOpen) {
  const dock = document.getElementById('log-dock');
  if (!dock) return;
  const collapsed = forceOpen === true ? false
    : forceOpen === false ? true
    : !dock.classList.contains('collapsed');
  dock.classList.toggle('collapsed', collapsed);
  try { localStorage.setItem('logDockCollapsed', collapsed ? '1' : '0'); } catch (e) {}

  if (!collapsed) {
    const out = document.getElementById('log-output');
    const auto = document.getElementById('auto-scroll');
    if (out && (!auto || auto.checked)) out.scrollTop = out.scrollHeight;
  }
}

function initLogDock() {
  const dock = document.getElementById('log-dock');
  if (!dock) return;
  let collapsed = true;
  try { collapsed = localStorage.getItem('logDockCollapsed') !== '0'; } catch (e) {}
  dock.classList.toggle('collapsed', collapsed);

  // Restore a previously dragged height, then wire up the resize handle.
  const out = document.getElementById('log-output');
  const resizer = document.getElementById('log-dock-resizer');
  if (!out || !resizer) return;

  const clampH = h => Math.max(140, Math.min(Math.round(window.innerHeight * 0.85), h));

  try {
    const saved = parseInt(localStorage.getItem('logDockHeight'), 10);
    if (saved) out.style.height = clampH(saved) + 'px';
  } catch (e) {}

  let startY = 0, startH = 0, dragging = false;

  const onMove = e => {
    if (!dragging) return;
    // drag up => taller
    out.style.height = clampH(startH + (startY - e.clientY)) + 'px';
  };
  const onUp = () => {
    if (!dragging) return;
    dragging = false;
    document.body.style.userSelect = '';
    window.removeEventListener('pointermove', onMove);
    window.removeEventListener('pointerup', onUp);
    try { localStorage.setItem('logDockHeight', parseInt(out.style.height, 10)); } catch (e) {}
  };

  resizer.addEventListener('pointerdown', e => {
    if (dock.classList.contains('collapsed')) return;
    dragging = true;
    startY = e.clientY;
    startH = out.getBoundingClientRect().height;
    document.body.style.userSelect = 'none';
    window.addEventListener('pointermove', onMove);
    window.addEventListener('pointerup', onUp);
    e.preventDefault();
  });
}

function formatUptime(uptimeSeconds) {
  const days = Math.floor(uptimeSeconds / (24 * 3600));
  const hours = Math.floor((uptimeSeconds % (24 * 3600)) / 3600);
  const minutes = Math.floor((uptimeSeconds % 3600) / 60);
  
  return `${days.toString().padStart(2, '0')}d ${hours.toString().padStart(2, '0')}h ${minutes.toString().padStart(2, '0')}m`;
}

function updateBridgeStatus(systemData) {
  // Update connection status to green when we successfully get data
  const connectionStatus = document.getElementById('connection-status');
  if (connectionStatus) {
    connectionStatus.style.color = 'var(--success)';
  }
  
  // Update uptime
  if (systemData.uptime !== undefined) {
    const uptimeElement = document.getElementById('bridge-uptime');
    if (uptimeElement) {
      const uptimeSeconds = Math.floor(systemData.uptime / 1000000); // Convert microseconds to seconds
      uptimeElement.textContent = formatUptime(uptimeSeconds);
    }
  } else {
    // Fallback if uptime is not available
    const uptimeElement = document.getElementById('bridge-uptime');
    if (uptimeElement && uptimeElement.textContent === '00d 00h 00m') {
      uptimeElement.textContent = '--d --h --m';
    }
  }
  
  // Update memory
  if (systemData.memory) {
    const headerMemoryElement = document.getElementById('header-memory');
    if (headerMemoryElement) {
      const freeMemoryKB = Math.round(systemData.memory.free / 1024);
      headerMemoryElement.textContent = `${freeMemoryKB} KB`;
    }
  }
}

function updateNodeCount(count) {
  const counter = document.getElementById("node-count");
  if (counter) counter.textContent = `${count} provisioned`;
}

function updateDeviceCount(count) {
  const counter = document.getElementById("device-count");
  if (counter) counter.textContent = `${count} unprovisioned`;
}

function toggleEmptyState(containerId, emptyStateId, hasItems) {
  const container = document.getElementById(containerId);
  const emptyState = document.getElementById(emptyStateId);
  
  if (container && emptyState) {
    if (hasItems) {
      container.style.display = 'grid';
      emptyState.classList.remove('show');
    } else {
      container.style.display = 'none';
      emptyState.classList.add('show');
    }
  }
}

// --- Node control helpers -------------------------------------------------

// One shared 200 ms throttle, keyed per control so dragging one slider does not
// starve another. Only the most recent value per key is sent.
const _throttle = {};
function throttlePost(key, fn) {
  const st = _throttle[key] || (_throttle[key] = { timer: null, last: 0, pending: null });
  st.pending = fn;
  if (st.timer) return;
  const wait = Math.max(0, 200 - (Date.now() - st.last));
  st.timer = setTimeout(() => {
    const p = st.pending;
    st.pending = null;
    st.last = Date.now();
    st.timer = null;
    if (p) p();
  }, wait);
}

function postNode(path, body) {
  return fetch(path, {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body
  });
}

// Map a value from one range to another (integer result).
function rangeMap(v, lo, hi, olo, ohi) {
  return hi > lo ? Math.round((v - lo) * (ohi - olo) / (hi - lo) + olo) : olo;
}

// Light controls shared by provisioned-node cards (kind 'node', id = UUID) and External
// Mesh Node cards (kind 'ext', id = unicast address) — only the request sent differs.
// External nodes use Home Assistant's command shape, handled exactly like HA's MQTT ones.
function sendExternalLight(addr, command) {
  return fetch("/api/mesh/external/light", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(Object.assign({ addr }, command))
  })
    .then(r => { if (!r.ok) showToast('Failed to send command', 'error'); })
    .catch(() => showToast('Network error sending command', 'error'));
}

function onPowerToggle(kind, id, on) {
  if (kind === 'ext') {
    sendExternalLight(id, { state: on ? 'ON' : 'OFF' });
    return;
  }
  postNode('/node/set_onoff', `uuid=${encodeURIComponent(id)}&onoff=${on ? 1 : 0}`)
    .then(r => { if (!r.ok) showToast('Failed to set power', 'error'); })
    .catch(() => showToast('Network error setting power', 'error'));
}

// Lightness / brightness
function onSliderInput(kind, id, el) {
  const output = el.parentElement.querySelector('output');
  if (output) output.value = el.value;
  throttlePost(`lightness-${kind}-${id}`, () => kind === 'ext'
    ? sendExternalLight(id, { brightness: +el.value })
    : sendLightness(id, el.value));
}

function sendLightness(uuid, value) {
  postNode("/node/set_lightness", `uuid=${encodeURIComponent(uuid)}&lightness=${encodeURIComponent(value)}`)
    .then(response => {
      if (!response.ok) showToast('Failed to set lightness', 'error');
    })
    .catch(() => showToast('Network error setting lightness', 'error'));
}

// Colour (Light HSL) — the card carries H (0-360) and S (0-100) sliders. A provisioned
// node gets the brightness slider's value as lightness; an external node keeps its own.
function onHslInput(kind, id, el) {
  const nodeEl = el.closest('.node');
  const h = +nodeEl.querySelector('.hsl-h').value;
  const s = +nodeEl.querySelector('.hsl-s').value;
  const brightEl = nodeEl.querySelector('.brightness-slider');
  const l = brightEl ? +brightEl.value : (+nodeEl.dataset.maxLightness || 65535);

  const swatch = nodeEl.querySelector('.hsl-swatch');
  if (swatch) swatch.style.background = `hsl(${h}, ${s}%, 50%)`;
  const out = el.parentElement.querySelector('output');
  if (out) out.value = el.classList.contains('hsl-h') ? `${h}°` : `${s}%`;

  throttlePost(`hsl-${kind}-${id}`, () => kind === 'ext'
    ? sendExternalLight(id, { color: { h, s } })
    : postNode('/node/set_hsl', `uuid=${encodeURIComponent(id)}&h=${h}&s=${s}&l=${l}`)
        .then(r => { if (!r.ok) showToast('Failed to set colour', 'error'); })
        .catch(() => showToast('Network error setting colour', 'error')));
}

// Colour temperature (Light CTL)
function onTempInput(kind, id, el) {
  const out = el.parentElement.querySelector('output');
  if (out) out.value = el.value + ' K';
  throttlePost(`temp-${kind}-${id}`, () => kind === 'ext'
    ? sendExternalLight(id, { color_temp: +el.value })
    : postNode('/node/set_temperature', `uuid=${encodeURIComponent(id)}&kelvin=${el.value}`)
        .then(r => { if (!r.ok) showToast('Failed to set temperature', 'error'); })
        .catch(() => showToast('Network error setting temperature', 'error')));
}

// Generic Level (covers) — only External Mesh Nodes report it on their own.
function onLevelInput(kind, id, el) {
  const out = el.parentElement.querySelector('output');
  if (out) out.value = el.value;
  throttlePost(`level-${kind}-${id}`, () =>
    fetch("/api/mesh/external/command", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ addr: id, level: parseInt(el.value, 10) })
    })
      .then(r => { if (!r.ok) showToast('Failed to set level', 'error'); })
      .catch(() => showToast('Network error setting level', 'error')));
}

// Node management functions
function unprovision(uuid) {
  if (!confirm("Are you sure you want to unprovision this device? This will remove it from the mesh network.")) {
    return;
  }

  const button = event.target;
  button.disabled = true;
  button.textContent = 'Unprovisioning...';

  fetch("/node/unprovision", {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: `uuid=${encodeURIComponent(uuid)}`
  }).then(response => {
    if (response.ok) {
      showToast('Device unprovisioned successfully', 'success');
      setTimeout(() => location.reload(), 1000);
    } else {
      showToast('Failed to unprovision device', 'error');
      button.disabled = false;
      button.textContent = 'Unprovision';
    }
  }).catch(err => {
    showToast('Network error during unprovisioning', 'error');
    button.disabled = false;
    button.textContent = 'Unprovision';
  });
}

function provision(uuid) {
  const button = event.target;
  button.disabled = true;
  button.textContent = 'Provisioning...';

  fetch("/node/provision", {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: `uuid=${encodeURIComponent(uuid)}`
  }).then(response => {
    if (response.ok) {
      showToast('Device provisioned successfully', 'success');
      setTimeout(() => location.reload(), 1000);
    } else {
      showToast('Failed to provision device', 'error');
      button.disabled = false;
      button.textContent = 'Provision';
    }
  }).catch(err => {
    showToast('Network error during provisioning', 'error');
    button.disabled = false;
    button.textContent = 'Provision';
  });
}

// MQTT functions
function sendMqttStatus(uuid) {
  const button = event.target;
  const originalText = button.textContent;
  button.disabled = true;
  button.textContent = 'Sending...';

  fetch("/node/send_mqtt_status", {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: `uuid=${encodeURIComponent(uuid)}`
  }).then(response => {
    if (response.ok) {
      showToast('MQTT status sent', 'success');
    } else {
      showToast('Failed to send MQTT status', 'error');
    }
  }).catch(err => {
    showToast('Network error sending MQTT status', 'error');
  }).finally(() => {
    button.disabled = false;
    button.textContent = originalText;
  });
}

function sendMqttDiscovery(uuid) {
  const button = event.target;
  const originalText = button.textContent;
  button.disabled = true;
  button.textContent = 'Sending...';

  fetch("/node/send_mqtt_discovery", {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: `uuid=${encodeURIComponent(uuid)}`
  }).then(response => {
    if (response.ok) {
      showToast('MQTT discovery sent', 'success');
    } else {
      showToast('Failed to send MQTT discovery', 'error');
    }
  }).catch(err => {
    showToast('Network error sending MQTT discovery', 'error');
  }).finally(() => {
    button.disabled = false;
    button.textContent = originalText;
  });
}

// Bridge control functions
function sendBridgeMqttDiscovery() {
  const button = event.target;
  const originalText = button.innerHTML;
  button.disabled = true;
  button.innerHTML = '<span class="icon">⏳</span> Sending...';

  fetch("/mqtt/bridge_discovery", {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: ""
  }).then(response => {
    if (response.ok) {
      showToast('Bridge MQTT discovery sent', 'success');
    } else {
      showToast('Failed to send bridge MQTT discovery', 'error');
    }
  }).catch(err => {
    showToast('Network error sending bridge discovery', 'error');
  }).finally(() => {
    button.disabled = false;
    button.innerHTML = originalText;
  });
}

function sendBridgeMqttStatus() {
  const button = event.target;
  const originalText = button.innerHTML;
  button.disabled = true;
  button.innerHTML = '<span class="icon">⏳</span> Sending...';

  fetch("/mqtt/bridge_status", {
    method: "POST",
    headers: { "Content-Type": "application/x-www-form-urlencoded" },
    body: ""
  }).then(response => {
    if (response.ok) {
      showToast('Bridge MQTT status sent', 'success');
    } else {
      showToast('Failed to send bridge MQTT status', 'error');
    }
  }).catch(err => {
    showToast('Network error sending bridge status', 'error');
  }).finally(() => {
    button.disabled = false;
    button.innerHTML = originalText;
  });
}

function restartBridge() {
  const message = "🔄 RESTART BRIDGE 🔄\n\n" +
                  "This action will:\n" +
                  "• Restart the ESP32 device\n" +
                  "• Disconnect all current connections\n" +
                  "• Reload all configurations\n\n" +
                  "Are you sure you want to proceed?";

  if (confirm(message)) {
    const button = event.target;
    button.disabled = true;
    button.innerHTML = '<span class="icon">⏳</span> Restarting...';
    
    // Close WebSocket connection cleanly before restart
    if (currentWebSocket) {
      currentWebSocket.close();
      currentWebSocket = null;
    }
    
    // Clear any existing reconnection timers
    if (reconnectTimer) {
      clearTimeout(reconnectTimer);
      reconnectTimer = null;
    }
    isReconnecting = false;
    
    fetch("/bridge/restart", {
      method: "POST",
      headers: { "Content-Type": "application/x-www-form-urlencoded" },
      body: ""
    }).then(() => {
      showToast('Bridge restart initiated', 'info');
      // Wait longer for ESP32 to fully restart (10 seconds instead of 5)
      setTimeout(() => {
        window.location.reload();
      }, 10000);
    }).catch(err => {
      showToast('Bridge restarting...', 'info');
      // Wait longer for ESP32 to fully restart (10 seconds instead of 5)
      setTimeout(() => {
        window.location.reload();
      }, 10000);
    });
  }
}

function resetWiFi() {
  const message = "⚠️ RESET WiFi SETTINGS ⚠️\n\n" +
                  "This action will:\n" +
                  "• Clear all stored WiFi credentials\n" +
                  "• Restart the ESP32 device\n" +
                  "• Enter captive portal setup mode\n" +
                  "• Require you to reconfigure WiFi access\n\n" +
                  "Are you sure you want to proceed?";
                  
  if (confirm(message)) {
    const button = event.target;
    button.disabled = true;
    button.innerHTML = '<span class="icon">⏳</span> Resetting...';
    
    fetch("/bridge/reset_wifi?" + Date.now(), {
      method: "POST",
      headers: { 
        "Content-Type": "application/x-www-form-urlencoded",
        "Cache-Control": "no-cache"
      },
      body: ""
    }).then(() => {
      showToast('WiFi reset initiated', 'info');
    }).catch(err => {
      showToast('WiFi reset initiated, device restarting...', 'info');
    });
  }
}

function loadNodes() {
  return fetch("/nodes.json")
    .then(res => res.json())
    .then(data => {
      const nodesContainer = document.getElementById("nodes");
      const unprovisionedContainer = document.getElementById("unprovisioned");
      if (!nodesContainer || !unprovisionedContainer) return;

      // Keep the cards' open tab across a refresh.
      const advancedOpen = new Set(Array.from(nodesContainer.querySelectorAll('.node'))
        .filter(n => n.querySelector('.node-tab.active[data-tab="advanced"]'))
        .map(n => n.dataset.uuid));
      nodesContainer.innerHTML = '';
      unprovisionedContainer.innerHTML = '';
      setTimeout(() => advancedOpen.forEach(uuid => {
        const card = nodesContainer.querySelector(`.node[data-uuid="${uuid}"]`);
        const btn = card && card.querySelector('.node-tab[data-tab="advanced"]');
        if (btn) switchNodeTab(btn);
      }), 0);

      const provisioned = data.provisioned || [];
      const unprovisioned = data.unprovisioned || [];

      provisioned.forEach(node => nodesContainer.appendChild(createNodeElement(node)));
      toggleEmptyState('nodes', 'no-nodes', provisioned.length > 0);
      updateNodeCount(provisioned.length);

      unprovisioned.forEach(device => unprovisionedContainer.appendChild(createDeviceElement(device)));
      toggleEmptyState('unprovisioned', 'no-devices', unprovisioned.length > 0);
      updateDeviceCount(unprovisioned.length);
    })
    .catch(err => {
      console.error('Failed to load nodes:', err);
      showToast('Failed to load device data', 'error');
    });
}

function refreshDevices() {
  const button = event.target.closest('button');
  const originalHtml = button.innerHTML;
  button.disabled = true;
  button.innerHTML = '<span class="icon">⏳</span> Refreshing...';

  Promise.all([loadNodes(), loadExternalNodes()]).finally(() => {
    button.disabled = false;
    button.innerHTML = originalHtml;
    showToast('Device list refreshed', 'info');
  });
}

// Log management functions
function clearLogs() {
  const logOutput = document.getElementById("log-output");
  if (logOutput) {
    logOutput.innerHTML = '';
    showToast('Logs cleared', 'info');
  }
}

function esc(s) {
  return String(s == null ? '' : s).replace(/[&<>"']/g,
    c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}

// Switch between a node card's "Controls" and "Advanced" tabs.
function switchNodeTab(btn) {
  const card = btn.closest('.node');
  const tab = btn.dataset.tab;
  card.querySelectorAll('.node-tab').forEach(b => b.classList.toggle('active', b === btn));
  card.querySelectorAll('.node-tab-panel').forEach(p => { p.hidden = p.dataset.tab !== tab; });
}

// Colour-temperature slider bounds, shared by both card kinds.
function tempRange(minTemp, maxTemp, current) {
  const tMin = (minTemp && minTemp < maxTemp) ? minTemp : 2000;
  const tMax = (maxTemp && maxTemp > tMin && maxTemp < 20000) ? maxTemp : 6500;
  return { tMin, tMax, tCur: current || tMin };
}

// One card layout for provisioned and External Mesh Nodes; `m` is a kind-neutral model
// built by createNodeElement / createExternalNodeElement.
function renderNodeCard(m) {
  const el = document.createElement("div");
  el.className = "node";
  el.dataset[m.kind === 'ext' ? 'addr' : 'uuid'] = m.id;
  el.dataset.maxLightness = m.maxLightness;
  const a = `'${m.kind}', '${esc(m.id)}'`;

  let controls = '';
  if (m.has.onoff) {
    controls += `
      <div class="control-row">
        <span class="control-label">Power</span>
        <label class="toggle-switch">
          <input type="checkbox" ${m.onoff ? 'checked' : ''} onchange="onPowerToggle(${a}, this.checked)">
          <span class="toggle-track"></span>
        </label>
      </div>`;
  }
  if (m.has.lightness) {
    controls += `
      <div class="slider-row">
        <span class="slider-tag">💡</span>
        <input type="range" class="brightness-slider" min="0" max="${m.maxLightness}" step="500" value="${m.lightness || 0}"
          oninput="onSliderInput(${a}, this)">
        <output>${m.lightness || 0}</output>
      </div>`;
  }
  if (m.has.hsl) {
    controls += `
      <div class="control-row">
        <span class="control-label">Color</span>
        <span class="hsl-swatch" style="background: hsl(${m.hue360}, ${m.sat100}%, 50%)"></span>
      </div>
      <div class="slider-row">
        <span class="slider-tag">H</span>
        <input type="range" class="hsl-h hue-slider" min="0" max="360" value="${m.hue360}" oninput="onHslInput(${a}, this)">
        <output>${m.hue360}°</output>
      </div>
      <div class="slider-row">
        <span class="slider-tag">S</span>
        <input type="range" class="hsl-s" min="0" max="100" value="${m.sat100}" oninput="onHslInput(${a}, this)">
        <output>${m.sat100}%</output>
      </div>`;
  }
  if (m.has.ctl) {
    controls += `
      <div class="slider-row">
        <span class="slider-tag">🌡</span>
        <input type="range" class="temp-slider" min="${m.temp.tMin}" max="${m.temp.tMax}" step="50" value="${m.temp.tCur}" oninput="onTempInput(${a}, this)">
        <output>${m.temp.tCur} K</output>
      </div>`;
  }
  if (m.has.level) {
    controls += `
      <div class="slider-row">
        <span class="slider-tag">🎚️</span>
        <input type="range" min="-32768" max="32767" step="256" value="${m.level || 0}" oninput="onLevelInput(${a}, this)">
        <output>${m.level || 0}</output>
      </div>`;
  }
  if (m.extraControls) controls += m.extraControls;
  if (!controls) {
    controls = `<p class="control-none">${m.noControlsText}</p>`;
  }

  const name = m.editableName
    ? `<span class="node-name editable" data-original-name="${esc(m.name)}">${esc(m.name)}</span>
        <input type="text" class="node-name-input" value="${esc(m.name)}" hidden>
        <div class="edit-buttons" hidden>
          <button class="btn btn-primary btn-small accept-btn" title="Accept">✓</button>
          <button class="btn btn-secondary btn-small discard-btn" title="Discard">✕</button>
        </div>`
    : `<span class="node-name">${esc(m.name)}</span>`;

  const info = m.info
    .map(([label, value]) => `<div class="info-row"><span class="info-label">${esc(label)}</span><span class="info-value">${esc(value)}</span></div>`)
    .join('');

  el.innerHTML = `
    <div class="node-header">
      <div class="node-name-container">${name}</div>
      <span class="node-status ${m.online ? 'online' : 'offline'}">${m.online ? 'Online' : 'Offline'}</span>
    </div>

    <div class="node-tabs">
      <button class="node-tab active" data-tab="controls" onclick="switchNodeTab(this)">Controls</button>
      <button class="node-tab" data-tab="advanced" onclick="switchNodeTab(this)">Advanced</button>
    </div>

    <div class="node-tab-panel" data-tab="controls">
      ${controls}
    </div>

    <div class="node-tab-panel" data-tab="advanced" hidden>
      <div class="node-info-grid">${info}</div>
      <div class="node-actions">${m.actions}</div>
    </div>
  `;

  return el;
}

// ---- Nordlux lights: own protocol (see ble_mesh_commands.h), one endpoint /node/nordlux.
function nordluxPost(uuid, body, reload) {
  return postNode('/node/nordlux', `uuid=${encodeURIComponent(uuid)}&${body}`)
    .then(r => {
      if (!r.ok) { showToast('Command could not be sent', 'error'); return; }
      // The light is read back ~2.5 s after a command.
      if (reload) setTimeout(loadNodes, 4000);
    })
    .catch(() => showToast('Network error while sending the command', 'error'));
}

function nordluxSlider(uuid, el, key, suffix) {
  const out = el.parentElement.querySelector('output');
  if (out) out.value = el.value + (suffix || '');
  throttlePost(`nx-${key}-${uuid}`, () => nordluxPost(uuid, `${key}=${el.value}`, false));
}

function nordluxColor(uuid, el) {
  const hex = el.value.replace('#', '');
  const r = parseInt(hex.substr(0, 2), 16), g = parseInt(hex.substr(2, 2), 16), b = parseInt(hex.substr(4, 2), 16);
  throttlePost(`nx-rgb-${uuid}`, () => nordluxPost(uuid, `r=${r}&g=${g}&b=${b}`, false));
}

function hex2(v) { return ('0' + (v | 0).toString(16)).slice(-2); }

function createNordluxElement(node) {
  const n = node.nordlux;
  const u = node.uuid;
  const q = `'${esc(u)}'`;
  const rgbHex = `#${hex2(n.r)}${hex2(n.g)}${hex2(n.b)}`;
  const warmth = Math.round((n.temp_raw - 800) * 100 / 100);
  const lastReply = n.last_reply_s < 0 ? 'never' : (n.last_reply_s < 60 ? `${n.last_reply_s} s ago` : `${Math.round(n.last_reply_s / 60)} min ago`);
  const extra = `
      <div class="control-row">
        <span class="control-label">On</span>
        <label class="toggle-switch">
          <input type="checkbox" ${n.on ? 'checked' : ''} onchange="nordluxPost(${q}, 'state=' + (this.checked ? 'ON' : 'OFF'), true)">
          <span class="toggle-track"></span>
        </label>
      </div>
      <div class="slider-row" title="Brightness (1–100 %)">
        <span class="slider-tag">💡</span>
        <input type="range" min="1" max="100" step="1" value="${n.brightness}" oninput="nordluxSlider(${q}, this, 'brightness', ' %')">
        <output>${n.brightness} %</output>
      </div>
      <div class="slider-row" title="White temperature: warm ↔ cold (switches the light to white)">
        <span class="slider-tag">🌡</span>
        <input type="range" class="temp-slider" min="${n.min_kelvin}" max="${n.max_kelvin}" step="100" value="${n.kelvin}" oninput="nordluxSlider(${q}, this, 'kelvin', ' K')">
        <output>${n.kelvin} K</output>
      </div>
      <div class="control-row" title="Colour (switches the light to colour mode)">
        <span class="control-label">Colour</span>
        <input type="color" value="${rgbHex}" oninput="nordluxColor(${q}, this)">
      </div>
      <div class="control-row">
        <span class="control-label">Mode</span>
        <span class="info-value">${n.mode === 'rgb' ? 'Colour' : 'White'}</span>
      </div>
      <div class="control-row" title="The light always turns on when mains power returns. With Turn off, the bridge switches it off again (within ~15 s) if it was off before.">
        <span class="control-label">Power-on behavior</span>
        <select onchange="nordluxPost(${q}, 'power_on=' + this.value, true)">
          <option value="0" ${n.power_on === 0 ? 'selected' : ''}>Stay on (light default)</option>
          <option value="1" ${n.power_on !== 0 ? 'selected' : ''}>Turn off</option>
        </select>
      </div>`;

  const info = [
    ['UUID', node.uuid],
    ['Address', node.unicast || '—'],
    ['Manufacturer', node.company || '—'],
    ['Type', 'Nordlux Smart (own protocol)'],
    ['Elements', node.elements],
    ['Actual state', n.on ? 'on' : 'off'],
    ['Requested state (HA)', n.desired_on ? 'on' : 'off'],
    ['Brightness', `${n.brightness} %`],
    ['Mode', n.mode === 'rgb' ? `colour ${rgbHex}` : 'white'],
    ['White (light raw value)', `${n.temp_raw} (800 warm – 900 cold), ~${n.kelvin} K`],
    ['Power-on behavior', n.power_on_name],
    ['Reachability', n.misses === 0 ? 'answering' : `last ${n.misses} poll(s) unanswered`],
    ['Last answer', lastReply],
  ];

  return renderNodeCard({
    kind: 'node',
    id: u,
    name: node.name,
    editableName: true,
    // A few lost answers are normal on a weak link: offline only after 90 s without one.
    online: !!node.unicast && n.last_reply_s >= 0 && n.last_reply_s < 90,
    has: { onoff: false, lightness: false, hsl: false, ctl: false, level: false },
    extraControls: extra,
    maxLightness: 100,
    temp: tempRange(n.min_kelvin, n.max_kelvin, n.kelvin),
    noControlsText: '',
    info,
    actions: `
      <button class="btn btn-secondary btn-small" onclick="loadNodes()"><span class="icon">🔄</span> Refresh</button>
      <button class="btn btn-secondary btn-small" onclick="sendMqttStatus('${u}')"><span class="icon">📊</span> MQTT Status</button>
      <button class="btn btn-secondary btn-small" onclick="sendMqttDiscovery('${u}')"><span class="icon">📡</span> MQTT Discovery</button>
      <button class="btn btn-danger btn-small" onclick="unprovision('${u}')"><span class="icon">🗑️</span> Unprovision</button>`,
  });
}

function createNodeElement(node) {
  if (node.nordlux) return createNordluxElement(node);
  // Feature bitmask (mirrors node_supported_features_t in ble_mesh_control.h).
  const F_ONOFF = 1, F_LIGHTNESS = 2, F_HSL = 4, F_CTL = 8;
  const f = node.features || 0;
  const u = node.uuid;
  const info = [['UUID', node.uuid], ['Address', node.unicast || '—']];
  if (node.company) info.push(['Manufacturer', node.company]);
  if (node.company_id) info.push(['Company ID', '0x' + node.company_id.toString(16).toUpperCase().padStart(4, '0')]);
  if (node.elements !== undefined) info.push(['Elements', node.elements]);
  const fl = [];
  if (f & F_ONOFF) fl.push('OnOff'); if (f & F_LIGHTNESS) fl.push('Lightness'); if (f & F_HSL) fl.push('HSL'); if (f & F_CTL) fl.push('CTL');
  info.push(['Features', fl.length ? fl.join(', ') : 'none / unknown']);
  info.push(['Lightness range', `${node.min_lightness}–${node.max_lightness}`]);
  if (f & F_CTL) info.push(['Temperature range', `${node.min_temp}–${node.max_temp} K`]);

  return renderNodeCard({
    kind: 'node',
    id: u,
    name: node.name,
    editableName: true,
    online: !!node.unicast,
    has: {
      onoff: f === 0 || !!(f & F_ONOFF),
      lightness: f === 0 || !!(f & (F_LIGHTNESS | F_CTL)),
      hsl: !!(f & F_HSL),
      ctl: !!(f & F_CTL),
      level: false,
    },
    onoff: node.onoff,
    lightness: node.hsl_l,
    maxLightness: node.max_lightness || 65535,
    hue360: rangeMap(node.hsl_h || 0, node.min_hue || 0, node.max_hue || 65535, 0, 360),
    sat100: rangeMap(node.hsl_s || 0, node.min_saturation || 0, node.max_saturation || 65535, 0, 100),
    temp: tempRange(node.min_temp, node.max_temp, node.curr_temp),
    noControlsText: 'No controllable models reported for this node.',
    info,
    actions: `
      <button class="btn btn-secondary btn-small" onclick="sendMqttStatus('${u}')"><span class="icon">📊</span> MQTT Status</button>
      <button class="btn btn-secondary btn-small" onclick="sendMqttDiscovery('${u}')"><span class="icon">📡</span> MQTT Discovery</button>
      <button class="btn btn-danger btn-small" onclick="unprovision('${u}')"><span class="icon">🗑️</span> Unprovision</button>`,
  });
}

function createDeviceElement(device) {
  const el = document.createElement("div");
  el.className = "device";
  
  el.innerHTML = `
    <div class="node-info">
      <div class="info-item">
        <span class="info-label">UUID</span>
        <span class="info-value">${device.uuid}</span>
      </div>
      <div class="info-item">
        <span class="info-label">RSSI</span>
        <span class="info-value">${device.rssi} dBm</span>
      </div>
    </div>
    
    <div class="controls">
      <button class="btn btn-primary" onclick="provision('${device.uuid}')">
        <span class="icon">➕</span>
        Provision
      </button>
    </div>
  `;
  
  return el;
}

function loadExternalNodes() {
  return fetch("/api/mesh/external/nodes")
    .then(res => res.json())
    .then(data => {
      const container = document.getElementById("external-nodes");
      container.innerHTML = '';

      if (Array.isArray(data) && data.length > 0) {
        data.forEach(node => {
          container.appendChild(createExternalNodeElement(node));
        });
        toggleEmptyState('external-nodes', 'no-external-nodes', true);
      } else {
        toggleEmptyState('external-nodes', 'no-external-nodes', false);
      }
    })
    .catch(err => {
      console.error('Failed to load external nodes:', err);
    });
}

function createExternalNodeElement(node) {
  // Same card as a provisioned node, minus what needs a DevKey (rename, unprovision).
  const seen = node.last_seen_ms_ago != null; // null: restored at boot, not heard from yet
  const ageSec = seen ? Math.round(node.last_seen_ms_ago / 1000) : null;
  const features = node.features || [];

  return renderNodeCard({
    kind: 'ext',
    id: node.addr,
    name: `Node ${node.addr}`,
    editableName: false,
    // The bridge re-probes every 10 min (and on every command): Offline = missed two rounds.
    online: seen && ageSec < 25 * 60,
    has: {
      onoff: features.includes('onoff'),
      lightness: node.lightness !== undefined,
      hsl: features.includes('hsl'),
      ctl: features.includes('ctl'),
      level: features.includes('level'),
    },
    onoff: node.onoff,
    lightness: node.lightness,
    maxLightness: node.max_lightness || 65535,
    hue360: rangeMap(node.hue || 0, node.min_hue || 0, node.max_hue || 65535, 0, 360),
    sat100: rangeMap(node.saturation || 0, node.min_saturation || 0, node.max_saturation || 65535, 0, 100),
    temp: tempRange(node.min_temp, node.max_temp, node.temperature),
    level: node.level,
    noControlsText: 'No known model responded yet.',
    info: [
      ['Address', node.addr],
      ['Features', features.length ? features.join(', ') : 'unknown'],
      ['Last seen', seen ? `${ageSec}s ago` : 'not seen since boot'],
    ],
    actions: `
      <button class="btn btn-secondary btn-small" onclick="republishExternalNodeMqtt('${esc(node.addr)}', true)"><span class="icon">📊</span> MQTT Status</button>
      <button class="btn btn-secondary btn-small" onclick="republishExternalNodeMqtt('${esc(node.addr)}', false)"><span class="icon">📡</span> MQTT Discovery</button>
      <button class="btn btn-danger btn-small" onclick="forgetExternalNode('${esc(node.addr)}')"><span class="icon">🗑️</span> Forget</button>`,
  });
}

function discoverExternalNodes() {
  const button = event.target.closest('button');
  button.disabled = true;
  button.innerHTML = '<span class="icon">⏳</span> Discovering...';

  fetch("/api/mesh/external/discover", { method: "POST" })
    .then(res => {
      if (!res.ok) throw new Error('Discovery request failed');
      showToast('Discovery sent — refreshing in a moment', 'info');
      setTimeout(loadExternalNodes, 1500);
    })
    .catch(err => {
      console.error('Failed to discover external nodes:', err);
      showToast('Failed to send discovery request', 'error');
    })
    .finally(() => {
      button.disabled = false;
      button.innerHTML = '<span class="icon">📡</span> Discover';
    });
}

function republishExternalNodeMqtt(addr, statusOnly) {
  fetch("/api/mesh/external/mqtt", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ addr: addr, status_only: statusOnly })
  })
    .then(res => {
      if (!res.ok) throw new Error('Republish failed');
      showToast(statusOnly ? 'MQTT status published' : 'MQTT discovery and status published', 'success');
    })
    .catch(err => {
      console.error('Failed to republish external node to MQTT:', err);
      showToast('Failed to publish to MQTT', 'error');
    });
}

// Not an unprovision: that needs the node's DevKey, which only its own provisioner has.
function forgetExternalNode(addr) {
  if (!confirm(`Forget node ${addr}?\n\nThis removes it from the bridge and from Home Assistant. It stays on the mesh ` +
               `(only its own provisioner, e.g. nRF Mesh, can unprovision it) and will reappear at the next discovery if it still answers.`)) {
    return;
  }
  fetch("/api/mesh/external/forget", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ addr: addr })
  })
    .then(res => {
      if (!res.ok) throw new Error('Forget failed');
      showToast(`Node ${addr} forgotten`, 'success');
      loadExternalNodes();
    })
    .catch(err => {
      console.error('Failed to forget external node:', err);
      showToast('Failed to forget node', 'error');
    });
}

function sendExternalGroupCommand(onoff) {
  fetch("/api/mesh/external/command", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({ onoff: onoff })
  })
    .then(res => {
      if (!res.ok) throw new Error('Command failed');
      showToast('Sent to group', 'success');
      // Group Set is unacknowledged (BLE Mesh spec), so there's no per-node ack to
      // update the cache with — re-discover to see each node's new state.
      setTimeout(() => {
        fetch("/api/mesh/external/discover", { method: "POST" })
          .then(() => setTimeout(loadExternalNodes, 1500));
      }, 300);
    })
    .catch(err => {
      console.error('Failed to send group command:', err);
      showToast('Failed to send group command', 'error');
    });
}

function createCommandElement(command) {
  const el = document.createElement("div");
  el.className = "command-item";
  
  el.innerHTML = `
    <div class="command-name">${command.name}</div>
    <div class="command-help">${command.help}</div>
  `;
  
  return el;
}

// WebSocket log handling
let reconnectTimer = null;
let isReconnecting = false;
let currentWebSocket = null;

function startLogSocket() {
  if (isReconnecting || currentWebSocket) return;
  
  // Use secure WebSocket if page is served over HTTPS
  const protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
  const wsUrl = protocol + "//" + location.host + "/ws/logs";
  
  const ws = new WebSocket(wsUrl);
  currentWebSocket = ws;
  const logOutput = document.getElementById("log-output");
  const autoScrollCheckbox = document.getElementById("auto-scroll");

  ws.onopen = () => {
    isReconnecting = false;
    if (reconnectTimer) {
      clearTimeout(reconnectTimer);
      reconnectTimer = null;
    }
  };

  ws.onmessage = event => {
    if (!logOutput) return;
    
    const line = event.data;
    let cls = "log-default";
    
    if (line.startsWith('E')) cls = "log-error";
    else if (line.startsWith('W')) cls = "log-warning";
    else if (line.startsWith('I')) cls = "log-info";

    const div = document.createElement("div");
    div.className = cls;
    div.textContent = line;
    logOutput.appendChild(div);
    
    // Auto-scroll if enabled
    if (autoScrollCheckbox && autoScrollCheckbox.checked) {
      logOutput.scrollTop = logOutput.scrollHeight;
    }
  };

  ws.onclose = (event) => {
    console.log('WebSocket closed:', event.code, event.reason);
    currentWebSocket = null;
    if (!isReconnecting) {
      isReconnecting = true;
      console.log('Scheduling WebSocket reconnection in 3 seconds...');
      reconnectTimer = setTimeout(() => {
        console.log('Attempting WebSocket reconnection...');
        isReconnecting = false; // Reset flag before attempting
        startLogSocket();
      }, 3000); // Wait 3 seconds before reconnecting
    }
  };

  ws.onerror = (error) => {
    currentWebSocket = null;
    ws.close();
  };
  
  // Handle auto-scroll checkbox
  if (autoScrollCheckbox && !autoScrollCheckbox.hasEventListener) {
    autoScrollCheckbox.addEventListener('change', (e) => {
      logAutoScroll = e.target.checked;
    });
    autoScrollCheckbox.hasEventListener = true;
  }
}

// Cleanup WebSocket on page unload
window.addEventListener('beforeunload', function() {
  if (currentWebSocket) {
    console.log("Closing WebSocket before page unload");
    currentWebSocket.close();
    currentWebSocket = null;
  }
});

// WiFi info functions
function loadWifiInfo() {
  fetch("/api/wifi_info")
    .then(res => res.json())
    .then(data => {
      updateWifiStatus(data);
    })
    .catch(err => {
      console.error('Failed to load WiFi info:', err);
      // Show offline status if WiFi info fails
      const wifiState = document.getElementById('wifi-state');
      if (wifiState) {
        wifiState.textContent = 'Error';
        wifiState.className = 'status-value network_error';
      }
    });
}

function updateWifiStatus(wifiData) {
  // Update status display
  const wifiState = document.getElementById('wifi-state');
  if (wifiState) {
    wifiState.textContent = capitalizeFirst(wifiData.status || 'Unknown');
    wifiState.className = `status-value ${wifiData.status || 'unknown'}`;
  }
  
  // Update SSID
  const sssidElement = document.getElementById('wifi-ssid');
  if (sssidElement) {
    sssidElement.textContent = wifiData.ssid || '--';
  }
  
  // Update IP Address
  const ipElement = document.getElementById('wifi-ip');
  if (ipElement) {
    ipElement.textContent = wifiData.ip || '--';
  }
  
  // Update Subnet Mask
  const netmaskElement = document.getElementById('wifi-netmask');
  if (netmaskElement) {
    netmaskElement.textContent = wifiData.netmask || '--';
  }
  
  // Update Gateway
  const gatewayElement = document.getElementById('wifi-gateway');
  if (gatewayElement) {
    gatewayElement.textContent = wifiData.gateway || '--';
  }
  
  // Update MAC Address
  const macElement = document.getElementById('wifi-mac');
  if (macElement) {
    macElement.textContent = wifiData.mac || '--';
  }

  // Update RSSI
  const rssiElement = document.getElementById('wifi-rssi');
  if (rssiElement) {
    rssiElement.textContent = (wifiData.rssi !== undefined && wifiData.rssi !== -999)
      ? `${wifiData.rssi} dBm`
      : '--';
  }

  // Update TX power display and sync slider
  if (wifiData.tx_power !== undefined) {
    const txPowerEl = document.getElementById('wifi-tx-power');
    if (txPowerEl) txPowerEl.textContent = `${wifiData.tx_power} dBm`;

    const slider = document.getElementById('wifi-tx-power-slider');
    const preview = document.getElementById('wifi-tx-power-preview');
    if (slider) slider.value = wifiData.tx_power;
    if (preview) preview.textContent = `${wifiData.tx_power} dBm`;
  }
}

function setWifiTxPower() {
  const slider = document.getElementById('wifi-tx-power-slider');
  if (!slider) return;
  const dbm = parseInt(slider.value, 10);

  fetch('/api/wifi_power', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ tx_power: dbm })
  })
    .then(res => res.json())
    .then(data => {
      const txPowerEl = document.getElementById('wifi-tx-power');
      if (txPowerEl) txPowerEl.textContent = `${data.tx_power} dBm`;
      const preview = document.getElementById('wifi-tx-power-preview');
      if (preview) preview.textContent = `${data.tx_power} dBm`;
    })
    .catch(err => console.error('Failed to set TX power:', err));
}

function capitalizeFirst(str) {
  return str.charAt(0).toUpperCase() + str.slice(1);
}

// System info functions
function loadSystemInfo() {
  fetch("/api/system_info")
    .then(res => res.json())
    .then(data => {
      // Update bridge status in header
      updateBridgeStatus(data);
      
      // Update detailed memory info in Bridge section
      if (data.memory) {
        const freeMemoryKB = Math.round(data.memory.free / 1024);
        const totalMemoryKB = Math.round(data.memory.total / 1024);
        
        const freeMemoryEl = document.getElementById("free-memory");
        const totalMemoryEl = document.getElementById("total-memory");
        
        if (freeMemoryEl) freeMemoryEl.textContent = `${freeMemoryKB} KB`;
        if (totalMemoryEl) totalMemoryEl.textContent = `${totalMemoryKB} KB`;
      }

      // Update version information in Bridge section
      updateVersionInfo(data);
      applyMeshRole(data);
    })
    .catch(err => {
      console.error('Failed to load system info:', err);
      // Show offline status if system info fails
      const connectionStatus = document.getElementById('connection-status');
      if (connectionStatus) {
        connectionStatus.style.color = 'var(--danger)';
      }
    });

  // Keys only change on (re)provisioning — stop re-fetching them once loaded.
  if (!meshKeysLoaded) loadMeshKeys();
}

let meshKeysLoaded = false;

// Shows only what this SKU can do: provisioning (Provisioner) or the joined mesh's
// membership and "Leave" (Node) — see .provisioner-only / .node-only.
function applyMeshRole(info) {
  if (!info.mesh_role) return;
  document.body.dataset.meshRole = info.mesh_role;
  if (info.mesh_role !== 'node') return;

  const inNetwork = info.mesh_node_addr > 0;
  const addrEl = document.getElementById('mesh-node-addr');
  if (addrEl) {
    addrEl.textContent = inNetwork
      ? '0x' + info.mesh_node_addr.toString(16).toUpperCase().padStart(4, '0')
      : 'Not in a network — add the bridge from your mesh app (e.g. nRF Mesh)';
  }
  const leaveBtn = document.getElementById('mesh-leave-btn');
  if (leaveBtn) leaveBtn.disabled = !inNetwork;
  if (!inNetwork && meshKeysLoaded) {
    meshKeysLoaded = false; // keys are gone with the network; show them again once re-added
    ['mesh-net-key', 'mesh-app-key'].forEach(id => {
      const el = document.getElementById(id);
      if (el) el.textContent = '—';
    });
  }
}

function leaveMeshNetwork() {
  if (!confirm('Leave the mesh network?\n\n' +
               'The bridge forgets the network keys and its External Mesh Nodes (their Home Assistant ' +
               'entities are removed), then waits to be added again from your mesh app.\n\n' +
               'Your mesh app (e.g. nRF Mesh) is not told and still lists the bridge — remove it there too. ' +
               'Using "Reset node" in that app instead does both at once.')) {
    return;
  }
  fetch('/api/mesh/leave', { method: 'POST' })
    .then(r => r.ok ? r.json() : r.text().then(t => { throw new Error(t || `HTTP ${r.status}`); }))
    .then(() => {
      showToast('Left the mesh network — waiting to be added again', 'success');
      setTimeout(() => { loadSystemInfo(); loadExternalNodes(); }, 1500);
    })
    .catch(err => showToast('Failed to leave the mesh network: ' + err.message, 'error'));
}

function loadMeshKeys() {
  fetch("/api/mesh/keys")
    .then(res => res.json())
    .then(data => {
      const netKeyEl = document.getElementById("mesh-net-key");
      const appKeyEl = document.getElementById("mesh-app-key");
      if (netKeyEl && data.net_key) netKeyEl.textContent = data.net_key;
      if (appKeyEl && data.app_key) appKeyEl.textContent = data.app_key;
      meshKeysLoaded = Boolean(data.net_key && data.app_key);
    })
    .catch(err => {
      console.error('Failed to load mesh keys:', err);
      const netKeyEl = document.getElementById("mesh-net-key");
      const appKeyEl = document.getElementById("mesh-app-key");
      if (netKeyEl) netKeyEl.textContent = 'Unavailable';
      if (appKeyEl) appKeyEl.textContent = 'Unavailable';
    });
}

function copyMeshKey(elementId) {
  const el = document.getElementById(elementId);
  const key = el.textContent;
  if (!key || key === 'Loading...' || key === 'Unavailable') return;
  navigator.clipboard.writeText(key).then(() => {
    const originalText = el.textContent;
    el.textContent = '✓ Copied!';
    setTimeout(() => {
      el.textContent = originalText;
    }, 2000);
  }).catch(err => {
    console.error('Failed to copy:', err);
    showToast('Failed to copy key — select it and copy manually', 'error');
  });
}

function updateVersionInfo(data) {
  // Update firmware version (legacy version field)
  const firmwareVersionEl = document.getElementById("firmware-version");
  if (firmwareVersionEl && data.version) {
    firmwareVersionEl.textContent = data.version;
  }

  // Edition (Standalone / Companion) next to the product name — see documentation/EDITIONS.md
  const editionEl = document.getElementById("app-edition");
  if (editionEl && data.edition) {
    editionEl.textContent = data.edition;
    document.title = `BleMesh2MQTT ${data.edition}`;
  }

  // Show version next to the header title
  const appVersionEl = document.getElementById("app-version");
  if (appVersionEl && data.version) {
    appVersionEl.textContent = `(v${data.version})`;
  }

  // Update git version
  const gitVersionEl = document.getElementById("git-version");
  if (gitVersionEl && data.git_version) {
    gitVersionEl.textContent = data.git_version;
  }

  // Update project name
  const projectNameEl = document.getElementById("project-name");
  if (projectNameEl && data.project) {
    projectNameEl.textContent = data.project;
  }

  // Update ESP-IDF version
  const idfVersionEl = document.getElementById("idf-version");
  if (idfVersionEl && data.idf_version) {
    idfVersionEl.textContent = data.idf_version;
  }

  // Update build date
  const buildDateEl = document.getElementById("build-date-full");
  if (buildDateEl && data.build_date) {
    buildDateEl.textContent = data.build_date;
  }

  // Update build time
  const buildTimeEl = document.getElementById("build-time");
  if (buildTimeEl && data.build_time) {
    buildTimeEl.textContent = data.build_time;
  }

  // Update the header build date status (short format)
  const headerBuildDateEl = document.getElementById("build-date");
  if (headerBuildDateEl && data.build_date) {
    headerBuildDateEl.textContent = data.build_date;
  }
}

// MQTT Configuration functions
function loadMqttStatus() {
  fetch("/mqtt/status")
    .then(res => res.json())
    .then(data => {
      const statusEl = document.getElementById("mqtt-state");
      if (statusEl) {
        statusEl.textContent = data.state;
        statusEl.className = `status-value ${data.state}`;
      }
      
      // Populate form if configured
      if (data.configured) {
        document.getElementById("broker-host").value = data.broker_host || '';
        document.getElementById("broker-port").value = data.broker_port || 1883;
        document.getElementById("username").value = data.username || '';
        //document.getElementById("use-ssl").checked = data.use_ssl || false;
        // Don't populate password for security
      }
      
      // Only show last_error when not currently connected — errors are stale once connected
      if (data.last_error && data.state !== 'connected') {
        showMqttError(data.last_error);
      } else {
        const errorEl = document.getElementById("mqtt-error");
        if (errorEl) errorEl.style.display = 'none';
      }
    })
    .catch(err => {
      console.error('Failed to load MQTT status:', err);
      const statusEl = document.getElementById("mqtt-state");
      if (statusEl) {
        statusEl.textContent = 'error';
        statusEl.className = 'status-value network_error';
      }
    });
}

function showMqttError(message) {
  const errorEl = document.getElementById("mqtt-error");
  if (errorEl) {
    errorEl.textContent = message;
    errorEl.style.display = 'block';
    setTimeout(() => {
      errorEl.style.display = 'none';
    }, 5000);
  }
}

function togglePassword() {
  const passwordInput = document.getElementById("password");
  const toggleBtn = document.querySelector(".toggle-password");
  
  if (passwordInput.type === "password") {
    passwordInput.type = "text";
    toggleBtn.textContent = "🙈";
  } else {
    passwordInput.type = "password";
    toggleBtn.textContent = "👁️";
  }
}

function clearCredentials() {
  if (!confirm("Are you sure you want to clear MQTT credentials? This will disconnect the bridge from MQTT.")) {
    return;
  }
  
  fetch("/mqtt/clear", {
    method: "POST",
    headers: { "Content-Type": "application/json" }
  })
  .then(res => res.json())
  .then(data => {
    if (data.success) {
      showToast("MQTT credentials cleared successfully", 'success');
      document.getElementById("mqtt-config-form").reset();
      loadMqttStatus();
    } else {
      showMqttError("Failed to clear credentials");
    }
  })
  .catch(err => {
    console.error('Failed to clear credentials:', err);
    showMqttError("Network error clearing credentials");
  });
}

function testConnection() {
  const form = document.getElementById("mqtt-config-form");
  const formData = new FormData(form);
  
  const config = {
    broker_host: formData.get("broker_host"),
    broker_port: parseInt(formData.get("broker_port")),
    username: formData.get("username"),
    password: formData.get("password"),
    use_ssl: formData.has("use_ssl")
  };
  
  // Basic validation
  if (!config.broker_host || !config.username || !config.password) {
    showMqttError("Please fill in all required fields");
    return;
  }
  
  const button = event.target;
  const originalText = button.innerHTML;
  button.disabled = true;
  button.innerHTML = '<span class="icon">⏳</span> Testing...';
  
  // Note: This would require a separate test endpoint
  // For now, we'll just save and see if it connects
  fetch("/mqtt/config", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(config)
  })
  .then(res => res.json())
  .then(data => {
    if (data.success) {
      showToast("Configuration saved. Check connection status above.", 'success');
      loadMqttStatus();
    } else {
      showMqttError(data.error || "Failed to save configuration");
    }
  })
  .catch(err => {
    console.error('Failed to test connection:', err);
    showMqttError("Network error testing connection");
  })
  .finally(() => {
    button.disabled = false;
    button.innerHTML = originalText;
  });
}

// Main initialization
document.addEventListener("DOMContentLoaded", function () {
  // Reset WebSocket state on page load
  currentWebSocket = null;
  isReconnecting = false;
  if (reconnectTimer) {
    clearTimeout(reconnectTimer);
    reconnectTimer = null;
  }
  
  // Initialize theme
  initializeTheme();

  // Restore log dock collapsed/expanded state
  initLogDock();

  // Initialize navigation
  initNavigation();
  
  // Initialize firmware upload
  initFirmwareUpload();
  
  // Start WebSocket connection for logs
  startLogSocket();
  
  // Load system information
  loadSystemInfo();
  
  // Load WiFi information
  loadWifiInfo();
  
  // Load MQTT status
  loadMqttStatus();
  
  // Load auto-provisioning state
  loadAutoProvisioningState();

  // Load mesh group address
  loadMeshGroupAddr();
  
  // Refresh system info every 5 seconds for real-time uptime display
  setInterval(loadSystemInfo, 5000);
  
  // Refresh WiFi info every 15 seconds
  setInterval(loadWifiInfo, 15000);
  
  // Refresh MQTT status every 10 seconds
  setInterval(loadMqttStatus, 10000);
  // Real state of the lights (Nordlux ones are polled by the bridge). Skip while the user is
  // using a control or editing a name, so the card isn't rebuilt under them.
  setInterval(() => {
    const a = document.activeElement;
    if (document.hidden || (a && a.closest && a.closest('.node')) || document.querySelector('.node-name-input:not([hidden])')) return;
    loadNodes();
  }, 15000);
  
  // Load nodes data
  loadNodes();
  loadExternalNodes();

  // Load console commands
  fetch("/api/console_commands")
    .then(res => res.json())
    .then(data => {
      const container = document.getElementById("console-commands");
      container.innerHTML = '';
      
      if (data && data.length > 0) {
        data.forEach(cmd => {
          container.appendChild(createCommandElement(cmd));
        });
      }
    })
    .catch(err => {
      console.error('Failed to load commands:', err);
    });
});

// Event handlers
document.addEventListener("click", function (e) {
  // Handle node name editing
  if (e.target.classList.contains("node-name") && e.target.classList.contains("editable")) {
    startEditingNodeName(e.target);
  }
  
  // Handle accept button
  if (e.target.classList.contains("accept-btn")) {
    const input = e.target.closest('.node-name-container').querySelector('.node-name-input');
    acceptNameEdit(input);
  }
  
  // Handle discard button
  if (e.target.classList.contains("discard-btn")) {
    const input = e.target.closest('.node-name-container').querySelector('.node-name-input');
    discardNameEdit(input);
  }
});

// MQTT form submission handler
document.getElementById("mqtt-config-form").addEventListener("submit", function(e) {
  e.preventDefault();
  
  const formData = new FormData(e.target);
  const config = {
    broker_host: formData.get("broker_host"),
    broker_port: parseInt(formData.get("broker_port")),
    username: formData.get("username"),
    password: formData.get("password"),
    use_ssl: formData.has("use_ssl")
  };
  
  // Basic validation
  if (!config.broker_host || !config.username || !config.password) {
    showMqttError("Please fill in all required fields");
    return;
  }
  
  const submitBtn = e.target.querySelector('button[type="submit"]');
  const originalText = submitBtn.innerHTML;
  submitBtn.disabled = true;
  submitBtn.innerHTML = '<span class="icon">⏳</span> Saving...';
  
  fetch("/mqtt/config", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(config)
  })
  .then(res => res.json())
  .then(data => {
    if (data.success) {
      showToast("MQTT configuration saved successfully", 'success');
      loadMqttStatus();
    } else {
      showMqttError(data.error || "Failed to save configuration");
    }
  })
  .catch(err => {
    console.error('Failed to save MQTT config:', err);
    showMqttError("Network error saving configuration");
  })
  .finally(() => {
    submitBtn.disabled = false;
    submitBtn.innerHTML = originalText;
  });
});

// Firmware Upload Functionality
let selectedFirmwareFile = null;
let uploadInProgress = false;
let currentUploadXhr = null;

// Per-update-type metadata: expected file, size bounds, human copy.
const UPDATE_TYPES = {
  bundle: {
    url: '/api/ota/upload_bundle',
    file: 'update_bundle.bin',
    min: 200 * 1024, max: 2.4 * 1024 * 1024, magic: 'B2MU',
    btn: 'Update firmware + web',
    hint: 'One file from tools/make_update_bundle.py — writes the app then the web assets and reboots once.'
  },
  firmware: {
    url: '/api/ota/upload',
    file: 'BleMesh2Mqtt.bin',
    min: 32 * 1024, max: 2 * 1024 * 1024,
    btn: 'Update firmware',
    hint: 'Application code only. The device reboots into the new build; web interface is left as-is.'
  },
  storage: {
    url: '/api/storage/upload',
    file: 'storage.bin',
    min: 512, max: 1280 * 1024, // storage partition: 224K dual-slot, 1216K on single-slot chips
    btn: 'Update web interface',
    hint: 'Dashboard assets only (LittleFS image). Takes effect on next page load, no reboot.'
  }
};

function initFirmwareUpload() {
  const fileInput = document.getElementById('firmware-file');
  const uploadArea = document.getElementById('upload-area');

  document.querySelectorAll('input[name="update-type"]').forEach(radio => {
    radio.addEventListener('change', updateUploadUI);
  });

  fileInput.addEventListener('change', e => {
    if (e.target.files.length > 0) handleFileSelection(e.target.files[0]);
  });

  uploadArea.addEventListener('click', e => {
    if (e.target.tagName !== 'BUTTON') fileInput.click();
  });
  uploadArea.addEventListener('dragover', e => { e.preventDefault(); uploadArea.classList.add('dragover'); });
  uploadArea.addEventListener('dragleave', e => { e.preventDefault(); uploadArea.classList.remove('dragover'); });
  uploadArea.addEventListener('drop', e => {
    e.preventDefault();
    uploadArea.classList.remove('dragover');
    if (e.dataTransfer.files.length > 0) handleFileSelection(e.dataTransfer.files[0]);
  });

  updateUploadUI();
  loadFirmwareInfo();
}

function handleFileSelection(file) {
  const type = getSelectedUpdateType();
  const spec = UPDATE_TYPES[type];
  hideFirmwareError();

  if (!file.name.toLowerCase().endsWith('.bin')) {
    showFirmwareError(`Expected a .bin file (${spec.file}).`);
    return;
  }
  if (file.size < spec.min || file.size > spec.max) {
    showFirmwareError(`${file.name} is ${formatFileSize(file.size)} — outside the expected range for "${spec.file}".`);
    return;
  }

  selectedFirmwareFile = file;
  document.getElementById('file-name').textContent = file.name;
  document.getElementById('file-size').textContent = formatFileSize(file.size);
  document.getElementById('file-info').hidden = false;
  document.getElementById('upload-area').hidden = true;
  document.getElementById('upload-btn').disabled = false;

  // For the combined bundle, sanity-check the 4-byte magic so a wrong file is
  // caught before it hits the device.
  if (spec.magic) {
    file.slice(0, 4).arrayBuffer()
      .then(buf => {
        const sig = String.fromCharCode(...new Uint8Array(buf));
        if (sig !== spec.magic) {
          showFirmwareError('That file is not an update bundle (bad signature). Build it with tools/make_update_bundle.py.');
          clearFile();
        }
      })
      .catch(() => {});
  }
}

function clearFile() {
  selectedFirmwareFile = null;
  document.getElementById('file-info').hidden = true;
  document.getElementById('upload-area').hidden = false;
  document.getElementById('upload-btn').disabled = true;
  document.getElementById('firmware-file').value = '';
}

function getSelectedUpdateType() {
  const radio = document.querySelector('input[name="update-type"]:checked');
  return radio && UPDATE_TYPES[radio.value] ? radio.value : 'bundle';
}

function updateUploadUI() {
  const spec = UPDATE_TYPES[getSelectedUpdateType()];
  document.getElementById('update-type-hint').textContent = spec.hint;
  document.getElementById('upload-text').innerHTML =
    `<strong>Drop <code>${spec.file}</code></strong> or click to choose`;
  document.getElementById('upload-btn-text').textContent = spec.btn;
  clearFile();
  hideFirmwareError();
}

function uploadFirmware() {
  if (!selectedFirmwareFile || uploadInProgress) return;

  if (!otaApiKey) {
    showFirmwareError('OTA API key not loaded — refresh the page and try again.');
    return;
  }

  const spec = UPDATE_TYPES[getSelectedUpdateType()];
  uploadInProgress = true;

  document.getElementById('upload-progress').hidden = false;
  document.getElementById('upload-btn').hidden = true;
  document.getElementById('cancel-btn').hidden = false;
  document.getElementById('upload-area').classList.add('disabled');
  hideFirmwareError();
  updateProgress('Starting…', 0);

  const xhr = new XMLHttpRequest();
  currentUploadXhr = xhr;

  xhr.upload.addEventListener('progress', e => {
    if (e.lengthComputable) {
      const percent = Math.round((e.loaded / e.total) * 100);
      updateProgress(`Uploading ${formatFileSize(e.loaded)} / ${formatFileSize(e.total)}`, percent);
    }
  });

  xhr.addEventListener('load', () => {
    let ok = false, msg = '';
    try {
      const response = JSON.parse(xhr.responseText);
      ok = xhr.status === 200 && response.success;
      msg = response.message || '';
    } catch (e) {
      msg = 'Invalid server response';
    }
    if (ok) {
      updateProgress('Done — device restarting…', 100);
      showToast(msg || 'Update applied. Device will restart.', 'success');
      document.getElementById('cancel-btn').hidden = true;
      setTimeout(resetUploadUI, 5000);
    } else {
      showFirmwareError(msg || `Upload failed (HTTP ${xhr.status})`);
      resetUploadUI();
    }
  });

  xhr.addEventListener('error', () => {
    showFirmwareError('Network error during upload');
    resetUploadUI();
  });
  xhr.addEventListener('abort', () => {
    showFirmwareError('Upload cancelled');
    resetUploadUI();
  });

  xhr.open('POST', spec.url);
  xhr.setRequestHeader('X-OTA-Key', otaApiKey);
  xhr.send(selectedFirmwareFile);
}

function cancelUpload() {
  if (uploadInProgress && currentUploadXhr) {
    // Cancel the XMLHttpRequest
    currentUploadXhr.abort();
    currentUploadXhr = null;
    
    // Abort the backend operation
    ota_manager_abort();
    
    showFirmwareError('Upload cancelled by user');
  }
  resetUploadUI();
}

function updateProgress(message, percent) {
  document.getElementById('progress-text').textContent = message;
  document.getElementById('progress-percent').textContent = `${percent}%`;
  document.getElementById('progress-fill').style.width = `${percent}%`;
  
  const details = document.getElementById('progress-details');
  if (selectedFirmwareFile) {
    details.textContent = `File: ${selectedFirmwareFile.name} (${formatFileSize(selectedFirmwareFile.size)})`;
  }
}

function resetUploadUI() {
  uploadInProgress = false;
  currentUploadXhr = null;
  document.getElementById('upload-progress').hidden = true;
  document.getElementById('upload-btn').hidden = false;
  document.getElementById('cancel-btn').hidden = true;
  document.getElementById('upload-area').classList.remove('disabled');
  clearFile();
}

function loadFirmwareInfo() {
  // Load current firmware version from system info
  fetch('/api/system_info')
    .then(res => res.json())
    .then(data => {
      // Display version from system info
      const version = data.version ? `v${data.version}` : 'Unknown';
      document.getElementById('current-version').textContent = version;
    })
    .catch(err => {
      console.error('Failed to load firmware info:', err);
      document.getElementById('current-version').textContent = 'Unknown';
    });

  // Load OTA API key
  fetch('/api/ota/status')
    .then(res => res.json())
    .then(data => {
      if (data.api_key) {
        otaApiKey = data.api_key; // Store the key globally
        document.getElementById('ota-api-key').textContent = data.api_key;
      }
      if (data.firmware_ota === false) disableFirmwareOta();
    })
    .catch(err => {
      console.error('Failed to load OTA API key:', err);
      document.getElementById('ota-api-key').textContent = 'Error loading key';
    });
}

// Single-firmware-slot chips (ESP32-C3/C5/C6, issue #44): only the web interface updates over WiFi.
function disableFirmwareOta() {
  document.querySelectorAll('input[name="update-type"]').forEach(radio => {
    radio.disabled = radio.value !== 'storage';
    radio.checked = radio.value === 'storage';
  });
  document.getElementById('fw-ota-unsupported').hidden = false;
  updateUploadUI();
}

function copyOtaKey() {
  const key = document.getElementById('ota-api-key').textContent.trim();
  if (!key || key === '…' || key.length < 8) return;
  navigator.clipboard.writeText(key)
    .then(() => showToast('OTA API key copied', 'success'))
    .catch(() => showToast('Could not copy — select the key manually', 'warning'));
}

function showFirmwareError(message) {
  const errorDiv = document.getElementById('firmware-error');
  errorDiv.textContent = message;
  errorDiv.hidden = false;
}

function hideFirmwareError() {
  document.getElementById('firmware-error').hidden = true;
}

function formatFileSize(bytes) {
  if (bytes === 0) return '0 Bytes';
  const k = 1024;
  const sizes = ['Bytes', 'KB', 'MB', 'GB'];
  const i = Math.floor(Math.log(bytes) / Math.log(k));
  return parseFloat((bytes / Math.pow(k, i)).toFixed(2)) + ' ' + sizes[i];
}

// Firmware upload initialization moved to main DOMContentLoaded handler above

// Theme Toggle Functions
// The dashboard is dark by default (bare :root). Light mode is opt-in and
// marked with data-theme="light" on <html>.
function applyTheme(theme) {
  const html = document.documentElement;
  if (theme === 'light') {
    html.setAttribute('data-theme', 'light');
  } else {
    html.removeAttribute('data-theme');
  }
  updateThemeIcon(theme);
}

function toggleTheme() {
  const isLight = document.documentElement.getAttribute('data-theme') === 'light';
  const newTheme = isLight ? 'dark' : 'light';
  applyTheme(newTheme);
  localStorage.setItem('theme', newTheme);
}

function updateThemeIcon(theme) {
  const icon = document.getElementById('theme-icon');
  if (icon) {
    icon.textContent = theme === 'light' ? '☀️' : '🌙';
  }
}

function initializeTheme() {
  applyTheme(localStorage.getItem('theme') || 'dark');
}

// WiFi Reset Function
function resetWifi() {
  if (confirm('Are you sure you want to reset WiFi credentials? The device will restart and enter configuration mode.')) {
    // Show loading state
    const button = event.target.closest('button');
    const originalText = button.innerHTML;
    button.innerHTML = '<span class="icon">⏳</span> Resetting...';
    button.disabled = true;
    
    fetch('/api/reset_wifi', {
      method: 'POST'
    })
    .then(response => {
      if (response.ok) {
        alert('WiFi credentials have been reset. The device will restart in configuration mode.');
      } else {
        throw new Error('Failed to reset WiFi');
      }
    })
    .catch(error => {
      console.error('Error resetting WiFi:', error);
      alert('Failed to reset WiFi credentials. Please try again.');
      
      // Restore button state
      button.innerHTML = originalText;
      button.disabled = false;
    });
  }
}

// Auto-provisioning functions
function loadAutoProvisioningState() {
  fetch('/api/auto_provisioning')
    .then(response => response.json())
    .then(data => {
      const toggle = document.getElementById('auto-provisioning-toggle');
      if (toggle) {
        toggle.checked = data.enable_auto_provisioning;
      }
    })
    .catch(error => {
      console.error('Error loading auto-provisioning state:', error);
    });
}

function toggleAutoProvisioning(enabled) {
  const toggle = document.getElementById('auto-provisioning-toggle');
  const originalState = toggle.checked;
  
  // Temporarily disable the toggle to prevent multiple requests
  toggle.disabled = true;
  
  fetch('/api/auto_provisioning', {
    method: 'POST',
    headers: {
      'Content-Type': 'application/json',
    },
    body: JSON.stringify({
      enable_auto_provisioning: enabled
    })
  })
  .then(response => {
    if (response.ok) {
      return response.json();
    } else {
      throw new Error('Failed to update auto-provisioning setting');
    }
  })
  .then(data => {
    // Update the toggle to reflect the actual state
    toggle.checked = data.enable_auto_provisioning;
    
    const statusMessage = enabled 
      ? 'Auto-provisioning enabled - new BLE Mesh devices will be automatically provisioned'
      : 'Auto-provisioning disabled - devices must be manually provisioned';
    
    showToast(statusMessage, 'success');
  })
  .catch(error => {
    console.error('Error updating auto-provisioning:', error);
    
    // Restore the original state
    toggle.checked = originalState;
    
    showToast('Failed to update auto-provisioning setting', 'error');
  })
  .finally(() => {
    toggle.disabled = false;
  });
}

function loadMeshGroupAddr() {
  fetch('/api/mesh/settings')
    .then(r => r.json())
    .then(data => renderGroupAddrList(data.group_addrs || []))
    .catch(err => console.error('Error loading mesh settings:', err));
}

function renderGroupAddrList(addrs) {
  const list = document.getElementById('group-addr-list');
  if (!list) return;
  list.innerHTML = '';
  addrs.forEach(addr => {
    const chip = document.createElement('span');
    chip.className = 'group-addr-chip';
    chip.textContent = addr;
    const removeBtn = document.createElement('button');
    removeBtn.type = 'button';
    removeBtn.textContent = '\u00d7';
    removeBtn.title = 'Remove';
    removeBtn.onclick = () => removeMeshGroupAddr(addr);
    chip.appendChild(removeBtn);
    list.appendChild(chip);
  });
}

function addMeshGroupAddr() {
  const input = document.getElementById('group-addr-input');
  const raw = input ? input.value.trim() : '';
  if (!raw) {
    showToast('Enter a group address first', 'error');
    return;
  }
  const parsed = parseInt(raw, 16);
  if (isNaN(parsed) || parsed < 0 || parsed > 0xFFFF) {
    showToast('Invalid group address — use hex format like 0xC000', 'error');
    return;
  }
  fetch('/api/mesh/settings', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ group_addr: parsed })
  })
  .then(r => r.ok ? r.json() : r.text().then(t => { throw new Error(t || `HTTP ${r.status}`); }))
  .then(data => {
    if (data.success) {
      input.value = '';
      renderGroupAddrList(data.group_addrs || []);
      showToast('Group address added', 'success');
    } else {
      showToast('Failed to add group address', 'error');
    }
  })
  .catch(err => showToast('Failed to add group address: ' + err.message, 'error'));
}

function removeMeshGroupAddr(addr) {
  fetch('/api/mesh/settings/remove', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ group_addr: addr })
  })
  .then(r => r.ok ? r.json() : r.text().then(t => { throw new Error(t || `HTTP ${r.status}`); }))
  .then(data => {
    if (data.success) {
      renderGroupAddrList(data.group_addrs || []);
      showToast('Group address removed', 'success');
    } else {
      showToast('Failed to remove group address', 'error');
    }
  })
  .catch(err => showToast('Failed to remove group address: ' + err.message, 'error'));
}
