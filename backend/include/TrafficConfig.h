// CityPulse - TrafficConfig.h
//
// The ONE place that defines how simulated traffic affects travel time.
// Every value here is a SIMULATION assumption, not measured traffic data.
//
// Effective speed on a road  = baseSpeedKmh x speedFactor(congestion, vehicle)
// Road travel time (minutes) = distanceKm / effectiveSpeed x 60
#pragma once

#include <optional>
#include <string>

namespace citypulse {

using namespace std;

enum class Congestion { Low = 0, Moderate = 1, High = 2, Severe = 3 };
enum class VehicleType { Regular, Ambulance };
enum class RouteMode { Shortest, Fastest };

struct CongestionRule {
    const char* name;
    double regularSpeedFactor;    // share of base speed a regular vehicle achieves
    double ambulanceSpeedFactor;  // share of base speed an ambulance achieves
};

// Index = static_cast<int>(Congestion).
// Ambulance factors model other traffic giving way: congestion still slows an
// ambulance, but less. This is a routing-cost assumption only; no traffic-signal
// pre-emption or emergency-dispatch integration is simulated.
inline constexpr CongestionRule kCongestionRules[] = {
    {"low",      0.90, 1.00},
    {"moderate", 0.65, 0.85},
    {"high",     0.40, 0.70},
    {"severe",   0.20, 0.55},
};

// Alternative route: rerun Dijkstra with the primary route's roads costing x3.
inline constexpr double kAlternativeRoutePenalty = 3.0;

inline constexpr int kMaxEvents = 200;

inline const char* toString(Congestion c) { return kCongestionRules[static_cast<int>(c)].name; }
inline const char* toString(VehicleType v) { return v == VehicleType::Ambulance ? "ambulance" : "regular"; }
inline const char* toString(RouteMode m) { return m == RouteMode::Shortest ? "shortest" : "fastest"; }

inline optional<Congestion> parseCongestion(const string& s) {
    for (int i = 0; i < 4; ++i)
        if (s == kCongestionRules[i].name) return static_cast<Congestion>(i);
    return nullopt;
}

inline double speedFactor(Congestion c, VehicleType v) {
    const auto& rule = kCongestionRules[static_cast<int>(c)];
    return v == VehicleType::Ambulance ? rule.ambulanceSpeedFactor : rule.regularSpeedFactor;
}

}  // namespace citypulse
