// CityPulse - Graph.h
//
// The Coimbatore DEMONSTRATION road network as an undirected weighted graph in
// adjacency-list form: adjacency_[v] lists every road touching vertex v.
// Vertices are locations; edges are roads. Each road keeps its distance, base
// speed, category, geometry and simulated congestion level.
//
// Lookups (location id, location name, road id) go through the custom HashTable.
//
// Memory: O(V + E). Neighbour iteration of v: O(deg(v)).
#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "HashTable.h"
#include "TrafficConfig.h"

namespace citypulse {

using namespace std;

struct Location {
    string id, name, type, zone, tag, description;
    double lat = 0, lng = 0;
};

struct Road {
    string id, name, category;
    int from = -1, to = -1;             // vertex indices
    double distanceKm = 0;
    double baseSpeedKmh = 0;
    vector<pair<double, double>> geometry;  // [lat, lng] from -> to
    Congestion congestion = Congestion::Low;          // simulated, from the network data

    double freeFlowMinutes() const { return distanceKm / baseSpeedKmh * 60.0; }
    double effectiveSpeedKmh(VehicleType v) const { return baseSpeedKmh * speedFactor(congestion, v); }
    // Travel time under the simulated congestion level.
    double travelMinutes(VehicleType v) const { return distanceKm / effectiveSpeedKmh(v) * 60.0; }
};

struct AdjacentEdge {
    int to;        // neighbour vertex
    int road;      // index into roads()
    bool forward;  // true if traversing road.from -> road.to
};

class Graph {
public:
    // Builds the graph from the network JSON document ({ locations: [...], roads: [...] }).
    // Throws runtime_error on invalid data: duplicate ids/names, unknown
    // endpoints, non-positive distance/speed, unknown congestion level, bad geometry.
    static Graph fromJson(const nlohmann::json& doc);
    static Graph loadFile(const string& path);

    size_t locationCount() const { return locations_.size(); }
    size_t roadCount() const { return roads_.size(); }
    const Location& location(int v) const { return locations_.at(v); }
    const vector<Location>& locations() const { return locations_; }
    const Road& road(int r) const { return roads_.at(r); }
    const vector<Road>& roads() const { return roads_; }
    const vector<AdjacentEdge>& neighbours(int v) const { return adjacency_.at(v); }

    // Accepts a location id ("hope_college") or a name in any case/spacing
    // ("Hope College", "  hope   college"). O(1) expected via the hash tables.
    optional<int> findLocation(const string& idOrName) const;
    optional<int> findRoad(const string& roadId) const;

    // Breadth-first search using the custom Queue.
    // Returns the number of vertices reachable from `start`. O(V + E).
    size_t reachableCount(int start) const;
    bool isConnected() const { return locations_.empty() || reachableCount(0) == locations_.size(); }

    string region, attribution;

private:
    vector<Location> locations_;
    vector<Road> roads_;
    vector<vector<AdjacentEdge>> adjacency_;
    HashTable<int> locationById_, locationByName_, roadById_;
};

}  // namespace citypulse
