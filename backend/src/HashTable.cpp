// CityPulse - HashTable.cpp: hashing and key normalisation helpers.
#include "HashTable.h"

#include <cctype>

namespace citypulse {

using namespace std;

uint64_t fnv1a(const string& key) {
    uint64_t hash = 1469598103934665603ULL;  // FNV offset basis
    for (unsigned char c : key) {
        hash ^= c;
        hash *= 1099511628211ULL;                  // FNV prime
    }
    return hash;
}

string normalizeKey(const string& text) {
    string out;
    out.reserve(text.size());
    bool pendingSpace = false;
    for (unsigned char c : text) {
        if (isspace(c)) {
            pendingSpace = !out.empty();
            continue;
        }
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(static_cast<char>(tolower(c)));
    }
    return out;
}

}  // namespace citypulse
