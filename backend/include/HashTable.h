// CityPulse - HashTable.h
//
// Custom hash table with separate chaining, used for:
//   - location id   -> graph vertex index
//   - location name -> graph vertex index (case-insensitive, via normalizeKey)
//   - road id       -> road index
//
// Hash: 64-bit FNV-1a. Buckets: a vector of singly linked chains.
// Collisions: keys that land in the same bucket share its chain.
// Growth: the bucket array doubles when size / buckets exceeds 0.75.
//
// Complexity (n entries, b buckets, load factor a = n/b <= 0.75):
//   insert / find / contains : O(1) expected, O(n) worst case (all keys in one chain)
//   rehash                   : O(n), amortised O(1) per insert
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace citypulse {

using namespace std;

uint64_t fnv1a(const string& key);

// Lower-cases ASCII letters, trims, and collapses internal whitespace runs to one
// space, so " Hope  COLLEGE " and "hope college" map to the same key.
string normalizeKey(const string& text);

template <typename V>
class HashTable {
public:
    explicit HashTable(size_t initialBuckets = 16)
        : buckets_(initialBuckets < 1 ? 1 : initialBuckets) {}

    HashTable(const HashTable& other) : buckets_(other.buckets_.size()), size_(0) {
        for (const auto& head : other.buckets_)
            for (Node* n = head.get(); n; n = n->next.get()) insert(n->key, n->value);
    }
    HashTable& operator=(const HashTable& other) {
        if (this != &other) {
            HashTable copy(other);
            buckets_.swap(copy.buckets_);
            swap(size_, copy.size_);
        }
        return *this;
    }
    HashTable(HashTable&&) noexcept = default;
    HashTable& operator=(HashTable&&) noexcept = default;

    // Returns false (and leaves the table unchanged) if the key already exists:
    // duplicates are rejected rather than silently overwritten.
    bool insert(const string& key, const V& value) {
        if (find(key)) return false;
        if (static_cast<double>(size_ + 1) / buckets_.size() > kMaxLoadFactor) rehash(buckets_.size() * 2);
        auto& head = buckets_[indexFor(key, buckets_.size())];
        auto node = make_unique<Node>(Node{key, value, move(head)});
        head = move(node);
        ++size_;
        return true;
    }

    const V* find(const string& key) const {
        for (Node* n = buckets_[indexFor(key, buckets_.size())].get(); n; n = n->next.get())
            if (n->key == key) return &n->value;
        return nullptr;
    }

    bool contains(const string& key) const { return find(key) != nullptr; }
    size_t size() const { return size_; }
    size_t bucketCount() const { return buckets_.size(); }

    // Longest chain length: a quick way to inspect collision behaviour in tests.
    size_t longestChain() const {
        size_t best = 0;
        for (const auto& head : buckets_) {
            size_t len = 0;
            for (Node* n = head.get(); n; n = n->next.get()) ++len;
            if (len > best) best = len;
        }
        return best;
    }

private:
    struct Node {
        string key;
        V value;
        unique_ptr<Node> next;
    };

    static constexpr double kMaxLoadFactor = 0.75;

    static size_t indexFor(const string& key, size_t buckets) {
        return static_cast<size_t>(fnv1a(key) % buckets);
    }

    void rehash(size_t newBuckets) {
        vector<unique_ptr<Node>> fresh(newBuckets);
        for (auto& head : buckets_) {
            while (head) {
                unique_ptr<Node> node = move(head);
                head = move(node->next);
                auto& dst = fresh[indexFor(node->key, newBuckets)];
                node->next = move(dst);
                dst = move(node);
            }
        }
        buckets_.swap(fresh);
    }

    vector<unique_ptr<Node>> buckets_;
    size_t size_ = 0;
};

}  // namespace citypulse
