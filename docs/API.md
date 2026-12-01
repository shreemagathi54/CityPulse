# CityPulse REST API

Implemented by the C++ backend (`backend/src/main.cpp` routes to `backend/src/Api.cpp`).
Base URL: `http://localhost:8080`. All traffic values are **SIMULATED**.

## Conventions
- JSON in, JSON out. `POST` bodies must be sent with `Content-Type: application/json` (otherwise **415**).
- Every response uses one envelope:
  - success: `{ "success": true, "data": { ... } }`
  - failure: `{ "success": false, "error": "Human-readable message", "code": "MACHINE_CODE" }`
- Coordinates are `[lat, lng]` (WGS84).
- Locations may be given by **id** (`"hope_college"`) or by **name** in any case and spacing (`"Hope College"`). Names are resolved with the custom hash table.

### Status codes
| Status | `code` values | When |
|---|---|---|
| 200 | none | Success |
| 400 | `INVALID_JSON`, `MISSING_FIELD`, `INVALID_REQUEST`, `SAME_ENDPOINTS` | Malformed body, missing or invalid field, identical source and destination |
| 403 | `ORIGIN_NOT_ALLOWED` | Browser request from an origin that isn't allowed (see CORS) |
| 404 | `LOCATION_NOT_FOUND`, `NOT_FOUND` | Unknown location or endpoint |
| 405 | `METHOD_NOT_ALLOWED` | Wrong HTTP method for the endpoint |
| 409 | `NO_ROUTE` | Valid request, but no road path connects the two locations. Crow 1.x cannot send 422, so 409 is used. |
| 415 | `UNSUPPORTED_MEDIA_TYPE` | `POST` without a JSON content type |
| 500 | `INTERNAL_ERROR` | Unexpected server error |

### CORS
Allowed origins are `http://localhost:8080` and `http://127.0.0.1:8080` (the server itself), plus `:5500` and `:5501` (VS Code Live Server). Add more with `--allow-origin URL`.
- An allowed origin is echoed in `Access-Control-Allow-Origin`; `*` is never used.
- Preflight `OPTIONS` requests from allowed origins get `Access-Control-Allow-Methods` and `Access-Control-Allow-Headers`.
- A request carrying any other `Origin` is rejected with 403 before a handler runs. This, together with the JSON-only rule, stops other websites from using the API.

## Endpoints

### `GET /api/health`
`{ status, service, version, engine: "cpp", engineName, algorithm, locations, roads, simulated: true, dataNote }`

### `GET /api/locations` and `GET /api/locations?name=<id or name>`
- Without `name`: `{ count, region, locations: [ { id, name, lat, lng, type, zone, tag, description } ] }`
- With `name`: `{ location }`, a single hash-table lookup. Unknown names return 404.

### `GET /api/roads` (add `?geometry=false` to omit geometry)
`{ count, roads: [Road], attribution, geometryNote, simulated: true }`

**Road** fields:

| Field | Meaning |
|---|---|
| `id`, `name` | Stable road ID and display name |
| `category` | `arterial`, `connector`, `bypass`, `national_highway`, `state_highway` or `ghat_road` |
| `from`, `to` | Location IDs of the two ends |
| `distanceKm`, `baseSpeedKmh`, `freeFlowMinutes` | Static road data |
| `congestion` | `low`, `moderate`, `high` or `severe`, from the network data |
| `effectiveSpeedKmh`, `currentTimeMinutes` | Regular vehicle under the road's congestion |
| `geometry` | `[[lat, lng], ...]` ordered from `from` to `to` |
| `simulated` | Always `true` |

### `POST /api/route`
Request:

```json
{ "source": "gandhipuram", "destination": "peelamedu", "mode": "fastest", "vehicleType": "regular" }
```

- `mode` is `fastest` (the default), `shortest` (alias `distance`), or `ambulance`. `ambulance` means fastest with `vehicleType` set to ambulance.
- `vehicleType` is `regular` (the default) or `ambulance`. The alias `vehicle` is also accepted.

Response `data` fields:

| Field | Meaning |
|---|---|
| `source`, `destination`, `sourceName`, `destinationName` | Resolved endpoints |
| `mode`, `vehicleType` | The routing request as applied |
| `recommended` | Route |
| `alternative` | Route, or `null` when no different route exists |
| `costModel` | Plain-text description of the edge weight used |
| `vehicleProfile` | Plain-text description of what the engine did for this vehicle type |
| `simulated`, `computedAt` | Always `true`; timestamp of the calculation |

**Route** fields:

| Field | Meaning |
|---|---|
| `id` | `recommended` or `alternative` |
| `pathIds`, `pathNames`, `roadIds` | Ordered locations and roads along the route |
| `segments[]` | `{ roadId, name, category, from, to, distanceKm, effectiveSpeedKmh, timeMinutes, congestion }` |
| `segmentCount` | Number of road segments |
| `distanceKm` | Total distance |
| `durationMinutes` | Total travel time under simulated congestion |
| `freeFlowMinutes`, `delayMinutes` | Free-flow time, and the extra time over it |
| `averageSpeedKmh` | Distance divided by duration |
| `congestion` | Worst congestion on the route |
| `geometry` | Concatenated road geometry in travel direction. The frontend draws exactly this. |
| `summary` | One-line text summary |
| `simulated` | Always `true` |

### `GET /api/events?limit=50`
`limit` must be between 1 and 200. Response: `{ count, events: [ { id, timestamp (ISO-8601 UTC), severity, type, title, detail, roadId?, locationId? } ] }`, newest first.
- `severity` is one of `info`, `low`, `moderate`, `high`, `severe`.
