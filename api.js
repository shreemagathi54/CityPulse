/**
 * CityPulse — Coimbatore Smart Traffic Congestion Simulator
 * File: api.js
 *
 * HTTP client for the C++ routing engine (backend/). All routing and traffic
 * data lives in the backend; this module only moves JSON. It never substitutes
 * local results when a request fails — callers receive an ApiError and show it.
 * Contract: docs/API.md.
 */

class ApiError extends Error {
  /** kind: "network" | "timeout" | "http" | "invalid"; code: backend error code */
  constructor(message, kind, status, code) {
    super(message);
    this.name = "ApiError";
    this.kind = kind;
    this.status = status || 0;
    this.code = code || "";
  }
}

class CityPulseAPI {
  constructor(baseUrl, timeoutMs) {
    this.setBaseUrl(baseUrl);
    this.timeoutMs = timeoutMs || 10000;
  }

  setBaseUrl(url) {
    this.baseUrl = String(url || "").trim().replace(/\/+$/, "");
  }

  async request(method, path, body) {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), this.timeoutMs);
    let response;
    try {
      response = await fetch(this.baseUrl + path, {
        method,
        headers: body !== undefined ? { "Content-Type": "application/json" } : undefined,
        body: body !== undefined ? JSON.stringify(body) : undefined,
        signal: controller.signal
      });
    } catch (err) {
      if (err.name === "AbortError") {
        throw new ApiError(`The routing engine did not respond within ${this.timeoutMs / 1000} s.`, "timeout");
      }
      throw new ApiError(`Cannot reach the routing engine at ${this.baseUrl}.`, "network");
    } finally {
      clearTimeout(timer);
    }

    let payload = null;
    try {
      payload = await response.json();
    } catch (err) {
      throw new ApiError(`Unexpected response from ${path} (HTTP ${response.status}).`, "invalid", response.status);
    }
    if (!response.ok || !payload || payload.success === false) {
      const message = (payload && payload.error) || `Request failed (HTTP ${response.status}).`;
      throw new ApiError(message, "http", response.status, payload && payload.code);
    }
    return payload.data;
  }

  /** { status, version, engine: "cpp", engineName, algorithm, locations, roads, dataNote } */
  getHealth() {
    return this.request("GET", "/api/health");
  }

  /** { count, locations[] } */
  getLocations() {
    return this.request("GET", "/api/locations");
  }

  /** { roads[] } — current SIMULATED state; geometry included unless withGeometry === false */
  getRoads(withGeometry) {
    return this.request("GET", `/api/roads${withGeometry === false ? "?geometry=false" : ""}`);
  }

  /**
   * mode: "fastest" | "shortest"; vehicleType: "regular" | "ambulance".
   * Returns { recommended, alternative | null, costModel, vehicleProfile, ... }
   */
  requestRoute({ source, destination, mode, vehicleType }) {
    return this.request("POST", "/api/route", { source, destination, mode, vehicleType });
  }

  /** { events[] } newest first */
  getEvents(limit) {
    return this.request("GET", `/api/events?limit=${limit || 50}`);
  }
}
