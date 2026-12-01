// CityPulse - Api.cpp
#include "Api.h"

#include <cmath>
#include <iomanip>
#include <sstream>

namespace citypulse {

using namespace std;

using nlohmann::json;

namespace {

double round1(double v) { return round(v * 10.0) / 10.0; }
double round2(double v) { return round(v * 100.0) / 100.0; }

json ok(json data) { return json{{"success", true}, {"data", move(data)}}; }

// Thrown while parsing a request; becomes a 400 response.
struct BadRequest {
    string code, message;
};

json parseObject(const string& body) {
    json doc = json::parse(body, nullptr, /*allow_exceptions=*/false);
    if (doc.is_discarded()) throw BadRequest{"INVALID_JSON", "Request body is not valid JSON."};
    if (!doc.is_object()) throw BadRequest{"INVALID_JSON", "Request body must be a JSON object."};
    return doc;
}

optional<string> optString(const json& obj, const char* key) {
    if (!obj.contains(key) || obj[key].is_null()) return nullopt;
    if (!obj[key].is_string()) throw BadRequest{"INVALID_REQUEST", string("'") + key + "' must be a string."};
    return obj[key].get<string>();
}

string reqString(const json& obj, const char* key) {
    auto v = optString(obj, key);
    if (!v || v->empty()) throw BadRequest{"MISSING_FIELD", string("'") + key + "' is required."};
    return *v;
}

RouteRequest parseRouteRequest(const json& obj) {
    RouteRequest r;
    r.source = reqString(obj, "source");
    r.destination = reqString(obj, "destination");

    const string mode = optString(obj, "mode").value_or("fastest");
    // Frontend sends "vehicle"; the documented name is "vehicleType". Accept both.
    auto vehicle = optString(obj, "vehicleType");
    if (!vehicle) vehicle = optString(obj, "vehicle");
    const string vehicleType = vehicle.value_or("regular");

    if (mode == "fastest") r.mode = RouteMode::Fastest;
    else if (mode == "shortest" || mode == "distance") r.mode = RouteMode::Shortest;
    else if (mode == "ambulance") r.mode = RouteMode::Fastest;
    else throw BadRequest{"INVALID_REQUEST", "mode must be 'fastest', 'shortest' or 'ambulance'."};

    if (vehicleType == "regular") r.vehicle = VehicleType::Regular;
    else if (vehicleType == "ambulance") r.vehicle = VehicleType::Ambulance;
    else throw BadRequest{"INVALID_REQUEST", "vehicleType must be 'regular' or 'ambulance'."};
    if (mode == "ambulance") r.vehicle = VehicleType::Ambulance;
    return r;
}

const char* errorCodeName(ErrorCode c) {
    switch (c) {
        case ErrorCode::SameEndpoints: return "SAME_ENDPOINTS";
        case ErrorCode::LocationNotFound: return "LOCATION_NOT_FOUND";
        case ErrorCode::NoRoute: return "NO_ROUTE";
    }
    return "ERROR";
}

int errorStatus(ErrorCode c) {
    switch (c) {
        case ErrorCode::SameEndpoints: return 400;
        case ErrorCode::LocationNotFound: return 404;
        // Valid request the network cannot satisfy. 422 would also fit, but Crow
        // 1.2 cannot emit it (it rewrites unknown codes to 500).
        case ErrorCode::NoRoute: return 409;
    }
    return 500;
}

json eventJson(const Event& e) {
    json j{{"id", e.id}, {"timestamp", e.timestamp}, {"severity", e.severity},
           {"type", e.type}, {"title", e.title},         {"detail", e.detail}};
    if (!e.roadId.empty()) j["roadId"] = e.roadId;
    if (!e.locationId.empty()) j["locationId"] = e.locationId;
    return j;
}

string costModel(RouteMode mode, VehicleType vehicle) {
    if (mode == RouteMode::Shortest)
        return "Edge weight = road distance (km). Congestion does not change the chosen path; the times shown "
               "still use SIMULATED traffic.";
    if (vehicle == VehicleType::Ambulance)
        return "Edge weight = distance / (base speed x ambulance congestion factor 1.00/0.85/0.70/0.55).";
    return "Edge weight = distance / (base speed x congestion factor 0.90/0.65/0.40/0.20).";
}

string vehicleProfile(VehicleType vehicle) {
    return vehicle == VehicleType::Ambulance
               ? "Ambulance routing cost (SIMULATED): congestion slows the vehicle less, modelling traffic giving "
                 "way. No traffic-signal pre-emption or emergency-dispatch integration is simulated."
               : "Regular vehicle: full SIMULATED congestion applied.";
}

}  // namespace

// ------------------------------------------------------------------ helpers

ApiResponse Api::error(int status, const string& code, const string& message) {
    return {status, json{{"success", false}, {"error", message}, {"code", code}}};
}

ApiResponse Api::notFound(const string& path) {
    return error(404, "NOT_FOUND", "No API endpoint at " + path + ".");
}

ApiResponse Api::methodNotAllowed(const string& method, const string& path) {
    return error(405, "METHOD_NOT_ALLOWED", method + " is not supported on " + path + ".");
}

template <typename F>
ApiResponse Api::guarded(F&& handler) const {
    try {
        return handler();
    } catch (const BadRequest& e) {
        return error(400, e.code, e.message);
    } catch (const CityPulseError& e) {
        return error(errorStatus(e.code), errorCodeName(e.code), e.what());
    } catch (const exception& e) {
        return error(500, "INTERNAL_ERROR", string("Internal error: ") + e.what());
    }
}

json Api::roadJson(const Road& r, bool includeGeometry) const {
    const auto& g = sim_.graph();
    json j{{"id", r.id},
           {"name", r.name},
           {"category", r.category},
           {"from", g.location(r.from).id},
           {"to", g.location(r.to).id},
           {"distanceKm", round2(r.distanceKm)},
           {"baseSpeedKmh", round1(r.baseSpeedKmh)},
           {"freeFlowMinutes", round1(r.freeFlowMinutes())},
           {"congestion", toString(r.congestion)},
           {"effectiveSpeedKmh", round1(r.effectiveSpeedKmh(VehicleType::Regular))},
           {"currentTimeMinutes", round1(r.travelMinutes(VehicleType::Regular))},
           {"simulated", true}};
    if (includeGeometry) {
        json geom = json::array();
        for (const auto& [lat, lng] : r.geometry) geom.push_back({lat, lng});
        j["geometry"] = move(geom);
    }
    return j;
}

json Api::routeJson(const RouteView& view, const string& id) const {
    const auto& g = sim_.graph();
    const RouteResult& r = view.result;
    json pathIds = json::array(), pathNames = json::array(), roadIds = json::array();
    json segments = json::array(), geometry = json::array();
    for (int v : r.vertices) {
        pathIds.push_back(g.location(v).id);
        pathNames.push_back(g.location(v).name);
    }
    for (size_t i = 0; i < r.steps.size(); ++i) {
        const RouteStep& s = r.steps[i];
        const Road& road = view.roads[i];
        roadIds.push_back(road.id);
        segments.push_back({{"roadId", road.id},
                            {"name", road.name},
                            {"category", road.category},
                            {"from", g.location(s.from).id},
                            {"to", g.location(s.to).id},
                            {"distanceKm", round2(road.distanceKm)},
                            {"effectiveSpeedKmh", round1(road.effectiveSpeedKmh(VehicleType::Regular))},
                            {"timeMinutes", round1(road.travelMinutes(VehicleType::Regular))},
                            {"congestion", toString(road.congestion)}});
        // Road geometry is stored from -> to; reverse it when travelling to -> from.
        const auto& pts = road.geometry;
        for (size_t k = 0; k < pts.size(); ++k) {
            const auto& p = s.forward ? pts[k] : pts[pts.size() - 1 - k];
            if (k == 0 && !geometry.empty()) continue;  // shared junction point
            geometry.push_back({p.first, p.second});
        }
    }
    const double total = r.travelMinutes;
    const double hours = total / 60.0;
    ostringstream summary;
    summary << g.location(r.vertices.front()).name << " to " << g.location(r.vertices.back()).name << ": "
            << fixed << setprecision(1) << r.distanceKm << " km, " << setprecision(0) << total
            << " min over " << r.steps.size() << " road segment" << (r.steps.size() == 1 ? "" : "s")
            << " (SIMULATED traffic)";

    return json{{"id", id},
                {"pathIds", pathIds},
                {"pathNames", pathNames},
                {"roadIds", roadIds},
                {"segments", segments},
                {"segmentCount", r.steps.size()},
                {"distanceKm", round1(r.distanceKm)},
                {"durationMinutes", round1(total)},
                {"freeFlowMinutes", round1(r.freeFlowMinutes)},
                {"delayMinutes", round1(total - r.freeFlowMinutes)},
                {"averageSpeedKmh", hours > 0 ? round1(r.distanceKm / hours) : 0.0},
                {"congestion", toString(r.worstCongestion)},
                {"geometry", geometry},
                {"summary", summary.str()},
                {"simulated", true}};
}

json Api::routePlanJson(const RoutePlan& plan) const {
    const auto& g = sim_.graph();
    return json{{"source", g.location(plan.source).id},
                {"destination", g.location(plan.target).id},
                {"sourceName", g.location(plan.source).name},
                {"destinationName", g.location(plan.target).name},
                {"mode", toString(plan.mode)},
                {"vehicleType", toString(plan.vehicle)},
                {"vehicle", toString(plan.vehicle)},
                {"recommended", routeJson(plan.recommended, "recommended")},
                {"alternative", plan.alternative ? routeJson(*plan.alternative, "alternative") : json(nullptr)},
                {"costModel", costModel(plan.mode, plan.vehicle)},
                {"vehicleProfile", vehicleProfile(plan.vehicle)},
                {"simulated", true},
                {"computedAt", plan.computedAt}};
}

// ---------------------------------------------------------------- endpoints

ApiResponse Api::health() const {
    const auto& g = sim_.graph();
    return {200, ok({{"status", "ok"},
                     {"service", "citypulse-backend"},
                     {"version", version_},
                     {"engine", "cpp"},
                     {"engineName", "CityPulse C++ routing engine"},
                     {"algorithm", "Dijkstra with custom binary min-heap"},
                     {"locations", g.locationCount()},
                     {"roads", g.roadCount()},
                     {"simulated", true},
                     {"dataNote", "Demonstration network of " + to_string(g.locationCount()) + " locations and " +
                                      to_string(g.roadCount()) +
                                      " road links, not every road in Coimbatore. Traffic is SIMULATED."}})};
}

ApiResponse Api::locations(const optional<string>& nameQuery) const {
    return guarded([&]() -> ApiResponse {
        const auto& g = sim_.graph();
        auto toJson = [](const Location& l) {
            return json{{"id", l.id},   {"name", l.name}, {"lat", l.lat},   {"lng", l.lng},
                        {"type", l.type}, {"zone", l.zone}, {"tag", l.tag}, {"description", l.description}};
        };
        if (nameQuery) {  // single lookup by id or case-insensitive name (hash table)
            if (nameQuery->empty()) throw BadRequest{"MISSING_FIELD", "'name' must not be empty."};
            return {200, ok({{"location", toJson(g.location(sim_.resolveLocation(*nameQuery)))}})};
        }
        json list = json::array();
        for (const auto& l : g.locations()) list.push_back(toJson(l));
        return {200, ok({{"count", list.size()}, {"locations", list}, {"region", g.region}})};
    });
}

ApiResponse Api::roads(bool includeGeometry) const {
    return guarded([&]() -> ApiResponse {
        json list = json::array();
        for (const auto& r : sim_.roadsSnapshot()) list.push_back(roadJson(r, includeGeometry));
        return {200, ok({{"count", list.size()},
                         {"roads", list},
                         {"attribution", sim_.graph().attribution},
                         {"geometryNote", "Each road link is drawn along the OSRM driving path between its two "
                                          "locations on OpenStreetMap data. Traffic values are SIMULATED."},
                         {"simulated", true}})};
    });
}

ApiResponse Api::route(const string& body) const {
    return guarded([&]() -> ApiResponse {
        const RouteRequest req = parseRouteRequest(parseObject(body));
        return {200, ok(routePlanJson(sim_.route(req)))};
    });
}

ApiResponse Api::events(const optional<string>& limitText) const {
    return guarded([&]() -> ApiResponse {
        int limit = 50;
        if (limitText) {
            size_t used = 0;
            try {
                limit = stoi(*limitText, &used);
            } catch (...) {
                used = 0;
            }
            if (used == 0 || used != limitText->size() || limit < 1 || limit > kMaxEvents)
                throw BadRequest{"INVALID_REQUEST", "limit must be an integer from 1 to " + to_string(kMaxEvents) + "."};
        }
        json list = json::array();
        for (const auto& e : sim_.events(static_cast<size_t>(limit))) list.push_back(eventJson(e));
        return {200, ok({{"count", list.size()}, {"events", list}})};
    });
}

}  // namespace citypulse
