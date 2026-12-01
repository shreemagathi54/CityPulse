/**
 * CityPulse — Coimbatore Smart Traffic Congestion Simulator
 * File: config.js
 *
 * Single place for frontend configuration: routing-engine URL, map provider,
 * basemaps and the congestion-level vocabulary shared by the UI and the map.
 *
 * Map provider: Leaflet + OpenStreetMap raster tiles. No API key is needed.
 * (See README.md, "Map provider & API keys", before adding any keyed provider.)
 */

const CityPulseConfig = {
  APP_NAME: "CityPulse",
  REGION_NAME: "Coimbatore",

  // Routing engine: the C++ backend in backend/ (docs/API.md).
  // Override at runtime from Settings, or with ?api=http://host:port in the URL.
  API_BASE_URL: "http://localhost:8080",
  REQUEST_TIMEOUT_MS: 10000,

  DEFAULT_FROM: "gandhipuram",
  DEFAULT_TO: "peelamedu",

  MAP: {
    center: [11.0168, 76.9558],   // Coimbatore city centre
    zoom: 13,
    minZoom: 9,
    maxZoom: 18,
    // Coimbatore district, with margin for panning
    maxBounds: [[10.10, 76.45], [11.55, 77.50]],
    defaultBasemap: "muted",
    basemaps: {
      muted: {
        label: "Muted streets",
        url: "https://tile.openstreetmap.org/{z}/{x}/{y}.png",
        attribution: '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a> contributors',
        maxZoom: 19,
        className: "basemap-muted"   // CSS desaturation so traffic colours stand out
      },
      standard: {
        label: "Standard streets",
        url: "https://tile.openstreetmap.org/{z}/{x}/{y}.png",
        attribution: '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a> contributors',
        maxZoom: 19
      },
      satellite: {
        label: "Satellite",
        url: "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}",
        attribution: "Imagery &copy; Esri, Maxar, Earthstar Geographics, and the GIS User Community",
        maxZoom: 18
      }
    }
  },

  // Simulated congestion levels. Colour is never the only cue: every place a level
  // appears also shows its label.
  CONGESTION: {
    low:      { label: "Low",      color: "#1f9d55" },
    moderate: { label: "Moderate", color: "#d99a00" },
    high:     { label: "High",     color: "#e8590c" },
    severe:   { label: "Severe",   color: "#c0262d" }
  },

  ROUTE_STYLE: {
    selected:    { color: "#1d4ed8", weight: 6, casing: "#ffffff" },
    alternative: { color: "#334155", weight: 4, dash: "7 8", casing: "#ffffff" }
  },

  STORAGE_KEY: "CITYPULSE_SETTINGS_V2"
};
