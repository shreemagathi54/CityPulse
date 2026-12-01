// CityPulse - Router.h
//
// Dijkstra's single-source shortest path over the adjacency-list Graph, using the
// custom binary MinHeap with lazy deletion (see MinHeap.h).
//
// Edge weight by request:
//   Shortest distance : road.distanceKm
//   Fastest (regular) : road.travelMinutes(Regular)
//   Fastest (ambulance): road.travelMinutes(Ambulance)
// All weights are non-negative, which Dijkstra requires.
//
// Complexity: O((V + E) log E) time with lazy deletion (each relaxation may push
// one heap entry), O(V + E) extra space. The search stops early once the target
// vertex is settled.
//
// Alternative route: run Dijkstra again with the primary route's roads multiplied
// by kAlternativeRoutePenalty; accept the result only if its road sequence
// differs from the primary route (otherwise there is no alternative).
#pragma once

#include <optional>
#include <vector>

#include "Graph.h"
#include "TrafficConfig.h"

namespace citypulse {

using namespace std;

struct RouteStep {
    int road;      // road index
    int from, to;  // vertices in travel direction
    bool forward;
};

struct RouteResult {
    vector<int> vertices;   // origin ... destination
    vector<RouteStep> steps;
    double distanceKm = 0;
    double travelMinutes = 0;     // road time under simulated congestion
    double freeFlowMinutes = 0;   // same roads, no congestion
    Congestion worstCongestion = Congestion::Low;
};

class Router {
public:
    explicit Router(const Graph& graph) : graph_(graph) {}

    // nullopt when target is unreachable.
    optional<RouteResult> shortestPath(int source, int target, RouteMode mode, VehicleType vehicle,
                                            const vector<char>* penalisedRoads = nullptr) const;

    // Alternative to `primary` (different road sequence) or nullopt if none exists.
    optional<RouteResult> alternativePath(const RouteResult& primary, RouteMode mode,
                                               VehicleType vehicle) const;

private:
    static double edgeCost(const Road& road, RouteMode mode, VehicleType vehicle);
    RouteResult describe(const vector<RouteStep>& steps, int source, VehicleType vehicle) const;

    const Graph& graph_;
};

}  // namespace citypulse
