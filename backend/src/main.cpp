// CityPulse - main.cpp
//
// Crow HTTP server: adapts the framework-independent Api handlers to REST routes,
// adds CORS for the allowed frontend origins and (optionally) serves the static
// frontend files so the whole app runs from one address.
//
// Usage: citypulse_server [--port 8080] [--data PATH] [--web-root DIR | --no-static]
//                         [--threads N] [--allow-origin URL]...
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "crow.h"

#include "Api.h"
#include "Graph.h"
#include "TrafficSimulator.h"

#ifndef CITYPULSE_VERSION
#define CITYPULSE_VERSION "dev"
#endif

using namespace std;
namespace fs = filesystem;
using citypulse::Api;
using citypulse::ApiResponse;

namespace {

crow::response toCrow(const ApiResponse& r) {
    crow::response res(r.status);
    res.set_header("Content-Type", "application/json; charset=utf-8");
    res.set_header("Cache-Control", "no-store");
    res.body = r.body.dump();
    return res;
}

// CORS + request-origin policy (enforced before any handler runs):
//   - a request whose Origin header is not on the allow-list gets 403, so other
//     websites cannot read data from the API;
//   - CORS preflights (OPTIONS) get CORS headers only for allowed origins;
//   - POST bodies must be application/json (415 otherwise), so a cross-site page
//     cannot skip the preflight with a "simple" text/plain POST.
// Responses to allowed origins echo that origin (never "*").
struct CorsMiddleware {
    struct context {};
    vector<string> allowedOrigins;

    bool isAllowed(const string& origin) const {
        return find(allowedOrigins.begin(), allowedOrigins.end(), origin) != allowedOrigins.end();
    }

    void before_handle(crow::request& req, crow::response& res, context&) {
        const string& origin = req.get_header_value("Origin");
        if (!origin.empty() && !isAllowed(origin)) {
            res = toCrow(Api::error(403, "ORIGIN_NOT_ALLOWED", "Requests from " + origin + " are not allowed."));
            res.end();
            return;
        }
        if (req.method == crow::HTTPMethod::Post &&
            req.get_header_value("Content-Type").rfind("application/json", 0) != 0) {
            res = toCrow(Api::error(415, "UNSUPPORTED_MEDIA_TYPE", "POST bodies must use Content-Type: application/json."));
            res.end();
        }
    }

    // Crow itself answers OPTIONS (204 + Allow); this adds the CORS headers to that
    // reply and to every normal response for allowed origins.
    void after_handle(crow::request& req, crow::response& res, context&) {
        const string& origin = req.get_header_value("Origin");
        if (origin.empty() || !isAllowed(origin)) return;
        res.set_header("Access-Control-Allow-Origin", origin);
        res.set_header("Vary", "Origin");
        if (req.method == crow::HTTPMethod::Options) {
            res.set_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
            res.set_header("Access-Control-Allow-Headers", "Content-Type");
            res.set_header("Access-Control-Max-Age", "600");
        }
    }
};

using App = crow::App<CorsMiddleware>;

// Wraps a handler so that any method other than `allowed` gets a JSON 405.
template <typename F>
auto only(crow::HTTPMethod allowed, F handler) {
    return [allowed, handler](const crow::request& req) {
        if (req.method != allowed) return toCrow(Api::methodNotAllowed(crow::method_name(req.method), req.url));
        return toCrow(handler(req));
    };
}

optional<string> queryParam(const crow::request& req, const char* key) {
    const char* v = req.url_params.get(key);
    if (!v) return nullopt;
    return string(v);
}

struct Options {
    int port = 8080;
    int threads = 4;
    string dataPath;
    string webRoot;
    bool serveStatic = true;
    vector<string> extraOrigins;
};

// Look for a path relative to the working directory, then its parents, so the
// server works when started from the repo root, backend/ or backend/build/.
string findUpwards(const vector<string>& candidates) {
    for (const string& prefix : {"", "../", "../../"})
        for (const auto& c : candidates)
            if (fs::exists(prefix + c)) return fs::weakly_canonical(prefix + c).string();
    return {};
}

bool parseArgs(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        string a = argv[i];
        auto next = [&](const char* name) -> string {
            if (i + 1 >= argc) throw runtime_error(string(name) + " needs a value");
            return argv[++i];
        };
        if (a == "--port") o.port = stoi(next("--port"));
        else if (a == "--threads") o.threads = stoi(next("--threads"));
        else if (a == "--data") o.dataPath = next("--data");
        else if (a == "--web-root") o.webRoot = next("--web-root");
        else if (a == "--no-static") o.serveStatic = false;
        else if (a == "--allow-origin") o.extraOrigins.push_back(next("--allow-origin"));
        else if (a == "--help" || a == "-h") {
            cout << "citypulse_server [--port 8080] [--data backend/data/network.json] [--web-root .]\n"
                         "                 [--no-static] [--threads 4] [--allow-origin http://host:port]\n";
            return false;
        } else throw runtime_error("unknown argument: " + a);
    }
    if (o.port < 1 || o.port > 65535) throw runtime_error("--port must be 1-65535");
    if (o.threads < 1 || o.threads > 64) throw runtime_error("--threads must be 1-64");
    if (o.dataPath.empty()) o.dataPath = findUpwards({"backend/data/network.json", "data/network.json"});
    if (o.dataPath.empty()) throw runtime_error("network data not found; pass --data PATH");
    if (o.serveStatic && o.webRoot.empty()) {
        string index = findUpwards({"index.html"});
        if (!index.empty()) o.webRoot = fs::path(index).parent_path().string();
    }
    return true;
}

// Serves files from the web root: only top-level files and tests/, only known
// extensions, no traversal. Everything else is a 404.
void serveStatic(const string& webRoot, const crow::request& req, crow::response& res) {
    string rel = req.url;
    if (rel.empty() || rel == "/") rel = "/index.html";
    rel.erase(0, 1);
    static const vector<string> allowedExt = {".html", ".js", ".css", ".svg", ".png", ".ico"};
    const bool safeChars = all_of(rel.begin(), rel.end(), [](unsigned char c) {
        return isalnum(c) || c == '.' || c == '_' || c == '-' || c == '/';
    });
    const fs::path path = fs::path(webRoot) / rel;
    const string ext = path.extension().string();
    const bool allowedDir = rel.find('/') == string::npos || rel.rfind("tests/", 0) == 0;
    if (!safeChars || rel.find("..") != string::npos || !allowedDir ||
        find(allowedExt.begin(), allowedExt.end(), ext) == allowedExt.end() || !fs::is_regular_file(path)) {
        res = crow::response(404, "Not found");
        res.set_header("Content-Type", "text/plain");
        res.end();
        return;
    }
    res.set_static_file_info_unsafe(path.string());  // path validated above
    res.set_header("Cache-Control", "no-cache");
    res.end();
}

}  // namespace

int main(int argc, char** argv) {
    Options opt;
    try {
        if (!parseArgs(argc, argv, opt)) return 0;
    } catch (const exception& e) {
        cerr << "Error: " << e.what() << "\n";
        return 2;
    }

    unique_ptr<citypulse::TrafficSimulator> simulator;
    try {
        auto graph = citypulse::Graph::loadFile(opt.dataPath);
        if (!graph.isConnected()) cerr << "Warning: the road network is not fully connected.\n";
        simulator = make_unique<citypulse::TrafficSimulator>(move(graph));
    } catch (const exception& e) {
        cerr << "Failed to load network: " << e.what() << "\n";
        return 1;
    }
    Api api(*simulator, CITYPULSE_VERSION);

    App app;
    auto& cors = app.get_middleware<CorsMiddleware>();
    for (const string host : {"localhost", "127.0.0.1"}) {
        cors.allowedOrigins.push_back("http://" + host + ":" + to_string(opt.port));
        for (int livePort : {5500, 5501})  // VS Code Live Server
            cors.allowedOrigins.push_back("http://" + host + ":" + to_string(livePort));
    }
    for (const auto& o : opt.extraOrigins) cors.allowedOrigins.push_back(o);

    // Every route accepts all common methods so a wrong method gets a JSON 405
    // (OPTIONS is left to Crow, which answers CORS preflights with 204).
    using M = crow::HTTPMethod;
#define CITYPULSE_METHODS methods(M::Get, M::Post, M::Put, M::Patch, M::Delete)

    CROW_ROUTE(app, "/api/health").CITYPULSE_METHODS(only(M::Get, [&](const crow::request&) { return api.health(); }));
    CROW_ROUTE(app, "/api/locations").CITYPULSE_METHODS(only(M::Get, [&](const crow::request& req) {
        return api.locations(queryParam(req, "name"));
    }));
    CROW_ROUTE(app, "/api/roads").CITYPULSE_METHODS(only(M::Get, [&](const crow::request& req) {
        return api.roads(queryParam(req, "geometry").value_or("true") != "false");
    }));
    CROW_ROUTE(app, "/api/route").CITYPULSE_METHODS(only(M::Post, [&](const crow::request& req) {
        return api.route(req.body);
    }));
    CROW_ROUTE(app, "/api/events").CITYPULSE_METHODS(only(M::Get, [&](const crow::request& req) {
        return api.events(queryParam(req, "limit"));
    }));

    // Unknown API paths get a JSON 404. These are real routes (not Crow's catch-all)
    // because Crow resolves the catch-all before headers are parsed and drops its body.
    auto apiNotFound = [](const crow::request& req) { return toCrow(Api::notFound(req.url)); };
    CROW_ROUTE(app, "/api").CITYPULSE_METHODS(apiNotFound);
    CROW_ROUTE(app, "/api/<path>").CITYPULSE_METHODS([apiNotFound](const crow::request& req, string) {
        return apiNotFound(req);
    });

    // Static frontend files (GET only).
    const string webRoot = opt.serveStatic ? opt.webRoot : string();
    auto staticHandler = [webRoot](const crow::request& req, crow::response& res) {
        if (webRoot.empty() || req.method != M::Get) {
            res = crow::response(404, "Not found");
            res.end();
            return;
        }
        serveStatic(webRoot, req, res);
    };
    CROW_ROUTE(app, "/").CITYPULSE_METHODS(staticHandler);
    CROW_ROUTE(app, "/<path>").CITYPULSE_METHODS([staticHandler](const crow::request& req, crow::response& res,
                                                                string) { staticHandler(req, res); });
#undef CITYPULSE_METHODS

    CROW_CATCHALL_ROUTE(app)([](crow::response& res) {
        res = crow::response(404, "Not found");
        res.end();
    });

    app.loglevel(crow::LogLevel::Warning);
    cout << "CityPulse C++ backend " << CITYPULSE_VERSION << "\n"
              << "  Network : " << simulator->graph().locationCount() << " locations, "
              << simulator->graph().roadCount() << " roads (" << opt.dataPath << ")\n"
              << "  API     : http://localhost:" << opt.port << "/api/health\n";
    if (!webRoot.empty()) cout << "  App     : http://localhost:" << opt.port << "/  (serving " << webRoot << ")\n";
    cout << "  Stop    : Ctrl+C\n" << flush;

    // Bound to the loopback interface only: this is a local development server.
    app.bindaddr("127.0.0.1").port(static_cast<uint16_t>(opt.port))
        .concurrency(static_cast<uint16_t>(opt.threads)).run();
    return 0;
}
