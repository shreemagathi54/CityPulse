// CityPulse - TrafficSimulator.cpp
#include "TrafficSimulator.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <mutex>
#include <sstream>

namespace citypulse {

using namespace std;

string nowIso8601() {
    using namespace chrono;
    const auto now = system_clock::now();
    const auto ms = duration_cast<milliseconds>(now.time_since_epoch()).count() % 1000;
    const time_t t = system_clock::to_time_t(now);
    tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    ostringstream out;
    out << put_time(&tm, "%Y-%m-%dT%H:%M:%S") << '.' << setw(3) << setfill('0') << ms << 'Z';
    return out.str();
}

TrafficSimulator::TrafficSimulator(Graph graph) : graph_(move(graph)) {
    addEventLocked("info", "system", "Simulation started",
                   "Baseline SIMULATED traffic loaded for " + to_string(graph_.roadCount()) + " roads.");
}

int TrafficSimulator::resolveLocation(const string& idOrName) const {
    auto v = graph_.findLocation(idOrName);  // hash-table lookups on immutable data
    if (!v) throw CityPulseError(ErrorCode::LocationNotFound, "Unknown location '" + idOrName + "'.");
    return *v;
}

// ------------------------------------------------------------------ routing

RouteView TrafficSimulator::makeView(const RouteResult& r) const {
    RouteView view{r, {}};
    view.roads.reserve(r.steps.size());
    for (const auto& s : r.steps) view.roads.push_back(graph_.road(s.road));
    return view;
}

RoutePlan TrafficSimulator::route(const RouteRequest& request) const {
    shared_lock lock(mutex_);
    const int source = resolveLocation(request.source);
    const int target = resolveLocation(request.destination);
    if (source == target)
        throw CityPulseError(ErrorCode::SameEndpoints, "Source and destination must be different locations.");

    Router router(graph_);
    auto primary = router.shortestPath(source, target, request.mode, request.vehicle);
    if (!primary)
        throw CityPulseError(ErrorCode::NoRoute, "No route connects " + graph_.location(source).name + " and " +
                                                     graph_.location(target).name + ".");
    auto alternative = router.alternativePath(*primary, request.mode, request.vehicle);

    RoutePlan plan;
    plan.source = source;
    plan.target = target;
    plan.mode = request.mode;
    plan.vehicle = request.vehicle;
    plan.recommended = makeView(*primary);
    if (alternative) plan.alternative = makeView(*alternative);
    plan.computedAt = nowIso8601();
    return plan;
}

vector<Road> TrafficSimulator::roadsSnapshot() const {
    shared_lock lock(mutex_);
    return graph_.roads();
}

// ------------------------------------------------------------------- events

const Event& TrafficSimulator::addEventLocked(const string& severity, const string& type,
                                              const string& title, const string& detail,
                                              const string& roadId, const string& locationId) {
    events_.push_front(Event{"evt-" + to_string(nextEventId_++), nowIso8601(), severity, type, title, detail,
                             roadId, locationId});
    if (events_.size() > static_cast<size_t>(kMaxEvents)) events_.pop_back();
    return events_.front();
}

vector<Event> TrafficSimulator::events(size_t limit) const {
    shared_lock lock(mutex_);
    const size_t n = min(limit, events_.size());
    return vector<Event>(events_.begin(), events_.begin() + static_cast<ptrdiff_t>(n));
}

}  // namespace citypulse
