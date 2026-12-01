// CityPulse - Api.h
//
// HTTP-framework-independent request handlers. Each takes raw inputs (JSON body
// text, path/query values) and returns a status code plus a JSON document in the
// project's envelope:
//   success: { "success": true,  "data": {...} }
//   failure: { "success": false, "error": "message", "code": "MACHINE_CODE" }
// main.cpp only adapts these to Crow routes, which keeps them unit-testable.
#pragma once

#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "TrafficSimulator.h"

namespace citypulse {

using namespace std;

struct ApiResponse {
    int status = 200;
    nlohmann::json body;
};

class Api {
public:
    Api(TrafficSimulator& simulator, string version) : sim_(simulator), version_(move(version)) {}

    ApiResponse health() const;
    ApiResponse locations(const optional<string>& nameQuery) const;  // GET /api/locations[?name=]
    ApiResponse roads(bool includeGeometry) const;                             // GET /api/roads
    ApiResponse route(const string& body) const;                          // POST /api/route
    ApiResponse events(const optional<string>& limit) const;         // GET /api/events

    static ApiResponse notFound(const string& path);
    static ApiResponse methodNotAllowed(const string& method, const string& path);
    static ApiResponse error(int status, const string& code, const string& message);

private:
    template <typename F>
    ApiResponse guarded(F&& handler) const;

    nlohmann::json routePlanJson(const RoutePlan& plan) const;
    nlohmann::json routeJson(const RouteView& view, const string& id) const;
    nlohmann::json roadJson(const Road& road, bool includeGeometry) const;

    TrafficSimulator& sim_;
    string version_;
};

}  // namespace citypulse
