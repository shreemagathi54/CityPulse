// CityPulse - TrafficSimulator.h
//
// Owns the road network (with its simulated congestion levels) and the event
// history, and answers route queries. Thread-safe: Crow serves requests on
// several threads, so every public method takes a shared_mutex - shared for
// reads, exclusive for changes. Methods return copies (snapshots) so callers
// never touch state outside the lock.
//
// Static network data (locations, road geometry, distances) never changes after
// construction and may be read through graph() without locking.
#pragma once

#include <cstdint>
#include <deque>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "Graph.h"
#include "Router.h"

namespace citypulse {

using namespace std;

enum class ErrorCode {
    SameEndpoints,     // 400
    LocationNotFound,  // 404
    NoRoute,           // 409 (destination unreachable)
};

class CityPulseError : public runtime_error {
public:
    CityPulseError(ErrorCode code, const string& message) : runtime_error(message), code(code) {}
    ErrorCode code;
};

struct Event {
    string id, timestamp, severity, type, title, detail;
    string roadId, locationId;  // optional context
};

// A computed route plus copies of its roads at computation time.
struct RouteView {
    RouteResult result;
    vector<Road> roads;  // roads[i] is the road of result.steps[i]
};

struct RoutePlan {
    int source = -1, target = -1;
    RouteMode mode = RouteMode::Fastest;
    VehicleType vehicle = VehicleType::Regular;
    RouteView recommended;
    optional<RouteView> alternative;
    string computedAt;
};

struct RouteRequest {
    string source, destination;  // ids or names
    RouteMode mode = RouteMode::Fastest;
    VehicleType vehicle = VehicleType::Regular;
};

class TrafficSimulator {
public:
    explicit TrafficSimulator(Graph graph);

    const Graph& graph() const { return graph_; }  // static data only (see header note)

    // Resolve an id or (case-insensitive) name; throws LocationNotFound.
    int resolveLocation(const string& idOrName) const;

    RoutePlan route(const RouteRequest& request) const;
    vector<Road> roadsSnapshot() const;
    vector<Event> events(size_t limit) const;

private:
    RouteView makeView(const RouteResult& r) const;
    // Caller already holds the mutex.
    const Event& addEventLocked(const string& severity, const string& type, const string& title,
                                const string& detail, const string& roadId = "",
                                const string& locationId = "");

    mutable shared_mutex mutex_;
    Graph graph_;
    deque<Event> events_;           // newest first, capped at kMaxEvents
    uint64_t nextEventId_ = 1;
};

string nowIso8601();

}  // namespace citypulse
