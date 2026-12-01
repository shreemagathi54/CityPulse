# CityPulse: Coimbatore Smart Traffic Congestion Simulator

An Advanced Data Structures (ADS) college project. It has two parts:
- A **C++17 routing and simulation engine** (`backend/`): a graph with adjacency lists, a custom binary min-heap, Dijkstra, a custom hash table and a linked-list queue.
- A **web dashboard** (repository root): a real interactive map using Leaflet and OpenStreetMap.

The browser only displays results. Every route is computed by the C++ engine.

> All traffic conditions and travel times are **SIMULATED**. No live traffic data is used.

## Quick start (Windows)

One-time setup: a C++ compiler and CMake. Open a **new** terminal afterwards so `PATH` updates.
```powershell
winget install BrechtSanders.WinLibs.POSIX.UCRT   # GCC + Ninja (MinGW-w64)
winget install Kitware.CMake
```

Build. Run this from the project folder. The first configure downloads Crow, Asio and nlohmann/json, so it needs internet.
```powershell
cmake -S backend -B backend\build -G Ninja
cmake --build backend\build
```

Run:
```powershell
backend\build\citypulse_server.exe
```
Then open **http://localhost:8080/**. The server provides both the dashboard and the API. Stop it with `Ctrl+C`.

Server options:

| Option | Default | Meaning |
|---|---|---|
| `--port` | 8080 | Port to listen on |
| `--data` | `backend/data/network.json` | Network data file |
| `--web-root` | the project folder | Folder the dashboard is served from |
| `--no-static` | off | Serve the API only, not the dashboard |
| `--threads` | 4 | Worker threads |
| `--allow-origin` | none | Extra allowed browser origin; repeatable |

The server binds to `127.0.0.1` only.

You can also serve the frontend with VS Code Live Server (port 5500/5501). Keep `citypulse_server.exe` running; the page calls `http://localhost:8080`, and CORS allows those ports.

> **OneDrive note:** OneDrive locks newly extracted folders, which breaks CMake's dependency download. When the build folder is inside OneDrive, `CMakeLists.txt` automatically keeps downloaded dependencies in `%LOCALAPPDATA%\citypulse\deps` instead.

Other platforms (Linux/macOS): the same CMake commands should work with GCC or Clang. Only Windows (GCC 16.2, CMake 4.4) has been tested.

## Tests

| What | Command | Needs the server running? |
|---|---|---|
| C++ unit + API-handler tests (17 tests, about 5,000 checks) | `ctest --test-dir backend\build --output-on-failure` or `backend\build\citypulse_tests.exe` | No |
| HTTP tests: status codes, JSON, CORS, preflight, static files (29 checks) | `powershell -ExecutionPolicy Bypass -File backend\tests\api_http_test.ps1` | Yes |
| Browser end-to-end: the real UI against the real engine, in headless Chrome or Edge (27 checks) | `powershell -ExecutionPolicy Bypass -File tests\run_e2e.ps1` | Yes |

## Project layout

| Path | Purpose |
|---|---|
| `index.html`, `style.css` | Dashboard markup and styles (plain HTML/CSS/JS) |
| `config.js` | Frontend config: backend URL, map provider, congestion colours |
| `api.js` | HTTP client for the engine. No local routing and no fallback results |
| `map.js` | Leaflet rendering: roads, routes, labels, legend, playback |
| `script.js` | UI controller |
| `backend/include`, `backend/src` | C++ engine (see the table below) |
| `backend/data/network.source.json` | Editable network: 34 locations, 47 roads |
| `backend/data/network.json` | Generated network, adding OSM road geometry and distances |
| `backend/tests/` | `test_main.cpp` (unit/API tests) and `api_http_test.ps1` (HTTP tests) |
| `tests/` | Browser end-to-end test |
| `tools/build-network.ps1` | Regenerates `network.json` from the source file via OSRM (needs internet) |
| `docs/API.md` | REST API reference |

## ADS structures and algorithms

| Structure / algorithm | File | Used for | Complexity |
|---|---|---|---|
| **Graph (adjacency list)** | `Graph.h/.cpp` | Locations are vertices; roads are undirected weighted edges carrying distance, base speed, category, geometry and simulated congestion | O(V + E) memory; neighbours of v in O(deg v) |
| **Custom binary min-heap** | `MinHeap.h/.cpp` | Dijkstra's priority queue. Array-based, sift-up/sift-down. Uses lazy deletion instead of decrease-key: stale entries are skipped when popped. `std::priority_queue` is not used. | push and popMin O(log n); top O(1) |
| **Dijkstra** | `Router.h/.cpp` | Shortest distance, fastest time and ambulance routes. Stops early once the destination is settled. | O((V + E) log E) |
| **Alternative route** | `Router.cpp` | Re-runs Dijkstra with the primary route's roads costing ×3. Accepted only if the road sequence differs; otherwise `null`. | One more Dijkstra run |
| **Custom hash table** | `HashTable.h/.cpp` | Location id → vertex, case-insensitive location name → vertex, road id → road. FNV-1a hashing, separate chaining, rehash above 0.75 load. Duplicate keys are rejected, so ambiguous names are refused when data loads. | insert/find O(1) expected, O(n) worst case |
| **Queue (linked list)** | `Queue.h` | The BFS frontier for the network connectivity check (`Graph::reachableCount`). | enqueue/dequeue O(1) |
| **Shared-mutex simulator** | `TrafficSimulator.h/.cpp` | Holds the network and the event log. Route queries take a shared lock, so concurrent requests are safe. | None |

With V = 34 and E = 47 the graph is small. The unit tests route all 34 × 33 = 1,122 location pairs, and the whole unit-test run took about 0.26 s on the development machine.

## Simulation rules (`backend/include/TrafficConfig.h`)

All rules are deterministic, so tests can check exact values.

**Travel time on a road:** `distanceKm / (baseSpeedKmh × speed factor) × 60`. Each road's congestion level comes from `backend/data/network.json`.

| Congestion | Regular speed factor | Ambulance speed factor |
|---|---|---|
| Low | 0.90 | 1.00 |
| Moderate | 0.65 | 0.85 |
| High | 0.40 | 0.70 |
| Severe | 0.20 | 0.55 |

**Route modes:**
- **Shortest:** the edge weight is km, so congestion doesn't change the path. Its effect is still shown in the times.
- **Fastest:** the edge weight is minutes, using the regular speed factors above.
- **Ambulance:** fastest, using the ambulance speed factors.

This is a routing-cost assumption that models traffic giving way. **No signal pre-emption, dispatch integration or real emergency behaviour is simulated.**

## Map provider & API keys
- Basemaps: OpenStreetMap standard tiles ("Muted" adds a CSS desaturation filter) and Esri World Imagery. **No API key is needed.** Attribution is shown on the map.
- Configuration lives in `config.js` → `CityPulseConfig.MAP`.
- OpenStreetMap's tile servers are for light use such as development and demos; see the [tile usage policy](https://operations.osmfoundation.org/policies/tiles/). A public deployment should use a tile provider account.
- Google Maps is not configured. Adding it requires a Maps JavaScript API key and a map adapter with `TrafficMap`'s methods. Never commit the key, and restrict it in Google Cloud Console to your website(s) and to the Maps JavaScript API only.

## Data and its limitations
- **Demonstration network, not every road in Coimbatore.** It has 34 locations and 47 road links. Each link connects two locations and is drawn along the OSRM driving path between them on OpenStreetMap data, generated once by `tools/build-network.ps1`. Road names describe the corridor only approximately, and a link's drawn path is OSRM's choice between its endpoints.
- Location coordinates were checked against OpenStreetMap (Nominatim). Distances are OSRM driving distances.
- Base speeds and initial congestion are assumptions for demonstration.
- Congestion levels are fixed by the network data; they don't change while the server runs.
- The server is a local development server: it binds to 127.0.0.1, has no authentication, and has no HTTPS.
