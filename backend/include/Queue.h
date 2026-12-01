// CityPulse - Queue.h
//
// FIFO queue as a singly linked list with head and tail pointers.
// Used by: Graph::isConnected (breadth-first search frontier).
//
// Complexity: enqueue O(1), dequeue O(1), front O(1), size O(1),
//             forEach O(n).
#pragma once

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>

namespace citypulse {

using namespace std;

template <typename T>
class Queue {
public:
    Queue() = default;
    Queue(const Queue& other) { other.forEach([this](const T& v) { enqueue(v); }); }
    Queue& operator=(const Queue& other) {
        if (this != &other) {
            clear();
            other.forEach([this](const T& v) { enqueue(v); });
        }
        return *this;
    }
    Queue(Queue&& other) noexcept
        : head_(move(other.head_)), tail_(other.tail_), size_(other.size_) {
        other.tail_ = nullptr;
        other.size_ = 0;
    }
    Queue& operator=(Queue&& other) noexcept {
        if (this != &other) {
            clear();
            head_ = move(other.head_);
            tail_ = other.tail_;
            size_ = other.size_;
            other.tail_ = nullptr;
            other.size_ = 0;
        }
        return *this;
    }
    // Iterative teardown avoids deep recursion through unique_ptr chains.
    ~Queue() { clear(); }

    void enqueue(T value) {
        auto node = make_unique<Node>(Node{move(value), nullptr});
        Node* raw = node.get();
        if (tail_) tail_->next = move(node);
        else head_ = move(node);
        tail_ = raw;
        ++size_;
    }

    T dequeue() {
        if (!head_) throw out_of_range("dequeue on empty queue");
        T value = move(head_->value);
        head_ = move(head_->next);
        if (!head_) tail_ = nullptr;
        --size_;
        return value;
    }

    const T& front() const {
        if (!head_) throw out_of_range("front on empty queue");
        return head_->value;
    }

    bool empty() const { return size_ == 0; }
    size_t size() const { return size_; }

    void clear() {
        while (head_) head_ = move(head_->next);
        tail_ = nullptr;
        size_ = 0;
    }

    // Visits elements front to back without removing them.
    template <typename F>
    void forEach(F&& visit) const {
        for (const Node* n = head_.get(); n; n = n->next.get()) visit(n->value);
    }

private:
    struct Node {
        T value;
        unique_ptr<Node> next;
    };
    unique_ptr<Node> head_;
    Node* tail_ = nullptr;
    size_t size_ = 0;
};

}  // namespace citypulse
