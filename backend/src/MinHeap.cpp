// CityPulse - MinHeap.cpp
#include "MinHeap.h"

#include <stdexcept>
#include <utility>

namespace citypulse {

using namespace std;

void MinHeap::push(double key, int vertex) {
    data_.push_back({key, vertex});
    siftUp(data_.size() - 1);
}

HeapEntry MinHeap::popMin() {
    if (data_.empty()) throw out_of_range("popMin on empty heap");
    HeapEntry min = data_.front();
    data_.front() = data_.back();
    data_.pop_back();
    if (!data_.empty()) siftDown(0);
    return min;
}

const HeapEntry& MinHeap::top() const {
    if (data_.empty()) throw out_of_range("top on empty heap");
    return data_.front();
}

// Move the entry at i up while it is smaller than its parent.
void MinHeap::siftUp(size_t i) {
    while (i > 0) {
        size_t parent = (i - 1) / 2;
        if (data_[parent].key <= data_[i].key) break;
        swap(data_[parent], data_[i]);
        i = parent;
    }
}

// Move the entry at i down, swapping with its smaller child, until ordered.
void MinHeap::siftDown(size_t i) {
    const size_t n = data_.size();
    while (true) {
        size_t left = 2 * i + 1, right = left + 1, smallest = i;
        if (left < n && data_[left].key < data_[smallest].key) smallest = left;
        if (right < n && data_[right].key < data_[smallest].key) smallest = right;
        if (smallest == i) return;
        swap(data_[i], data_[smallest]);
        i = smallest;
    }
}

bool MinHeap::isValidHeap() const {
    for (size_t i = 1; i < data_.size(); ++i)
        if (data_[(i - 1) / 2].key > data_[i].key) return false;
    return true;
}

}  // namespace citypulse
