// CityPulse - Router.cpp
#include "Router.h"

#include <algorithm>
#include <limits>

#include "MinHeap.h"

namespace citypulse {

using namespace std;

double Router::edgeCost(const Road& road, RouteMode mode, VehicleType vehicle) {
    return mode == RouteMode::Shortest ? road.distanceKm : road.travelMinutes(vehicle);
}

optional<RouteResult> Router::shortestPath(int source, int target, RouteMode mode, VehicleType vehicle,
                                                const vector<char>* penalisedRoads) const {
    const size_t n = graph_.locationCount();
    const double inf = numeric_limits<double>::infinity();
    vector<double> dist(n, inf);
    vector<RouteStep> via(n, RouteStep{-1, -1, -1, true});  // edge used to reach each vertex
    vector<char> settled(n, 0);

    MinHeap heap;
    dist[source] = 0;
    heap.push(0, source);

    while (!heap.empty()) {
        HeapEntry top = heap.popMin();
        const int u = top.vertex;
        if (settled[u] || top.key > dist[u]) continue;  // stale entry (lazy deletion)
        settled[u] = 1;
        if (u == target) break;                          // target settled: optimal

        for (const AdjacentEdge& e : graph_.neighbours(u)) {
            if (settled[e.to]) continue;
            double cost = edgeCost(graph_.road(e.road), mode, vehicle);
            if (penalisedRoads && (*penalisedRoads)[e.road]) cost *= kAlternativeRoutePenalty;
            const double candidate = dist[u] + cost;
            if (candidate < dist[e.to]) {
                dist[e.to] = candidate;
                via[e.to] = RouteStep{e.road, u, e.to, e.forward};
                heap.push(candidate, e.to);              // instead of decrease-key
            }
        }
    }
    if (dist[target] == inf) return nullopt;

    // Walk predecessor edges back from the target, then reverse.
    vector<RouteStep> steps;
    for (int v = target; v != source; v = via[v].from) steps.push_back(via[v]);
    reverse(steps.begin(), steps.end());
    return describe(steps, source, vehicle);
}

optional<RouteResult> Router::alternativePath(const RouteResult& primary, RouteMode mode,
                                                   VehicleType vehicle) const {
    if (primary.steps.empty()) return nullopt;
    vector<char> penalised(graph_.roadCount(), 0);
    for (const auto& s : primary.steps) penalised[s.road] = 1;

    auto alt = shortestPath(primary.vertices.front(), primary.vertices.back(), mode, vehicle, &penalised);
    if (!alt) return nullopt;
    bool same = alt->steps.size() == primary.steps.size();
    for (size_t i = 0; same && i < alt->steps.size(); ++i) same = alt->steps[i].road == primary.steps[i].road;
    if (same) return nullopt;
    return alt;
}

// Recomputes real totals for a path (penalties used during search are not included).
RouteResult Router::describe(const vector<RouteStep>& steps, int source, VehicleType vehicle) const {
    RouteResult r;
    r.vertices.push_back(source);
    r.steps = steps;
    for (const RouteStep& step : steps) {
        const Road& road = graph_.road(step.road);
        r.vertices.push_back(step.to);
        r.distanceKm += road.distanceKm;
        r.travelMinutes += road.travelMinutes(vehicle);
        r.freeFlowMinutes += road.freeFlowMinutes();
        if (road.congestion > r.worstCongestion) r.worstCongestion = road.congestion;
    }
    return r;
}

}  // namespace citypulse
