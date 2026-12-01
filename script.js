/**
 * CityPulse — Coimbatore Smart Traffic Congestion Simulator
 * File: script.js
 *
 * Application controller: UI state, view switching and rendering. Routing and
 * simulation state come from the routing engine via api.js; drawing is done by
 * map.js. No routing logic lives in the browser.
 */

const LEVELS = ["low", "moderate", "high", "severe"];
const LEVEL_RANK = { low: 0, moderate: 1, high: 2, severe: 3 };

const CORRIDORS = {
  AVN: "Avinashi Road",
  CTR: "City centre",
  TRC: "Trichy Road",
  MTP: "Mettupalayam Road (NH 181)",
  STY: "Sathy Road / NH 209",
  RNG: "Ring links",
  WST: "Western links",
  STH: "Southern links",
  VLP: "Pollachi – Valparai"
};

// First child of a .styled-select: shows the chosen option in browsers with customizable
// <select> (style.css truncates it). Other browsers' parsers drop it.
const SELECT_BUTTON = "<button><selectedcontent></selectedcontent></button>";

const esc = TrafficMap.esc;
const fmtMin = TrafficMap.minutes;
const $ = id => document.getElementById(id);

const App = {
  api: null,
  map: null,
  engine: null,
  connected: false,

  locations: [],
  locationById: {},
  roads: [],          // full road objects (geometry + current state)
  roadById: {},
  events: [],

  routeData: null,    // last engine response for /api/route
  selectedRouteId: "recommended",
  view: "dashboard",

  settings: {
    apiUrl: CityPulseConfig.API_BASE_URL,
    basemap: CityPulseConfig.MAP.defaultBasemap,
    showRoads: true,
    showLabels: false,   // label every location (route locations are always labelled)
    speedup: 120
  },

  /* ================================================================ boot */

  init() {
    this.loadSettings();
    this.api = new CityPulseAPI(this.settings.apiUrl, CityPulseConfig.REQUEST_TIMEOUT_MS);

    if (typeof L === "undefined") {
      this.showBanner("Map library failed to load", "Leaflet could not be downloaded from unpkg.com. Check your internet connection and reload.");
    } else {
      this.map = new TrafficMap($("map"), {
        onSetEndpoint: (id, role) => this.setEndpointFromMap(id, role),
        onRouteClick: id => this.selectRoute(id),
        onVehicleProgress: p => this.renderPlayback(p)
      });
      this.map.init();
      this.map.setBasemap(this.settings.basemap);
      this.map.setLabelsVisible(this.settings.showLabels);
      this.map.setAnimationSpeedup(this.settings.speedup);
    }

    this.bindEvents();
    this.applyViewFromHash();
    window.addEventListener("hashchange", () => this.applyViewFromHash());
    this.connect();
  },

  loadSettings() {
    try {
      const saved = JSON.parse(localStorage.getItem(CityPulseConfig.STORAGE_KEY) || "null");
      if (saved) Object.assign(this.settings, saved);
    } catch (e) { /* storage unavailable: keep defaults */ }
    const override = new URLSearchParams(location.search).get("api");
    if (override) this.settings.apiUrl = override;
  },

  saveSettings() {
    try { localStorage.setItem(CityPulseConfig.STORAGE_KEY, JSON.stringify(this.settings)); } catch (e) { /* ignore */ }
  },

  /** Health check + network download. Shows a clear error state on failure. */
  async connect() {
    this.setEngineChip("pending", "Connecting…");
    this.setControlsEnabled(false);
    $("btn-retry").disabled = true;
    try {
      this.engine = await this.api.getHealth();
      const [locData, roadData] = await Promise.all([this.api.getLocations(), this.api.getRoads()]);
      this.setNetwork({ locations: locData.locations, roads: roadData.roads });
      this.connected = true;
      this.hideBanner();
      const cpp = this.engine.engine === "cpp";
      this.setEngineChip(cpp ? "ok" : "mock", cpp ? "C++ engine" : `Engine: ${this.engine.engine}`);
      this.setControlsEnabled(true);
      this.renderEngineInfo();
      await this.refreshEvents();
      await this.findRoute({ keepSelection: true });
    } catch (err) {
      this.connected = false;
      this.handleApiError(err);
    } finally {
      $("btn-retry").disabled = false;
    }
  },

  handleApiError(err, context) {
    if (err && (err.kind === "network" || err.kind === "timeout")) {
      this.connected = false;
      this.setEngineChip("offline", "Engine offline");
      this.setControlsEnabled(false);
      this.showBanner("Routing engine unavailable",
        `${err.message} Start the C++ backend with: backend\\build\\citypulse_server.exe (see README.md), or set the URL in Settings.`);
      this.renderEngineInfo();
      return;
    }
    const msg = (err && err.message) || "Unexpected error.";
    if (context === "planner") this.showFieldError("planner-error", msg);
    else this.toast(msg, "error");
  },

  setNetwork(network) {
    this.locations = network.locations.slice().sort((a, b) => a.name.localeCompare(b.name));
    this.locationById = {};
    this.locations.forEach(l => { this.locationById[l.id] = l; });
    this.roads = network.roads;
    this.roadById = {};
    this.roads.forEach(r => { this.roadById[r.id] = r; });

    this.populateLocationSelects();
    if (this.map) {
      this.map.setLocations(network.locations);
      this.map.setRoads(this.roads);
      this.map.setRoadsVisible(this.settings.showRoads);
      this.map.setEndpoints($("sel-from").value, $("sel-to").value);
    }
    this.renderMetrics();
    this.renderAnalytics();
  },

  /** Merge state-only road objects (no geometry) into the full road list. */
  applyRoadStates(states) {
    states.forEach(s => {
      const r = this.roadById[s.id];
      if (r) Object.assign(r, s);
    });
    if (this.map) this.map.updateRoadStates(states);
    this.renderMetrics();
    this.renderAnalytics();
  },

  /* ============================================================== events */

  bindEvents() {
    document.querySelectorAll(".nav-tab").forEach(tab =>
      tab.addEventListener("click", () => { location.hash = tab.dataset.view; }));
    document.querySelectorAll("[data-view-link]").forEach(el =>
      el.addEventListener("click", e => { e.preventDefault(); location.hash = el.dataset.viewLink; }));

    $("btn-retry").addEventListener("click", () => this.connect());

    // Planner
    $("planner-form").addEventListener("submit", e => { e.preventDefault(); this.findRoute({ fit: true }); });
    $("btn-swap").addEventListener("click", () => this.swapEndpoints());
    ["sel-from", "sel-to"].forEach(id => $(id).addEventListener("change", () => {
      this.validatePlanner();
      if (this.map) this.map.setEndpoints($("sel-from").value, $("sel-to").value);
    }));
    document.querySelectorAll("input[name=vehicle]").forEach(r =>
      r.addEventListener("change", () => { if (this.map) this.map.setVehicleType(this.formValue("vehicle")); }));

    // Playback
    const togglePlay = () => {
      if (!this.map) return;
      if (this.map.vehicle.state === "playing") this.map.pauseVehicle(); else this.map.playVehicle();
    };
    $("btn-play").addEventListener("click", togglePlay);
    $("mv-play").addEventListener("click", togglePlay);
    $("btn-restart").addEventListener("click", () => { if (this.map) { this.map.stopVehicle(); this.map.playVehicle(); } });

    // Map search
    $("map-search").addEventListener("change", e => this.searchLocation(e.target.value));
    $("map-search").addEventListener("keydown", e => {
      if (e.key === "Enter") { e.preventDefault(); this.searchLocation(e.target.value); }
    });

    // Analytics + settings
    $("btn-analytics-refresh").addEventListener("click", () => this.refreshAnalytics());
    this.bindSettings();
  },

  formValue(name) {
    const el = document.querySelector(`input[name=${name}]:checked`);
    return el ? el.value : null;
  },

  setControlsEnabled(on) {
    ["sel-from", "sel-to", "btn-swap", "btn-find"].forEach(id => { $(id).disabled = !on; });
  },

  /* ================================================================ views */

  applyViewFromHash() {
    const v = location.hash.replace("#", "");
    this.switchView(["dashboard", "map", "analytics", "settings"].includes(v) ? v : "dashboard");
  },

  switchView(view) {
    this.view = view;
    document.querySelectorAll(".nav-tab").forEach(tab => {
      const on = tab.dataset.view === view;
      tab.classList.toggle("active", on);
      tab.setAttribute("aria-selected", String(on));
      tab.tabIndex = on ? 0 : -1;
    });
    document.querySelectorAll(".view").forEach(el => { el.hidden = el.id !== `view-${view}`; });

    if (this.map) {
      if (view === "map") this.map.moveTo($("map-slot-full"));
      else if (view === "dashboard") this.map.moveTo($("map-slot-dashboard"));
    }
    if (view === "analytics") this.refreshAnalytics();
    if (view === "settings") this.renderSettings();
    window.scrollTo(0, 0);
  },

  /* ============================================================== planner */

  populateLocationSelects() {
    const byZone = {};
    this.locations.forEach(l => { (byZone[l.zone] = byZone[l.zone] || []).push(l); });
    const zones = Object.keys(byZone).sort();
    const options = zones.map(z =>
      `<optgroup label="${esc(z)} zone">${byZone[z].map(l => `<option value="${esc(l.id)}">${esc(l.name)}</option>`).join("")}</optgroup>`).join("");

    ["sel-from", "sel-to"].forEach((id, i) => {
      const sel = $(id);
      const previous = sel.value || (i === 0 ? CityPulseConfig.DEFAULT_FROM : CityPulseConfig.DEFAULT_TO);
      sel.innerHTML = SELECT_BUTTON + `<option value="">${i === 0 ? "Choose origin" : "Choose destination"}</option>` + options;
      sel.value = this.locationById[previous] ? previous : "";
    });
    $("location-list").innerHTML = this.locations.map(l => `<option value="${esc(l.name)}"></option>`).join("");
  },

  validatePlanner() {
    const from = $("sel-from").value, to = $("sel-to").value;
    let msg = "";
    if (!from && !to) msg = "Choose an origin and a destination.";
    else if (!from) msg = "Choose an origin.";
    else if (!to) msg = "Choose a destination.";
    else if (from === to) msg = "Origin and destination must be different locations.";
    $("sel-from").setAttribute("aria-invalid", String(!from || (from === to && !!to)));
    $("sel-to").setAttribute("aria-invalid", String(!to || from === to));
    if (msg) this.showFieldError("planner-error", msg); else this.hideFieldError("planner-error");
    return !msg;
  },

  swapEndpoints() {
    const from = $("sel-from"), to = $("sel-to");
    [from.value, to.value] = [to.value, from.value];
    this.validatePlanner();
    if (this.map) this.map.setEndpoints(from.value, to.value);
    if (from.value && to.value && from.value !== to.value) this.findRoute({ fit: true });
  },

  setEndpointFromMap(id, role) {
    const sel = $(role === "origin" ? "sel-from" : "sel-to");
    sel.value = id;
    if (this.map) this.map.setEndpoints($("sel-from").value, $("sel-to").value);
    if (this.validatePlanner()) this.findRoute({ fit: true });
  },

  /**
   * Ask the engine for a route. options: fit (zoom map to the route),
   * keepSelection (stay on the alternative if one still exists).
   */
  async findRoute(options) {
    options = options || {};
    if (!this.connected || !this.validatePlanner()) return;
    const btn = $("btn-find");
    btn.disabled = true;
    btn.classList.add("is-loading");
    btn.querySelector("span").textContent = "Finding route…";
    try {
      const data = await this.api.requestRoute(this.routeRequest());
      this.applyRouteData(data, options);
    } catch (err) {
      this.clearRoute();
      this.handleApiError(err, "planner");
    } finally {
      btn.disabled = !this.connected;
      btn.classList.remove("is-loading");
      btn.querySelector("span").textContent = "Find route";
    }
  },

  /** The planner's current request, in the engine's format. */
  routeRequest() {
    return {
      source: $("sel-from").value,
      destination: $("sel-to").value,
      mode: this.formValue("mode"),
      vehicleType: this.formValue("vehicle")
    };
  },

  /** Show a route plan returned by the engine's /api/route. */
  applyRouteData(data, options) {
    options = options || {};
    this.hideFieldError("planner-error");
    const keepAlt = options.keepSelection && this.selectedRouteId === "alternative" && data.alternative;
    this.routeData = data;
    this.selectedRouteId = keepAlt ? "alternative" : "recommended";
    if (this.map) this.map.setVehicleType(data.vehicleType);
    this.renderRoute(options.fit);
  },

  clearRoute() {
    this.routeData = null;
    if (this.map) this.map.clearRoutes();
    this.renderRoute(false);
  },

  selectedRoute() {
    if (!this.routeData) return null;
    return this.selectedRouteId === "alternative" && this.routeData.alternative
      ? this.routeData.alternative : this.routeData.recommended;
  },

  otherRoute() {
    if (!this.routeData) return null;
    return this.selectedRouteId === "alternative" ? this.routeData.recommended : this.routeData.alternative;
  },

  selectRoute(id) {
    if (!this.routeData || (id === "alternative" && !this.routeData.alternative)) return;
    if (id === this.selectedRouteId) return;
    this.selectedRouteId = id;
    this.renderRoute(false);
  },

  /* ============================================================ rendering */

  pill(level, extra) {
    const meta = CityPulseConfig.CONGESTION[level] || { label: level };
    return `<span class="pill lvl-${esc(level)}"><i class="lvl-swatch lvl-${esc(level)}"></i>${esc(meta.label)}${extra ? ` · ${esc(extra)}` : ""}</span>`;
  },

  renderRoute(fit) {
    const sel = this.selectedRoute();
    const other = this.otherRoute();
    if (this.map) {
      if (sel) this.map.setRoutes(sel, other, { fit });
      this.map.setEndpoints($("sel-from").value, $("sel-to").value);
    }
    this.renderRouteOptions();
    this.renderRouteDetail();
    this.renderSegments();
    this.renderMetrics();
    this.renderMapViewBar();
  },

  renderRouteOptions() {
    const box = $("route-options");
    if (!this.routeData) {
      box.innerHTML = `<p class="empty">No route yet. Choose an origin and destination, then select <strong>Find route</strong>.</p>`;
      return;
    }
    const { recommended, alternative, mode } = this.routeData;
    const card = (route, title, badge) => {
      const selected = route.id === this.selectedRouteId;
      const via = route.pathNames.slice(1, -1);
      return `
        <button type="button" class="route-option ${selected ? "is-selected" : ""}" role="radio" aria-checked="${selected}" data-route="${route.id}">
          <span class="route-option-head">
            <span class="route-line ${selected ? "line-selected" : "line-other"}" aria-hidden="true"></span>
            <span class="route-option-title">${title}</span>
            ${badge ? `<span class="badge">${badge}</span>` : ""}
            <span class="route-option-state">${selected ? '<svg class="icon"><use href="#i-check"/></svg>Selected' : "Select"}</span>
          </span>
          <span class="route-option-via">${via.length ? "via " + via.map(esc).join(", ") : "Direct road"}</span>
          <span class="route-option-stats">
            <strong>${fmtMin(route.durationMinutes)}</strong><span>${route.distanceKm} km</span>${this.pill(route.congestion)}
          </span>
        </button>`;
    };
    box.innerHTML = card(recommended, "Recommended", mode === "shortest" ? "Shortest" : "Fastest") +
      (alternative ? card(alternative, "Alternative", "") :
        `<p class="empty empty-inline">No distinct alternative route exists between these locations.</p>`);
    box.querySelectorAll(".route-option").forEach(b => b.addEventListener("click", () => this.selectRoute(b.dataset.route)));
  },

  renderRouteDetail() {
    const box = $("route-detail");
    const r = this.selectedRoute();
    if (!r) { box.hidden = true; return; }
    const o = this.otherRoute();
    let compare = "No alternative to compare.";
    if (o) {
      const dKm = Math.round((r.distanceKm - o.distanceKm) * 10) / 10;
      const dMin = Math.round(r.durationMinutes - o.durationMinutes);
      const km = dKm === 0 ? "same distance" : `${Math.abs(dKm)} km ${dKm < 0 ? "shorter" : "longer"}`;
      const min = dMin === 0 ? "same time" : `${Math.abs(dMin)} min ${dMin < 0 ? "faster" : "slower"}`;
      compare = `${km}, ${min} than the ${o.id === "alternative" ? "alternative" : "recommended"} route`;
    }
    const ambulance = this.routeData.vehicleType === "ambulance";
    const delay = r.delayMinutes > 0.05 ? "+" + fmtMin(r.delayMinutes) : "None";
    box.hidden = false;
    box.innerHTML = `
      <h3 class="subhead">Selected route details <span class="tag-sim">Simulated</span></h3>
      <dl class="stat-grid">
        <div><dt>Distance</dt><dd>${r.distanceKm} km</dd></div>
        <div><dt>Est. time</dt><dd>${fmtMin(r.durationMinutes)}</dd></div>
        <div><dt>Avg speed</dt><dd>${r.averageSpeedKmh} km/h</dd></div>
        <div><dt>Segments</dt><dd>${r.segmentCount}</dd></div>
        <div><dt>Congestion</dt><dd>${this.pill(r.congestion)}</dd></div>
        <div><dt>Delay</dt><dd>${delay}</dd></div>
      </dl>
      <p class="compare">${esc(compare)}</p>
      <p class="note ${ambulance ? "note-amb" : ""}">
        <svg class="icon"><use href="#${ambulance ? "i-ambulance" : "i-info"}"/></svg>
        <span>${esc(this.routeData.vehicleProfile || "")}</span>
      </p>
      <details class="cost-model">
        <summary>How the engine chose this route</summary>
        <p>${esc(this.routeData.costModel || "")}</p>
      </details>`;
  },

  renderSegments() {
    const body = $("seg-table").querySelector("tbody");
    const r = this.selectedRoute();
    if (!r) {
      body.innerHTML = `<tr><td colspan="6" class="empty">Find a route to see its road segments.</td></tr>`;
      $("seg-meta").textContent = "";
      return;
    }
    $("seg-meta").textContent = `${r.id === "alternative" ? "Alternative" : "Recommended"} · ${r.segmentCount} segments`;
    body.innerHTML = r.segments.map((s, i) => `
      <tr data-road="${esc(s.roadId)}">
        <td class="num muted">${i + 1}</td>
        <td>${esc(s.name)}</td>
        <td class="muted">${esc(this.locName(s.from))} → ${esc(this.locName(s.to))}</td>
        <td class="num">${s.distanceKm} km</td>
        <td class="num">${fmtMin(s.timeMinutes)}</td>
        <td>${this.pill(s.congestion)}</td>
      </tr>`).join("");
  },

  locName(id) {
    return this.locationById[id] ? this.locationById[id].name : id;
  },

  networkSummary() {
    const kmBy = { low: 0, moderate: 0, high: 0, severe: 0 };
    let weighted = 0;
    this.roads.forEach(r => {
      kmBy[r.congestion] += r.distanceKm;
      weighted += LEVEL_RANK[r.congestion] * r.distanceKm;
    });
    const totalKm = Object.values(kmBy).reduce((a, b) => a + b, 0);
    const score = totalKm ? weighted / totalKm : 0;
    const overall = score < 0.5 ? "low" : score < 1.25 ? "moderate" : score < 2 ? "high" : "severe";
    return { total: this.roads.length, kmBy, totalKm, overall };
  },

  renderMetrics() {
    if (!this.roads.length) return;
    const s = this.networkSummary();
    $("m-locations").textContent = this.locations.length;
    $("m-roads").textContent = s.total;
    $("m-roads-sub").textContent = `${s.totalKm.toFixed(0)} km modelled network`;

    $("m-congestion").innerHTML = this.pill(s.overall);
    $("m-congestion-bar").innerHTML = LEVELS.map(k =>
      s.kmBy[k] ? `<span class="lvl-fill-${k}" style="flex-grow:${s.kmBy[k].toFixed(1)}" title="${CityPulseConfig.CONGESTION[k].label}: ${s.kmBy[k].toFixed(1)} km"></span>` : "").join("");
    $("m-congestion-sub").textContent = "Length-weighted across all roads";

    const r = this.selectedRoute();
    $("m-eta").textContent = r ? fmtMin(r.durationMinutes) : "–";
    $("m-eta-sub").textContent = r
      ? `${r.distanceKm} km · ${r.id === "alternative" ? "Alternative" : "Recommended"} route`
      : "No route selected";
  },

  renderMapViewBar() {
    const r = this.selectedRoute();
    $("mv-route").textContent = r ? `${r.pathNames[0]} → ${r.pathNames[r.pathNames.length - 1]}` : "None";
    $("mv-distance").textContent = r ? `${r.distanceKm} km` : "–";
    $("mv-time").textContent = r ? fmtMin(r.durationMinutes) : "–";
    $("mv-congestion").innerHTML = r ? this.pill(r.congestion) : "–";
  },

  renderPlayback(p) {
    const labels = {
      unavailable: "No route", idle: "Ready", playing: "Playing", paused: "Paused", finished: "Arrived"
    };
    let status = labels[p.state] || "";
    if (p.state === "playing" || p.state === "paused") status += ` · ${fmtMin(p.remainingMinutes)} left`;
    $("playback-status").textContent = status;
    $("playback-fill").style.width = `${(p.fraction * 100).toFixed(1)}%`;
    const playing = p.state === "playing";
    [$("btn-play"), $("mv-play")].forEach(b => {
      b.disabled = p.state === "unavailable";
      b.querySelector("use").setAttribute("href", playing ? "#i-pause" : "#i-play");
      b.querySelector("span").textContent = playing ? "Pause" : p.state === "finished" ? "Replay" : "Play";
    });
    $("btn-restart").disabled = p.state === "unavailable" || p.state === "idle";
  },

  /* =============================================================== events */

  async refreshEvents() {
    try {
      const data = await this.api.getEvents(50);
      this.events = data.events;
      this.renderEvents();
    } catch (err) {
      this.handleApiError(err);
    }
  },

  eventTime(iso) {
    const d = new Date(iso);
    return isNaN(d) ? "" : d.toLocaleTimeString([], { hour: "2-digit", minute: "2-digit", second: "2-digit" });
  },

  severityBadge(sev) {
    const label = { info: "Info", low: "Low", moderate: "Moderate", high: "High", severe: "Severe" }[sev] || sev;
    return `<span class="sev sev-${esc(sev)}">${esc(label)}</span>`;
  },

  renderEvents() {
    const list = $("event-list");
    if (!this.events.length) {
      list.innerHTML = `<li class="empty">No events yet.</li>`;
    } else {
      list.innerHTML = this.events.slice(0, 6).map(e => `
        <li class="event">
          <div class="event-top">${this.severityBadge(e.severity)}<time datetime="${esc(e.timestamp)}">${this.eventTime(e.timestamp)}</time></div>
          <div class="event-title">${esc(e.title)}</div>
          <div class="event-detail">${esc(e.detail)}</div>
        </li>`).join("");
    }
    this.renderEventTable();
  },

  renderEventTable() {
    const body = $("an-events").querySelector("tbody");
    $("an-events-meta").textContent = `${this.events.length} event${this.events.length === 1 ? "" : "s"} this session`;
    body.innerHTML = this.events.length ? this.events.map(e => `
      <tr><td class="nowrap muted">${this.eventTime(e.timestamp)}</td><td>${this.severityBadge(e.severity)}</td>
      <td>${esc(e.title)}</td><td class="muted">${esc(e.detail)}</td></tr>`).join("")
      : `<tr><td colspan="4" class="empty">No events yet.</td></tr>`;
  },

  /* ============================================================ analytics */

  async refreshAnalytics() {
    if (!this.connected) { this.renderAnalytics(); return; }
    try {
      const data = await this.api.getRoads();
      this.applyRoadStates(data.roads);
      await this.refreshEvents();
    } catch (err) {
      this.handleApiError(err);
    }
  },

  renderAnalytics() {
    if (!this.roads.length) {
      $("an-kpis").innerHTML = `<p class="empty">Connect to the routing engine to see network analytics.</p>`;
      return;
    }
    const s = this.networkSummary();
    const kpi = (label, value, sub) =>
      `<div class="metric"><div class="metric-head">${label}</div><div class="metric-value">${value}</div><div class="metric-sub">${sub}</div></div>`;
    const congested = this.roads.filter(r => LEVEL_RANK[r.congestion] >= LEVEL_RANK.high).length;
    $("an-kpis").innerHTML =
      kpi("Roads", s.total, `${this.locations.length} locations connected`) +
      kpi("Network length", `${s.totalKm.toFixed(0)}<span class="metric-unit"> km</span>`, "Modelled road links") +
      kpi("Congested roads", congested, "High or severe congestion") +
      kpi("Overall congestion", this.pill(s.overall), "Length-weighted, all roads");

    // Congestion by length: one bar per level, labelled with km and share
    const max = Math.max.apply(null, Object.values(s.kmBy)) || 1;
    $("an-dist").innerHTML = `<div class="hbars">` + LEVELS.map(k => {
      const km = s.kmBy[k];
      const pct = s.totalKm ? (km / s.totalKm) * 100 : 0;
      return `
        <div class="hbar" title="${CityPulseConfig.CONGESTION[k].label}: ${km.toFixed(1)} km (${pct.toFixed(0)}%)">
          <span class="hbar-label">${this.pill(k)}</span>
          <span class="hbar-track"><span class="hbar-fill lvl-fill-${k}" style="width:${km > 0 ? `max(2px, ${(km / max) * 100}%)` : "0"}"></span></span>
          <span class="hbar-value">${km.toFixed(1)} km <span class="muted">${pct.toFixed(0)}%</span></span>
        </div>`;
    }).join("") + `</div><p class="hint">Note: the network includes long district highways, so length shares favour rural roads.</p>`;

    // Corridors table: free-flow vs the engine's current simulated time (regular vehicle)
    const rows = Object.keys(CORRIDORS).map(k => {
      const rs = this.roads.filter(r => r.id.split("-")[1] === k);
      if (!rs.length) return "";
      let len = 0, ff = 0, cur = 0, worst = "low";
      rs.forEach(r => {
        len += r.distanceKm;
        ff += r.freeFlowMinutes;
        cur += r.currentTimeMinutes;
        if (LEVEL_RANK[r.congestion] > LEVEL_RANK[worst]) worst = r.congestion;
      });
      const ratio = ff ? cur / ff : 1;
      const width = Math.min(100, ((ratio - 1) / 2) * 100);
      return `
        <tr>
          <td>${esc(CORRIDORS[k])}</td>
          <td class="num">${rs.length}</td>
          <td class="num">${len.toFixed(1)} km</td>
          <td class="num">${fmtMin(ff)}</td>
          <td class="num">${fmtMin(cur)}</td>
          <td><span class="ratio"><span class="ratio-track"><span class="ratio-fill" style="width:${width}%"></span></span>${ratio.toFixed(2)}×</span></td>
          <td>${this.pill(worst)}</td>
        </tr>`;
    }).join("");
    $("an-corridors").querySelector("tbody").innerHTML = rows;
    this.renderEventTable();
  },

  /* ============================================================= settings */

  bindSettings() {
    const basemapSel = $("set-basemap");
    const bm = CityPulseConfig.MAP.basemaps;
    basemapSel.innerHTML = Object.keys(bm).map(k => `<option value="${k}">${esc(bm[k].label)}</option>`).join("");

    basemapSel.addEventListener("change", e => {
      this.settings.basemap = e.target.value;
      if (this.map) this.map.setBasemap(e.target.value);
      this.saveSettings();
    });
    $("set-roads").addEventListener("change", e => {
      this.settings.showRoads = e.target.checked;
      if (this.map) this.map.setRoadsVisible(e.target.checked);
      this.saveSettings();
    });
    $("set-labels").addEventListener("change", e => {
      this.settings.showLabels = e.target.checked;
      if (this.map) this.map.setLabelsVisible(e.target.checked);
      this.saveSettings();
    });
    $("set-speed").addEventListener("change", e => {
      this.settings.speedup = Number(e.target.value);
      if (this.map) this.map.setAnimationSpeedup(this.settings.speedup);
      this.saveSettings();
    });
    $("btn-connect").addEventListener("click", () => {
      const url = $("set-api-url").value.trim();
      if (!/^https?:\/\/[^\s]+$/i.test(url)) { this.toast("Enter a full URL such as http://localhost:8080", "error"); return; }
      this.settings.apiUrl = url;
      this.api.setBaseUrl(url);
      this.saveSettings();
      this.routeData = null;
      this.connect();
    });
  },

  renderSettings() {
    $("set-api-url").value = this.settings.apiUrl;
    $("set-basemap").value = this.map ? this.map.activeBasemapKey : this.settings.basemap;
    $("set-roads").checked = this.settings.showRoads;
    $("set-labels").checked = this.settings.showLabels;
    $("set-speed").value = String(this.settings.speedup);
    this.renderEngineInfo();
  },

  renderEngineInfo() {
    const box = $("engine-info");
    if (!this.connected || !this.engine) {
      box.innerHTML = `<div><dt>Status</dt><dd><span class="sev sev-severe">Not connected</span></dd></div>`;
      return;
    }
    const e = this.engine;
    box.innerHTML = `
      <div><dt>Status</dt><dd><span class="sev sev-info">Connected</span></dd></div>
      <div><dt>Engine</dt><dd>${esc(e.engineName || e.engine)} ${esc(e.version || "")}</dd></div>
      <div><dt>Algorithm</dt><dd>${esc(e.algorithm || "–")}</dd></div>
      <div><dt>Network</dt><dd>${e.locations} locations, ${e.roads} roads</dd></div>
      <div><dt>Data</dt><dd>${esc(e.dataNote || "")}</dd></div>
      ${e.engine !== "cpp" ? `<div class="kv-note"><dt>Note</dt><dd>This server does not report itself as the C++ engine.</dd></div>` : ""}`;
  },

  /* ================================================================== misc */

  searchLocation(query) {
    const q = String(query || "").trim().toLowerCase();
    if (!q) return;
    const match = this.locations.find(l => l.name.toLowerCase() === q) ||
      this.locations.find(l => l.name.toLowerCase().startsWith(q)) ||
      this.locations.find(l => l.name.toLowerCase().includes(q));
    if (match && this.map) {
      this.map.panToLocation(match.id);
      $("map-search").value = "";
    } else {
      this.toast(`No supported location matches “${query}”.`, "error");
    }
  },

  setEngineChip(state, text) {
    const chip = $("engine-chip");
    chip.className = `engine-chip is-${state}`;
    $("engine-chip-text").textContent = text;
    chip.title = state === "mock"
      ? "Connected to a routing server that is not the CityPulse C++ engine. Traffic is simulated."
      : state === "ok" ? "Connected to the CityPulse C++ routing engine. Traffic is simulated."
      : state === "offline" ? "The routing engine is not reachable." : "Connecting to the routing engine";
  },

  showBanner(title, msg) {
    $("app-banner-title").textContent = title;
    $("app-banner-msg").textContent = msg;
    $("app-banner").hidden = false;
  },

  hideBanner() {
    $("app-banner").hidden = true;
  },

  showFieldError(id, msg) {
    const el = $(id);
    el.textContent = msg;
    el.hidden = false;
  },

  hideFieldError(id) {
    $(id).hidden = true;
  },

  toast(msg, kind) {
    const t = $("toast");
    t.textContent = msg;
    t.className = `toast ${kind === "error" ? "toast-error" : ""}`;
    t.hidden = false;
    clearTimeout(this._toastTimer);
    this._toastTimer = setTimeout(() => { t.hidden = true; }, 3800);
  }
};

document.addEventListener("DOMContentLoaded", () => App.init());
