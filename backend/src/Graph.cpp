// CityPulse - Graph.cpp
#include "Graph.h"

#include <cmath>
#include <fstream>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "Queue.h"

namespace citypulse {

using namespace std;

using nlohmann::json;

namespace {

string requireString(const json& obj, const char* key, const string& context) {
    if (!obj.contains(key) || !obj[key].is_string() || obj[key].get<string>().empty())
        throw runtime_error(context + ": missing or empty string field '" + key + "'");
    return obj[key].get<string>();
}

double requirePositive(const json& obj, const char* key, const string& context) {
    if (!obj.contains(key) || !obj[key].is_number())
        throw runtime_error(context + ": missing numeric field '" + key + "'");
    double v = obj[key].get<double>();
    if (!(v > 0) || !isfinite(v)) throw runtime_error(context + ": '" + key + "' must be > 0");
    return v;
}

string optionalString(const json& obj, const char* key) {
    return obj.contains(key) && obj[key].is_string() ? obj[key].get<string>() : string();
}

}  // namespace

Graph Graph::fromJson(const json& doc) {
    Graph g;
    g.region = optionalString(doc, "region");
    g.attribution = optionalString(doc, "attribution");

    if (!doc.contains("locations") || !doc["locations"].is_array())
        throw runtime_error("network: 'locations' array missing");
    if (!doc.contains("roads") || !doc["roads"].is_array())
        throw runtime_error("network: 'roads' array missing");

    for (const auto& item : doc["locations"]) {
        Location loc;
        loc.id = requireString(item, "id", "location");
        const string ctx = "location " + loc.id;
        loc.name = requireString(item, "name", ctx);
        if (!item.contains("lat") || !item["lat"].is_number() || !item.contains("lng") || !item["lng"].is_number())
            throw runtime_error(ctx + ": lat/lng required");
        loc.lat = item["lat"].get<double>();
        loc.lng = item["lng"].get<double>();
        if (loc.lat < -90 || loc.lat > 90 || loc.lng < -180 || loc.lng > 180)
            throw runtime_error(ctx + ": coordinates out of range");
        loc.type = optionalString(item, "type");
        loc.zone = optionalString(item, "zone");
        loc.tag = optionalString(item, "tag");
        loc.description = optionalString(item, "description");

        const int index = static_cast<int>(g.locations_.size());
        if (!g.locationById_.insert(loc.id, index))
            throw runtime_error(ctx + ": duplicate location id");
        // Names must be unique (case-insensitive) so name lookup is never ambiguous.
        if (!g.locationByName_.insert(normalizeKey(loc.name), index))
            throw runtime_error(ctx + ": duplicate location name '" + loc.name + "'");
        g.locations_.push_back(move(loc));
    }
    g.adjacency_.assign(g.locations_.size(), {});

    for (const auto& item : doc["roads"]) {
        Road road;
        road.id = requireString(item, "id", "road");
        const string ctx = "road " + road.id;
        road.name = requireString(item, "name", ctx);
        road.category = optionalString(item, "category");
        if (road.category.empty()) road.category = "arterial";

        const string fromId = requireString(item, "from", ctx);
        const string toId = requireString(item, "to", ctx);
        const int* from = g.locationById_.find(fromId);
        const int* to = g.locationById_.find(toId);
        if (!from || !to) throw runtime_error(ctx + ": unknown endpoint location");
        if (*from == *to) throw runtime_error(ctx + ": self-loop");
        road.from = *from;
        road.to = *to;

        road.distanceKm = requirePositive(item, "distanceKm", ctx);
        // Accept the older field name for compatibility with earlier data files.
        road.baseSpeedKmh = requirePositive(item, item.contains("baseSpeedKmh") ? "baseSpeedKmh" : "freeFlowSpeedKmh", ctx);

        const string level = item.contains("condition") ? requireString(item, "condition", ctx) : "low";
        auto congestion = parseCongestion(level == "heavy" ? "high" : level);
        if (!congestion) throw runtime_error(ctx + ": unknown congestion '" + level + "'");
        road.congestion = *congestion;

        if (item.contains("geometry")) {
            if (!item["geometry"].is_array()) throw runtime_error(ctx + ": geometry must be an array");
            for (const auto& p : item["geometry"]) {
                if (!p.is_array() || p.size() != 2 || !p[0].is_number() || !p[1].is_number())
                    throw runtime_error(ctx + ": geometry points must be [lat, lng]");
                road.geometry.emplace_back(p[0].get<double>(), p[1].get<double>());
            }
        }
        // Without real geometry, fall back to the two endpoints (and say so in docs).
        if (road.geometry.size() < 2) {
            const auto& a = g.locations_[road.from];
            const auto& b = g.locations_[road.to];
            road.geometry = {{a.lat, a.lng}, {b.lat, b.lng}};
        }

        const int index = static_cast<int>(g.roads_.size());
        if (!g.roadById_.insert(road.id, index)) throw runtime_error(ctx + ": duplicate road id");
        g.adjacency_[road.from].push_back({road.to, index, true});
        g.adjacency_[road.to].push_back({road.from, index, false});
        g.roads_.push_back(move(road));
    }
    return g;
}

Graph Graph::loadFile(const string& path) {
    ifstream in(path);
    if (!in) throw runtime_error("cannot open network file: " + path);
    json doc;
    try {
        in >> doc;
    } catch (const json::parse_error& e) {
        throw runtime_error("invalid JSON in " + path + ": " + e.what());
    }
    return fromJson(doc);
}

optional<int> Graph::findLocation(const string& idOrName) const {
    if (const int* v = locationById_.find(idOrName)) return *v;
    if (const int* v = locationByName_.find(normalizeKey(idOrName))) return *v;
    return nullopt;
}

optional<int> Graph::findRoad(const string& roadId) const {
    if (const int* r = roadById_.find(roadId)) return *r;
    return nullopt;
}

size_t Graph::reachableCount(int start) const {
    vector<char> seen(locations_.size(), 0);
    Queue<int> frontier;
    frontier.enqueue(start);
    seen[start] = 1;
    size_t count = 0;
    while (!frontier.empty()) {
        int v = frontier.dequeue();
        ++count;
        for (const auto& e : adjacency_[v]) {
            if (seen[e.to]) continue;
            seen[e.to] = 1;
            frontier.enqueue(e.to);
        }
    }
    return count;
}

}  // namespace citypulse
