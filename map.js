/**
 * CityPulse — Coimbatore Smart Traffic Congestion Simulator
 * File: map.js
 *
 * Map rendering only (Leaflet + OpenStreetMap). Knows nothing about the API or
 * app state: the controller hands it locations, road states and routes, and it
 * reports user intent back through callbacks.
 *
 *  - Road and route lines use OSM road geometry returned by the routing engine.
 *  - Location labels are laid out with simple collision avoidance by priority.
 *  - One map instance is moved between the Dashboard and Map views.
 */

const SVG_NS = "http://www.w3.org/2000/svg";

class TrafficMap {
  /**
   * callbacks: {
   *   onSetEndpoint(locationId, "origin" | "destination"),
   *   onRouteClick(routeId),
   *   onVehicleProgress({ state, fraction, remainingMinutes })
   * }
   */
  constructor(element, callbacks) {
    this.el = element;
    this.cb = callbacks || {};
    this.map = null;
    this.basemaps = {};
    this.activeBasemap = null;

    this.locations = [];
    this.locationById = {};
    this.markers = {};
    this.roadLines = {};
    this.showRoads = true;
    this.showLabels = true;

    this.routes = { selected: null, other: null };
    this.endpoints = { origin: null, destination: null };

    this.vehicle = {
      marker: null, type: "regular", state: "idle",
      path: [], cumulative: [], totalKm: 0, durationMin: 0,
      travelledKm: 0, lastTs: 0, frame: 0, speedup: 120
    };
    this._labelFrame = 0;
  }

  /* ---------------------------------------------------------------- setup */

  init() {
    const cfg = CityPulseConfig.MAP;
    this.map = L.map(this.el, {
      center: cfg.center,
      zoom: cfg.zoom,
      minZoom: cfg.minZoom,
      maxZoom: cfg.maxZoom,
      maxBounds: cfg.maxBounds,
      maxBoundsViscosity: 0.8,
      zoomControl: false,
      attributionControl: true
    });
    this.map.attributionControl.setPrefix('<a href="https://leafletjs.com" target="_blank" rel="noopener">Leaflet</a>');
    this.map.attributionControl.addAttribution("Road geometry: OSRM");

    this.map.createPane("roads").style.zIndex = 410;
    this.map.createPane("routes").style.zIndex = 420;
    this.map.createPane("vehicle").style.zIndex = 640;

    this.roadRenderer = L.canvas({ pane: "roads", tolerance: 6 });
    this.roadLayer = L.layerGroup().addTo(this.map);
    this.routeLayer = L.layerGroup().addTo(this.map);
    this.markerLayer = L.layerGroup().addTo(this.map);
    this.vehicleLayer = L.layerGroup().addTo(this.map);

    Object.keys(cfg.basemaps).forEach(key => {
      const b = cfg.basemaps[key];
      this.basemaps[key] = L.tileLayer(b.url, {
        attribution: b.attribution,
        maxZoom: b.maxZoom,
        className: b.className || ""
      });
    });

    this._addControls();
    this.setBasemap(cfg.defaultBasemap);

    this.map.on("zoomend moveend", () => this.scheduleLabelLayout());
    if (window.ResizeObserver) {
      new ResizeObserver(() => {
        this.map.invalidateSize({ pan: false });
        this.scheduleLabelLayout();
      }).observe(this.el);
    }
  }

  _addControls() {
    L.control.zoom({ position: "bottomright" }).addTo(this.map);

    const self = this;
    const Recenter = L.Control.extend({
      options: { position: "bottomright" },
      onAdd() {
        const box = L.DomUtil.create("div", "leaflet-bar map-ctl-recenter");
        box.innerHTML =
          `<a href="#" role="button" title="Fit selected route" aria-label="Fit selected route" data-act="route">${TrafficMap.icon("route")}</a>` +
          `<a href="#" role="button" title="Recenter on Coimbatore" aria-label="Recenter on Coimbatore" data-act="city">${TrafficMap.icon("crosshair")}</a>`;
        L.DomEvent.disableClickPropagation(box);
        box.addEventListener("click", e => {
          const a = e.target.closest("a");
          if (!a) return;
          e.preventDefault();
          if (a.dataset.act === "route") self.fitRoute(); else self.recenter();
        });
        return box;
      }
    });
    new Recenter().addTo(this.map);

    const Basemaps = L.Control.extend({
      options: { position: "topright" },
      onAdd() {
        const box = L.DomUtil.create("div", "map-ctl-basemap");
        box.setAttribute("role", "group");
        box.setAttribute("aria-label", "Basemap");
        const cfg = CityPulseConfig.MAP.basemaps;
        box.innerHTML = Object.keys(cfg).map(k =>
          `<button type="button" data-basemap="${k}">${cfg[k].label.replace(" streets", "")}</button>`).join("");
        L.DomEvent.disableClickPropagation(box);
        box.addEventListener("click", e => {
          const b = e.target.closest("button");
          if (b) self.setBasemap(b.dataset.basemap);
        });
        self._basemapCtl = box;
        return box;
      }
    });
    new Basemaps().addTo(this.map);

    const Legend = L.Control.extend({
      options: { position: "bottomleft" },
      onAdd() {
        const box = L.DomUtil.create("div", "map-legend");
        const c = CityPulseConfig.CONGESTION;
        const r = CityPulseConfig.ROUTE_STYLE;
        const line = (color, dash, w) =>
          `<svg width="26" height="8" aria-hidden="true"><line x1="1" y1="4" x2="25" y2="4" stroke="${color}" stroke-width="${w || 4}" stroke-linecap="round" ${dash ? `stroke-dasharray="${dash}"` : ""}/></svg>`;
        box.innerHTML = `
          <button type="button" class="map-legend-toggle" aria-expanded="true">Legend</button>
          <div class="map-legend-body">
            <div class="map-legend-title">Simulated congestion</div>
            ${Object.keys(c).map(k =>
              `<div class="map-legend-row">${line(c[k].color)}<span>${c[k].label}</span></div>`).join("")}
            <div class="map-legend-title">Routes</div>
            <div class="map-legend-row">${line(r.selected.color, null, 5)}<span>Selected</span></div>
            <div class="map-legend-row">${line(r.alternative.color, r.alternative.dash, 4)}<span>Alternative</span></div>
          </div>`;
        L.DomEvent.disableClickPropagation(box);
        L.DomEvent.disableScrollPropagation(box);
        const toggle = box.querySelector(".map-legend-toggle");
        toggle.addEventListener("click", () => {
          const open = box.classList.toggle("collapsed") === false;
          toggle.setAttribute("aria-expanded", String(open));
        });
        if (window.matchMedia("(max-width: 640px)").matches) {
          box.classList.add("collapsed");
          toggle.setAttribute("aria-expanded", "false");
        }
        return box;
      }
    });
    new Legend().addTo(this.map);
  }

  static icon(name) {
    const paths = {
      route: '<circle cx="6" cy="19" r="2.5"/><circle cx="18" cy="5" r="2.5"/><path d="M8.5 19H16a3.5 3.5 0 0 0 0-7H8a3.5 3.5 0 0 1 0-7h7.5"/>',
      crosshair: '<circle cx="12" cy="12" r="7"/><path d="M12 2v3M12 19v3M2 12h3M19 12h3"/><circle cx="12" cy="12" r="1.5"/>'
    };
    return `<svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${paths[name]}</svg>`;
  }

  setBasemap(key) {
    if (!this.basemaps[key]) key = CityPulseConfig.MAP.defaultBasemap;
    if (this.activeBasemap) this.map.removeLayer(this.activeBasemap);
    this.activeBasemap = this.basemaps[key].addTo(this.map);
    this.activeBasemapKey = key;
    this.el.classList.toggle("is-satellite", key === "satellite");
    if (this._basemapCtl) {
      this._basemapCtl.querySelectorAll("button").forEach(b => {
        const on = b.dataset.basemap === key;
        b.classList.toggle("active", on);
        b.setAttribute("aria-pressed", String(on));
      });
    }
  }

  /** Re-parent the map element (Dashboard <-> Map view) and resize. */
  moveTo(container) {
    if (this.el.parentElement !== container) container.appendChild(this.el);
    requestAnimationFrame(() => {
      this.map.invalidateSize({ pan: false });
      this.scheduleLabelLayout();
    });
  }

  /* ------------------------------------------------------------ locations */

  setLocations(locations) {
    this.locations = locations;
    this.locationById = {};
    this.markerLayer.clearLayers();
    this.markers = {};

    locations.forEach(loc => {
      this.locationById[loc.id] = loc;
      const marker = L.marker([loc.lat, loc.lng], {
        icon: L.divIcon({
          className: "loc-icon",
          html: `<div class="loc-marker type-${loc.type}"><span class="loc-dot"></span><span class="loc-label">${TrafficMap.esc(loc.name)}</span></div>`,
          iconSize: [14, 14],
          iconAnchor: [7, 7]
        }),
        keyboard: true,
        title: loc.name,
        riseOnHover: true
      });
      marker.bindPopup(() => this._locationPopup(loc), { className: "cp-popup", maxWidth: 260, minWidth: 220 });
      marker.addTo(this.markerLayer);
      this.markers[loc.id] = marker;
    });
    this._applyEndpointClasses();
    this.scheduleLabelLayout();
  }

  _locationPopup(loc) {
    const box = document.createElement("div");
    box.className = "loc-popup";
    const role = this.endpoints.origin === loc.id ? "Current origin"
      : this.endpoints.destination === loc.id ? "Current destination" : "";
    box.innerHTML = `
      <div class="loc-popup-name">${TrafficMap.esc(loc.name)}</div>
      <div class="loc-popup-meta">${TrafficMap.esc(loc.zone)} zone${role ? ` · <strong>${role}</strong>` : ""}</div>
      <div class="loc-popup-tag">${TrafficMap.esc(loc.tag || "")}</div>
      <div class="loc-popup-coords">${loc.lat.toFixed(4)}° N, ${loc.lng.toFixed(4)}° E</div>
      <div class="loc-popup-actions">
        <button type="button" class="btn btn-sm btn-secondary" data-role="origin">Set as origin</button>
        <button type="button" class="btn btn-sm btn-secondary" data-role="destination">Set as destination</button>
      </div>`;
    box.querySelectorAll("button").forEach(btn => {
      btn.addEventListener("click", () => {
        this.map.closePopup();
        if (this.cb.onSetEndpoint) this.cb.onSetEndpoint(loc.id, btn.dataset.role);
      });
    });
    return box;
  }

  setEndpoints(originId, destinationId) {
    this.endpoints = { origin: originId, destination: destinationId };
    this._applyEndpointClasses();
    this.scheduleLabelLayout();
  }

  _applyEndpointClasses() {
    const onRoute = new Set(this.routes.selected ? this.routes.selected.pathIds : []);
    Object.keys(this.markers).forEach(id => {
      const el = this.markers[id].getElement();
      if (!el) return;
      const m = el.querySelector(".loc-marker");
      m.classList.toggle("is-origin", id === this.endpoints.origin);
      m.classList.toggle("is-destination", id === this.endpoints.destination);
      m.classList.toggle("is-on-route", onRoute.has(id));
      this.markers[id].setZIndexOffset(id === this.endpoints.origin || id === this.endpoints.destination ? 1000 : onRoute.has(id) ? 500 : 0);
    });
  }

  panToLocation(id) {
    const loc = this.locationById[id];
    if (!loc) return;
    this.map.flyTo([loc.lat, loc.lng], Math.max(this.map.getZoom(), 14), { duration: 0.8 });
    this.map.once("moveend", () => this.markers[id] && this.markers[id].openPopup());
  }

  /** on: label every network location (collision-avoided); off: route locations only. */
  setLabelsVisible(on) {
    this.showLabels = on;
    this.scheduleLabelLayout();
  }

  scheduleLabelLayout() {
    if (this._labelFrame) return;
    this._labelFrame = requestAnimationFrame(() => {
      this._labelFrame = 0;
      this._layoutLabels();
    });
  }

  /** Greedy collision avoidance: place labels by priority, hide any that overlap. */
  _layoutLabels() {
    if (!this.map || !this.locations.length || !this.el.offsetWidth) return;
    const zoom = this.map.getZoom();
    const onRoute = new Set(this.routes.selected ? this.routes.selected.pathIds : []);
    const typeRank = { metro: 30, terminus: 25, transit: 20, hub: 20, town: 15 };
    const size = this.map.getSize();

    const candidates = this.locations.map(loc => {
      const isEnd = loc.id === this.endpoints.origin || loc.id === this.endpoints.destination;
      let priority = typeRank[loc.type] || 10;
      if (onRoute.has(loc.id)) priority += 50;
      if (isEnd) priority += 100;
      return { loc, priority, isEnd };
    }).sort((a, b) => b.priority - a.priority);

    const placed = [];
    candidates.forEach(c => {
      const marker = this.markers[c.loc.id];
      const el = marker && marker.getElement();
      if (!el) return;
      const label = el.querySelector(".loc-label");
      const p = this.map.latLngToContainerPoint([c.loc.lat, c.loc.lng]);
      const w = label.offsetWidth || c.loc.name.length * 7 + 12;
      const h = label.offsetHeight || 20;
      // Label sits to the right of the dot, vertically centred
      const box = { x1: p.x + 8, y1: p.y - h / 2 - 2, x2: p.x + 12 + w, y2: p.y + h / 2 + 2 };
      const offscreen = box.x2 < 0 || box.x1 > size.x || box.y2 < 0 || box.y1 > size.y;
      const minorAtLowZoom = zoom < 12 && c.priority < 25;
      const collides = placed.some(b => !(box.x2 < b.x1 || box.x1 > b.x2 || box.y2 < b.y1 || box.y1 > b.y2));
      // The OSM basemap already names neighbourhoods, so off-route locations are only
      // labelled when "label every location" is on (otherwise: hover / popup).
      const eligible = c.isEnd || onRoute.has(c.loc.id) || this.showLabels;
      const show = eligible && !offscreen && (c.isEnd || (!minorAtLowZoom && !collides));
      el.classList.toggle("label-hidden", !show);
      if (show) {
        placed.push(box);
        // Reserve the dot itself too so other labels don't cover it
        placed.push({ x1: p.x - 7, y1: p.y - 7, x2: p.x + 7, y2: p.y + 7 });
      }
    });
  }

  /* ---------------------------------------------------------------- roads */

  /** roads: full road objects including geometry (from /api/roads). */
  setRoads(roads) {
    this.roadLayer.clearLayers();
    this.roadLines = {};
    roads.forEach(road => {
      const line = L.polyline(road.geometry, {
        renderer: this.roadRenderer,
        pane: "roads",
        weight: 4,
        opacity: 0.9,
        lineCap: "round",
        lineJoin: "round"
      });
      line.addTo(this.roadLayer);
      this.roadLines[road.id] = { line, road };
    });
    this.updateRoadStates(roads);
  }

  /** roads: state objects { id, congestion, ... } */
  updateRoadStates(roads) {
    const levels = CityPulseConfig.CONGESTION;
    roads.forEach(state => {
      const entry = this.roadLines[state.id];
      if (!entry) return;
      const style = levels[state.congestion] || levels.low;
      entry.line.setStyle({ color: style.color, opacity: this.showRoads ? 0.9 : 0 });
      entry.line.unbindTooltip();
      entry.line.bindTooltip(
        `<strong>${TrafficMap.esc(entry.road.name)}</strong><br>${style.label} · ${entry.road.distanceKm} km` +
        `<br><span class="tt-muted">Simulated congestion</span>`,
        { sticky: true, className: "cp-tooltip", direction: "top", offset: [0, -6] });
    });
  }

  setRoadsVisible(on) {
    this.showRoads = on;
    Object.values(this.roadLines).forEach(({ line }) => line.setStyle({ opacity: on ? 0.9 : 0 }));
  }

  /* --------------------------------------------------------------- routes */

  /**
   * selected / other: route objects from the engine ({ id, geometry, pathIds, ... }).
   * options.fit: zoom to the selected route.
   */
  setRoutes(selected, other, options) {
    this.routes = { selected, other };
    this.routeLayer.clearLayers();
    const rs = CityPulseConfig.ROUTE_STYLE;

    if (other && other.geometry && other.geometry.length > 1) {
      // White casing separates the dashed line from congestion colours beneath it
      L.polyline(other.geometry, {
        pane: "routes", color: rs.alternative.casing, weight: rs.alternative.weight + 4, opacity: 0.9,
        lineCap: "round", lineJoin: "round", interactive: false
      }).addTo(this.routeLayer);
      const alt = L.polyline(other.geometry, {
        pane: "routes", color: rs.alternative.color, weight: rs.alternative.weight,
        dashArray: rs.alternative.dash, opacity: 0.95, lineCap: "round"
      });
      // Wide invisible hit area so the dashed line is easy to click
      const hit = L.polyline(other.geometry, { pane: "routes", weight: 16, opacity: 0, color: "#000" });
      const label = `${other.id === "alternative" ? "Alternative" : "Recommended"} route · ${other.distanceKm} km · ${TrafficMap.minutes(other.durationMinutes)}<br><span class="tt-muted">Click to select</span>`;
      [alt, hit].forEach(l => {
        l.bindTooltip(label, { sticky: true, className: "cp-tooltip" });
        l.on("click", e => {
          L.DomEvent.stopPropagation(e);
          if (this.cb.onRouteClick) this.cb.onRouteClick(other.id);
        });
        l.addTo(this.routeLayer);
      });
    }

    if (selected && selected.geometry && selected.geometry.length > 1) {
      L.polyline(selected.geometry, {
        pane: "routes", color: rs.selected.casing, weight: rs.selected.weight + 4, opacity: 1,
        lineCap: "round", lineJoin: "round", interactive: false
      }).addTo(this.routeLayer);
      L.polyline(selected.geometry, {
        pane: "routes", color: rs.selected.color, weight: rs.selected.weight, opacity: 1,
        lineCap: "round", lineJoin: "round"
      }).bindTooltip(`Selected route · ${selected.distanceKm} km · ${TrafficMap.minutes(selected.durationMinutes)}`,
        { sticky: true, className: "cp-tooltip" }).addTo(this.routeLayer);
    }

    this._applyEndpointClasses();
    this._setVehiclePath(selected);
    if (options && options.fit) this.fitRoute();
    this.scheduleLabelLayout();
  }

  clearRoutes() {
    this.routes = { selected: null, other: null };
    this.routeLayer.clearLayers();
    this._setVehiclePath(null);
    this._applyEndpointClasses();
    this.scheduleLabelLayout();
  }

  fitRoute() {
    const r = this.routes.selected;
    if (r && r.geometry && r.geometry.length > 1) {
      const bounds = L.latLngBounds(r.geometry);
      if (this.routes.other && this.routes.other.geometry) bounds.extend(L.latLngBounds(this.routes.other.geometry));
      this.map.fitBounds(bounds, { padding: [48, 48], maxZoom: 15 });
    } else {
      this.recenter();
    }
  }

  recenter() {
    this.map.setView(CityPulseConfig.MAP.center, CityPulseConfig.MAP.zoom);
  }

  /* -------------------------------------------------------------- vehicle */

  setVehicleType(type) {
    this.vehicle.type = type;
    if (this.vehicle.marker) this.vehicle.marker.setIcon(this._vehicleIcon());
  }

  setAnimationSpeedup(x) {
    this.vehicle.speedup = x;
  }

  _vehicleIcon() {
    const amb = this.vehicle.type === "ambulance";
    const glyph = amb
      ? '<path d="M12 7v10M7 12h10" stroke="#c0262d" stroke-width="3" stroke-linecap="round"/>'
      : '<path d="M6 14l1.6-4.2A2 2 0 0 1 9.5 8.5h5a2 2 0 0 1 1.9 1.3L18 14v3h-2m-8 0H6v-3h12M8.5 17a1.2 1.2 0 1 0 0-.1M15.5 17a1.2 1.2 0 1 0 0-.1" stroke="#fff" stroke-width="1.6" fill="none" stroke-linecap="round" stroke-linejoin="round"/>';
    return L.divIcon({
      className: "vehicle-icon",
      html: `<div class="vehicle-marker ${amb ? "is-ambulance" : ""}"><svg viewBox="0 0 24 24" width="18" height="18">${glyph}</svg>${amb ? '<span class="vehicle-tag">Ambulance</span>' : ""}</div>`,
      iconSize: [28, 28],
      iconAnchor: [14, 14]
    });
  }

  _setVehiclePath(route) {
    const v = this.vehicle;
    this.stopVehicle(true);
    v.path = route && route.geometry ? route.geometry : [];
    v.durationMin = route ? route.durationMinutes : 0;
    v.cumulative = [0];
    for (let i = 1; i < v.path.length; i++) {
      v.cumulative.push(v.cumulative[i - 1] + TrafficMap.km(v.path[i - 1], v.path[i]));
    }
    v.totalKm = v.cumulative[v.cumulative.length - 1] || 0;
    v.travelledKm = 0;
    this._emitProgress();
  }

  playVehicle() {
    const v = this.vehicle;
    if (v.path.length < 2) return;
    if (v.state === "finished") v.travelledKm = 0;
    // The vehicle is only shown during playback so it never hides the origin marker
    if (!v.marker) {
      v.marker = L.marker(v.path[0], { pane: "vehicle", icon: this._vehicleIcon(), interactive: false, keyboard: false });
    }
    v.marker.setIcon(this._vehicleIcon());
    v.marker.setLatLng(this._pointAt(v.travelledKm)).addTo(this.vehicleLayer);
    v.state = "playing";
    v.lastTs = 0;
    const step = ts => {
      if (v.state !== "playing") return;
      if (v.lastTs) {
        const dtSec = Math.min((ts - v.lastTs) / 1000, 0.1);
        // speedup simulated seconds per real second
        const simMinutes = (dtSec * v.speedup) / 60;
        v.travelledKm += v.durationMin > 0 ? (simMinutes / v.durationMin) * v.totalKm : v.totalKm;
      }
      v.lastTs = ts;
      if (v.travelledKm >= v.totalKm) {
        v.travelledKm = v.totalKm;
        v.state = "finished";
      }
      v.marker.setLatLng(this._pointAt(v.travelledKm));
      this._emitProgress();
      if (v.state === "playing") v.frame = requestAnimationFrame(step);
    };
    v.frame = requestAnimationFrame(step);
    this._emitProgress();
  }

  pauseVehicle() {
    const v = this.vehicle;
    if (v.state !== "playing") return;
    cancelAnimationFrame(v.frame);
    v.state = "paused";
    this._emitProgress();
  }

  stopVehicle(silent) {
    const v = this.vehicle;
    cancelAnimationFrame(v.frame);
    v.state = "idle";
    v.travelledKm = 0;
    if (v.marker) this.vehicleLayer.removeLayer(v.marker);
    if (!silent) this._emitProgress();
  }

  _emitProgress() {
    const v = this.vehicle;
    if (!this.cb.onVehicleProgress) return;
    const fraction = v.totalKm ? v.travelledKm / v.totalKm : 0;
    this.cb.onVehicleProgress({
      state: v.path.length > 1 ? v.state : "unavailable",
      fraction,
      remainingMinutes: v.durationMin * (1 - fraction)
    });
  }

  _pointAt(km) {
    const v = this.vehicle;
    const c = v.cumulative;
    let i = 1;
    while (i < c.length - 1 && c[i] < km) i++;
    const seg = c[i] - c[i - 1];
    const t = seg > 0 ? (km - c[i - 1]) / seg : 0;
    const a = v.path[i - 1], b = v.path[i];
    return [a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t];
  }

  /* -------------------------------------------------------------- helpers */

  static km(a, b) {
    const rad = Math.PI / 180;
    const x = (b[1] - a[1]) * rad * Math.cos(((a[0] + b[0]) / 2) * rad);
    const y = (b[0] - a[0]) * rad;
    return Math.sqrt(x * x + y * y) * 6371;
  }

  static minutes(m) {
    const total = Math.round(m);
    if (total < 60) return `${total} min`;
    const h = Math.floor(total / 60), r = total % 60;
    return r ? `${h} h ${r} min` : `${h} h`;
  }

  static esc(s) {
    return String(s == null ? "" : s).replace(/[&<>"']/g, ch =>
      ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[ch]));
  }
}
