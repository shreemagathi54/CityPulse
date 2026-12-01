// CityPulse - MinHeap.h
//
// Binary min-heap of (key, vertex) pairs stored in an array: the children of
// index i are 2i+1 and 2i+2, its parent is (i-1)/2. Used as Dijkstra's
// priority queue (priority_queue is deliberately not used).
//
// Decrease-key strategy: "lazy deletion". When Dijkstra finds a shorter path to
// a vertex it pushes a new entry instead of updating the old one. The outdated
// (stale) entry is recognised and skipped when it is popped, because its key is
// larger than the vertex's best known distance. This keeps the heap simple while
// preserving correctness; the heap holds at most O(E) entries.
//
// Complexity (n entries):
//   push    : O(log n)   sift-up
//   popMin  : O(log n)   move last to root, sift-down
//   top     : O(1)
#pragma once

#include <cstddef>
#include <vector>

namespace citypulse {

using namespace std;

struct HeapEntry {
    double key;
    int vertex;
};

class MinHeap {
public:
    void push(double key, int vertex);
    HeapEntry popMin();                 // precondition: !empty()
    const HeapEntry& top() const;       // precondition: !empty()
    bool empty() const { return data_.empty(); }
    size_t size() const { return data_.size(); }
    void clear() { data_.clear(); }

    // True if every parent key <= its children's keys (used by tests).
    bool isValidHeap() const;

private:
    void siftUp(size_t i);
    void siftDown(size_t i);

    vector<HeapEntry> data_;
};

}  // namespace citypulse
