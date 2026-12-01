// CityPulse - backend unit and API tests.
//
// A tiny self-contained test runner (no external framework). Most routing tests
// use a small hand-built graph whose correct answers can be worked out by hand:
//
//            B
//    2 km   / \   2 km        A-B-D : 60 km/h roads  (fast, medium length)
//   60 km/h/   \ 60 km/h      A-C-D : 20 km/h roads  (shortest distance, slow)
//         A     D             A-E-D : 100 km/h roads (long, very fast)
//   1 km   \   / 1.5 km
//  20 km/h  C-'  20 km/h      Low congestion factor 0.90 (regular)
//         A--E--D 5 km + 5 km at 100 km/h;  F is isolated except F-D.
//
//   Regular, all Low:  A-B-D = 2/54*60*2 = 4.44 min   (fastest)
//                      A-E-D = 5/90*60*2 = 6.67 min
//                      A-C-D = 1/18*60 + 1.5/18*60 = 8.33 min, 2.5 km (shortest)
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "Api.h"
#include "Graph.h"
#include "HashTable.h"
#include "MinHeap.h"
#include "Queue.h"
#include "Router.h"
#include "TrafficSimulator.h"

using namespace std;
using namespace citypulse;
using nlohmann::json;

// ------------------------------------------------------------------ runner

namespace {
int g_checks = 0, g_failures = 0;
vector<pair<string, function<void()>>>& registry() {
    static vector<pair<string, function<void()>>> tests;
    return tests;
}
struct Registrar {
    Registrar(const char* name, function<void()> fn) { registry().emplace_back(name, move(fn)); }
};
}  // namespace

#define TEST(name)                                     \
    static void name();                                \
    static Registrar registrar_##name(#name, name);    \
    static void name()

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        ++g_checks;                                                                       \
        if (!(cond)) {                                                                    \
            ++g_failures;                                                                 \
            cerr << "    FAILED " << __FILE__ << ":" << __LINE__ << "  " #cond "\n"; \
        }                                                                                 \
    } while (0)

#define CHECK_EQ(a, b)                                                                              \
    do {                                                                                            \
        ++g_checks;                                                                                 \
        auto va_ = (a);                                                                             \
        auto vb_ = (b);                                                                             \
        if (!(va_ == vb_)) {                                                                        \
            ++g_failures;                                                                           \
            cerr << "    FAILED " << __FILE__ << ":" << __LINE__ << "  " #a " == " #b "  ("   \
                      << va_ << " vs " << vb_ << ")\n";                                             \
        }                                                                                           \
    } while (0)

#define CHECK_NEAR(a, b, tol) CHECK(fabs((a) - (b)) <= (tol))

template <typename F>
bool throwsCode(ErrorCode code, F&& f) {
    try {
        f();
    } catch (const CityPulseError& e) {
        return e.code == code;
    }
    return false;
}

// ------------------------------------------------------------------ fixtures

json loc(const char* id, const char* name, double lat, double lng) {
    return {{"id", id}, {"name", name}, {"lat", lat}, {"lng", lng}, {"type", "hub"}, {"zone", "Test"}};
}
json road(const char* id, const char* from, const char* to, double km, double speed) {
    return {{"id", id}, {"name", string("Road ") + id}, {"from", from}, {"to", to},
            {"distanceKm", km}, {"baseSpeedKmh", speed}, {"condition", "low"}};
}

json testNetwork() {
    return {{"region", "Test"},
            {"locations",
             {loc("a", "Alpha Junction", 11.00, 76.90), loc("b", "Bravo", 11.01, 76.91), loc("c", "Charlie", 10.99, 76.91),
              loc("d", "Delta", 11.00, 76.92), loc("e", "Echo", 11.02, 76.93), loc("f", "Foxtrot", 11.00, 76.95)}},
            {"roads",
             {road("AB", "a", "b", 2, 60), road("BD", "b", "d", 2, 60), road("AC", "a", "c", 1, 20),
              road("CD", "c", "d", 1.5, 20), road("AE", "a", "e", 5, 100), road("ED", "e", "d", 5, 100),
              road("DF", "d", "f", 3, 50)}}};
}

// testNetwork() with the given roads' congestion levels changed.
json congestedNetwork(const vector<pair<string, string>>& levels) {
    json net = testNetwork();
    for (auto& r : net["roads"])
        for (const auto& [id, level] : levels)
            if (r["id"] == id) r["condition"] = level;
    return net;
}

vector<string> roadIds(const RouteView& v) {
    vector<string> ids;
    for (const auto& r : v.roads) ids.push_back(r.id);
    return ids;
}

RouteRequest req(const char* from, const char* to, RouteMode mode = RouteMode::Fastest,
                 VehicleType vehicle = VehicleType::Regular) {
    return RouteRequest{from, to, mode, vehicle};
}

using Path = vector<string>;

// ================================================================ 1. graph

TEST(graph_real_network_loads_and_is_connected) {
    Graph g = Graph::loadFile(CITYPULSE_DATA_FILE);
    CHECK_EQ(g.locationCount(), size_t(34));
    CHECK_EQ(g.roadCount(), size_t(47));
    CHECK(g.isConnected());
    for (const char* id : {"gandhipuram", "peelamedu", "hope_college", "race_course", "ramanathapuram", "singanallur",
                           "saibaba_colony", "rs_puram", "saravanampatti", "vadavalli", "ganapathy", "ondipudur",
                           "coimbatore_airport"})
        CHECK(g.findLocation(id).has_value());
    // Every road carries drawable geometry that starts/ends at its endpoints.
    for (const auto& r : g.roads()) {
        CHECK(r.geometry.size() >= 2);
        CHECK_NEAR(r.geometry.front().first, g.location(r.from).lat, 1e-6);
        CHECK_NEAR(r.geometry.back().second, g.location(r.to).lng, 1e-6);
        CHECK(!r.category.empty());
    }
}

TEST(graph_location_lookup_by_id_and_name) {
    Graph g = Graph::loadFile(CITYPULSE_DATA_FILE);
    const int hope = *g.findLocation("hope_college");
    CHECK_EQ(g.location(hope).name, string("Hope College"));
    CHECK_EQ(*g.findLocation("Hope College"), hope);
    CHECK_EQ(*g.findLocation("  HOPE   college "), hope);  // case/space-insensitive
    CHECK(!g.findLocation("Airport").has_value());       // partial names are not guessed
    CHECK(!g.findLocation("").has_value());
    CHECK(g.findRoad("CBE-AVN-2").has_value());
    CHECK(!g.findRoad("cbe-avn-2").has_value());          // road ids are exact
}

TEST(graph_rejects_duplicate_and_invalid_data) {
    json dupName = testNetwork();
    dupName["locations"].push_back(loc("bravo2", "BRAVO", 11.0, 76.9));  // same name, different case
    bool threw = false;
    try { Graph::fromJson(dupName); } catch (const runtime_error&) { threw = true; }
    CHECK(threw);

    json dupId = testNetwork();
    dupId["roads"].push_back(road("AB", "a", "c", 1, 30));
    threw = false;
    try { Graph::fromJson(dupId); } catch (const runtime_error&) { threw = true; }
    CHECK(threw);

    json badEndpoint = testNetwork();
    badEndpoint["roads"].push_back(road("XX", "a", "nowhere", 1, 30));
    threw = false;
    try { Graph::fromJson(badEndpoint); } catch (const runtime_error&) { threw = true; }
    CHECK(threw);

    json badSpeed = testNetwork();
    badSpeed["roads"][0]["baseSpeedKmh"] = 0;
    threw = false;
    try { Graph::fromJson(badSpeed); } catch (const runtime_error&) { threw = true; }
    CHECK(threw);
}

TEST(graph_every_real_location_pair_is_routable) {
    TrafficSimulator sim(Graph::loadFile(CITYPULSE_DATA_FILE));
    const auto& locs = sim.graph().locations();
    int routes = 0;
    for (const auto& a : locs)
        for (const auto& b : locs)
            if (a.id != b.id) {
                auto plan = sim.route(RouteRequest{a.id, b.id, RouteMode::Fastest, VehicleType::Regular});
                CHECK(!plan.recommended.result.steps.empty());
                ++routes;
            }
    CHECK_EQ(routes, 34 * 33);
}

// ============================================================ hash / heap / queue

TEST(hash_table_insert_find_duplicates_and_growth) {
    HashTable<int> t(4);
    for (int i = 0; i < 1000; ++i) CHECK(t.insert("key-" + to_string(i), i));
    CHECK_EQ(t.size(), size_t(1000));
    CHECK(t.bucketCount() >= size_t(1000 / 0.75));  // rehashed as it grew
    for (int i = 0; i < 1000; ++i) {
        const int* v = t.find("key-" + to_string(i));
        CHECK(v && *v == i);
    }
    CHECK(!t.insert("key-5", 99));  // duplicate rejected, value unchanged
    CHECK_EQ(*t.find("key-5"), 5);
    CHECK(t.find("missing") == nullptr);
    CHECK(t.longestChain() < 12);   // chains stay short with FNV-1a
    CHECK_EQ(normalizeKey("  RS   Puram "), string("rs puram"));
}

TEST(hash_table_collisions_in_one_bucket) {
    // Starts from a single bucket (forcing early rehashes), checks the copy
    // constructor, then deliberately inserts two keys that share a bucket.
    HashTable<int> t(1);
    vector<string> keys = {"a", "b", "c", "d", "e", "f", "g"};
    for (size_t i = 0; i < keys.size(); ++i) CHECK(t.insert(keys[i], static_cast<int>(i)));
    HashTable<int> copy = t;
    for (size_t i = 0; i < keys.size(); ++i) CHECK_EQ(*copy.find(keys[i]), static_cast<int>(i));
    // Two keys mapping to the same bucket must both be retrievable.
    size_t buckets = t.bucketCount();
    string k1 = "x0", k2;
    for (int i = 1; i < 10000 && k2.empty(); ++i) {
        string k = "x" + to_string(i);
        if (fnv1a(k) % buckets == fnv1a(k1) % buckets) k2 = k;
    }
    CHECK(!k2.empty());
    CHECK(t.insert(k1, 100));
    CHECK(t.insert(k2, 200));
    CHECK_EQ(*t.find(k1), 100);
    CHECK_EQ(*t.find(k2), 200);
}

TEST(min_heap_orders_entries) {
    MinHeap h;
    mt19937 rng(42);
    uniform_real_distribution<double> dist(0, 1000);
    vector<double> keys;
    for (int i = 0; i < 500; ++i) {
        keys.push_back(dist(rng));
        h.push(keys.back(), i);
        CHECK(h.isValidHeap());
    }
    sort(keys.begin(), keys.end());
    for (double k : keys) {
        CHECK_EQ(h.top().key, k);
        CHECK_EQ(h.popMin().key, k);
    }
    CHECK(h.empty());
    // Duplicate keys and stale (re-pushed) vertices are both kept and ordered.
    h.push(5, 1);
    h.push(3, 1);
    h.push(5, 2);
    CHECK_EQ(h.popMin().key, 3.0);
    CHECK_EQ(h.size(), size_t(2));
    bool threw = false;
    MinHeap empty;
    try { empty.popMin(); } catch (const out_of_range&) { threw = true; }
    CHECK(threw);
}

TEST(queue_is_fifo) {
    Queue<int> q;
    for (int i = 1; i <= 5; ++i) q.enqueue(i);
    CHECK_EQ(q.size(), size_t(5));
    CHECK_EQ(q.front(), 1);
    for (int i = 1; i <= 5; ++i) CHECK_EQ(q.dequeue(), i);
    CHECK(q.empty());
    q.enqueue(9);  // reusable after emptying (tail reset)
    CHECK_EQ(q.dequeue(), 9);
    bool threw = false;
    try { q.dequeue(); } catch (const out_of_range&) { threw = true; }
    CHECK(threw);
}

// ================================================================ routing

TEST(shortest_distance_route) {
    TrafficSimulator sim(Graph::fromJson(testNetwork()));
    auto plan = sim.route(req("a", "d", RouteMode::Shortest));
    CHECK(roadIds(plan.recommended) == Path({"AC", "CD"}));
    CHECK_NEAR(plan.recommended.result.distanceKm, 2.5, 1e-9);
    CHECK_NEAR(plan.recommended.result.travelMinutes, 1.0 / 18 * 60 + 1.5 / 18 * 60, 1e-9);
}

TEST(fastest_route_uses_time_not_distance) {
    TrafficSimulator sim(Graph::fromJson(testNetwork()));
    auto plan = sim.route(req("a", "d", RouteMode::Fastest));
    CHECK(roadIds(plan.recommended) == Path({"AB", "BD"}));
    CHECK_NEAR(plan.recommended.result.travelMinutes, 2 * (2.0 / 54 * 60), 1e-9);
    CHECK_NEAR(plan.recommended.result.distanceKm, 4.0, 1e-9);
    // Reverse direction gives the same roads in reverse order.
    auto back = sim.route(req("d", "a", RouteMode::Fastest));
    CHECK(roadIds(back.recommended) == Path({"BD", "AB"}));
}

TEST(congestion_reroutes_fastest) {
    const double freeFlow = TrafficSimulator(Graph::fromJson(testNetwork())).route(req("a", "d"))
                                .recommended.result.travelMinutes;
    TrafficSimulator sim(Graph::fromJson(congestedNetwork({{"AB", "severe"}})));
    auto plan = sim.route(req("a", "d"));
    CHECK(roadIds(plan.recommended) == Path({"AE", "ED"}));  // 10+2.2 min via B > 6.67 via E
    CHECK(plan.recommended.result.travelMinutes > freeFlow);
    // Shortest distance ignores congestion for the path but reports slower time.
    auto shortest = sim.route(req("a", "d", RouteMode::Shortest));
    CHECK(roadIds(shortest.recommended) == Path({"AC", "CD"}));
    // Severe congestion: 2 km at 60*0.20 km/h = 10 minutes.
    auto roads = sim.roadsSnapshot();
    CHECK(roads[0].congestion == Congestion::Severe);
    CHECK_NEAR(roads[0].travelMinutes(VehicleType::Regular), 10.0, 1e-9);
    // The older "heavy" level name is read as high.
    TrafficSimulator heavy(Graph::fromJson(congestedNetwork({{"AB", "heavy"}})));
    CHECK(heavy.roadsSnapshot()[0].congestion == Congestion::High);
}

TEST(alternative_route_is_distinct_or_absent) {
    TrafficSimulator sim(Graph::fromJson(testNetwork()));
    auto plan = sim.route(req("a", "d"));
    CHECK(plan.alternative.has_value());
    CHECK(roadIds(*plan.alternative) != roadIds(plan.recommended));
    CHECK(plan.alternative->result.travelMinutes >= plan.recommended.result.travelMinutes);
    // D-F is a bridge: there is only one way to reach F from D.
    auto bridge = sim.route(req("d", "f"));
    CHECK(!bridge.alternative.has_value());
}

TEST(ambulance_mode_routing) {
    TrafficSimulator sim(Graph::fromJson(congestedNetwork({{"AB", "high"}, {"BD", "high"}})));
    // Regular: A-B-D = 2 x 5 min = 10 > A-E-D 6.67, so it detours.
    CHECK(roadIds(sim.route(req("a", "d")).recommended) == Path({"AE", "ED"}));
    // Ambulance: high factor 0.70 -> 2 x 2.86 min = 5.71 < A-E-D 6.0, so it stays direct.
    auto amb = sim.route(req("a", "d", RouteMode::Fastest, VehicleType::Ambulance));
    CHECK(roadIds(amb.recommended) == Path({"AB", "BD"}));
    CHECK_NEAR(amb.recommended.result.travelMinutes, 2 * (2.0 / 42 * 60), 1e-9);
}

TEST(unknown_locations) {
    TrafficSimulator sim(Graph::fromJson(testNetwork()));
    CHECK(throwsCode(ErrorCode::LocationNotFound, [&] { sim.route(req("a", "zulu")); }));
    CHECK(throwsCode(ErrorCode::LocationNotFound, [&] { sim.route(req("", "d")); }));
    CHECK(throwsCode(ErrorCode::SameEndpoints, [&] { sim.route(req("a", "Alpha Junction")); }));
    // Names resolve through the hash table.
    auto plan = sim.route(RouteRequest{"alpha junction", "DELTA", RouteMode::Fastest, VehicleType::Regular});
    CHECK_EQ(sim.graph().location(plan.target).id, string("d"));
}

TEST(unreachable_destination) {
    json net = testNetwork();
    net["locations"].push_back(loc("g", "Golf", 11.05, 76.99));  // no roads
    Graph g = Graph::fromJson(net);
    CHECK(!g.isConnected());
    TrafficSimulator sim(move(g));
    CHECK(throwsCode(ErrorCode::NoRoute, [&] { sim.route(req("a", "g")); }));
    CHECK(!sim.route(req("a", "f")).recommended.result.steps.empty());
}

// ================================================================ API layer

TEST(api_json_envelopes_and_status_codes) {
    TrafficSimulator sim(Graph::fromJson(testNetwork()));
    Api api(sim, "test");

    auto h = api.health();
    CHECK_EQ(h.status, 200);
    CHECK(h.body["success"] == true);
    CHECK(h.body["data"]["engine"] == "cpp");

    auto r = api.route(R"({"source":"a","destination":"d","mode":"fastest","vehicleType":"regular"})");
    CHECK_EQ(r.status, 200);
    const json& rec = r.body["data"]["recommended"];
    CHECK(rec["pathIds"] == json({"a", "b", "d"}));
    CHECK(rec["roadIds"] == json({"AB", "BD"}));
    CHECK(rec["geometry"].is_array() && rec["geometry"].size() >= 3);
    CHECK(rec["summary"].is_string());
    CHECK(rec["simulated"] == true);
    CHECK(r.body["data"]["alternative"].is_object());

    auto byName = api.route(R"({"source":"Alpha Junction","destination":"delta","mode":"shortest"})");
    CHECK_EQ(byName.status, 200);
    CHECK(byName.body["data"]["recommended"]["roadIds"] == json({"AC", "CD"}));
    CHECK(byName.body["data"]["mode"] == "shortest");

    auto amb = api.route(R"({"source":"a","destination":"d","mode":"ambulance"})");
    CHECK(amb.body["data"]["vehicleType"] == "ambulance");

    struct Case { const char* body; int status; const char* code; };
    for (const Case& c : vector<Case>{
             {"{not json", 400, "INVALID_JSON"},
             {"[1,2]", 400, "INVALID_JSON"},
             {R"({"source":"a"})", 400, "MISSING_FIELD"},
             {R"({"source":5,"destination":"d"})", 400, "INVALID_REQUEST"},
             {R"({"source":"a","destination":"d","mode":"teleport"})", 400, "INVALID_REQUEST"},
             {R"({"source":"a","destination":"d","vehicleType":"bus"})", 400, "INVALID_REQUEST"},
             {R"({"source":"a","destination":"zulu"})", 404, "LOCATION_NOT_FOUND"},
             {R"({"source":"a","destination":"a"})", 400, "SAME_ENDPOINTS"}}) {
        auto res = api.route(c.body);
        CHECK_EQ(res.status, c.status);
        CHECK(res.body["success"] == false);
        CHECK_EQ(res.body["code"].get<string>(), string(c.code));
        CHECK(res.body["error"].is_string());
    }
}

TEST(api_roads_locations_events) {
    json net = congestedNetwork({{"AB", "severe"}});
    net["locations"].push_back(loc("g", "Golf", 11.05, 76.99));  // unreachable
    TrafficSimulator sim(Graph::fromJson(net));
    Api api(sim, "test");

    auto unreachable = api.route(R"({"source":"a","destination":"g"})");
    CHECK_EQ(unreachable.status, 409);
    CHECK(unreachable.body["code"] == "NO_ROUTE");

    auto congested = api.route(R"({"source":"a","destination":"d"})");
    CHECK(congested.body["data"]["recommended"]["roadIds"] == json({"AE", "ED"}));

    auto roads = api.roads(true);
    CHECK_EQ(roads.status, 200);
    CHECK_EQ(roads.body["data"]["roads"].size(), size_t(7));
    CHECK(roads.body["data"]["roads"][0]["geometry"].is_array());
    CHECK(roads.body["data"]["roads"][0]["congestion"] == "severe");
    CHECK_NEAR(roads.body["data"]["roads"][0]["currentTimeMinutes"].get<double>(), 10.0, 1e-9);
    CHECK(!api.roads(false).body["data"]["roads"][0].contains("geometry"));

    auto loc = api.locations(string("  bravo "));
    CHECK_EQ(loc.status, 200);
    CHECK(loc.body["data"]["location"]["id"] == "b");
    CHECK_EQ(api.locations(string("nowhere")).status, 404);
    CHECK_EQ(api.locations(nullopt).body["data"]["count"].get<int>(), 7);

    CHECK_EQ(api.events(string("abc")).status, 400);
    CHECK_EQ(api.events(string("0")).status, 400);
    auto events = api.events(string("5"));
    CHECK_EQ(events.status, 200);
    CHECK_EQ(events.body["data"]["events"].size(), size_t(1));  // the startup event
    CHECK(events.body["data"]["events"][0]["timestamp"].is_string());

    CHECK_EQ(Api::notFound("/api/nope").status, 404);
    CHECK(Api::methodNotAllowed("DELETE", "/api/route").body["code"] == "METHOD_NOT_ALLOWED");
}

// ================================================================== main

int main() {
    int failedTests = 0;
    for (auto& [name, fn] : registry()) {
        const int before = g_failures;
        try {
            fn();
        } catch (const exception& e) {
            ++g_failures;
            cerr << "    EXCEPTION: " << e.what() << "\n";
        }
        const bool ok = g_failures == before;
        if (!ok) ++failedTests;
        cout << (ok ? "[PASS] " : "[FAIL] ") << name << "\n";
    }
    cout << "\n" << registry().size() - failedTests << "/" << registry().size() << " tests passed, " << g_checks
              << " checks, " << g_failures << " failed checks\n";
    return g_failures == 0 ? 0 : 1;
}
