#pragma once
#include "socket.hpp"
#include <condition_variable>
#include <future>
#include <thread>
#include <mutex>
#include <queue>
#include <unordered_map>
#include <vector>

namespace nr {
class Pool {
    using Task = std::packaged_task<void()>;
    std::queue<Task> jobs;
    std::mutex mutex;
    std::condition_variable ready;
    bool closing = false;
    size_t limit;
    std::vector<std::thread> workers;

    void work() {
        for (;;) {
            std::unique_lock lock(mutex);
            ready.wait(lock, [&]{ return closing || !jobs.empty(); });
            if (jobs.empty()) return;
            Task task = std::move(jobs.front());
            jobs.pop();
            lock.unlock();
            task();
        }
    }
    void stop() {
        {
            std::lock_guard lock(mutex);
            closing = true;
        }
        ready.notify_all();
        for (auto& w : workers) w.join();
    }
public:
    Pool(int count, int capacity) : limit(capacity) {
        if (count <= 0 || capacity <= 0) throw std::invalid_argument("invalid pool size");
        try {
            while (count--) workers.emplace_back([this]{ work(); });
        } catch (...) { stop(); throw; }
    }
    ~Pool() { stop(); }
    template<class F> bool submit(F task) {
        std::lock_guard lock(mutex);
        if (closing || jobs.size() >= limit) return false;
        jobs.emplace(std::move(task));
        ready.notify_one();
        return true;
    }
};

struct Backend {
    Endpoint address;
    int weight;
    int active = 0, streak = 0;
    long long credit = 0;
    bool healthy = true;
};

class Registry {
    std::mutex mutex;
    std::vector<Backend> nodes;
    std::string strategy;
    size_t cursor = 0;
public:
    Registry(std::vector<Backend> b, std::string mode)
        : nodes(std::move(b)), strategy(mode) {
        if (mode != "rr" && mode != "weighted" && mode != "least" && mode != "ip_hash")
            throw std::invalid_argument("unknown strategy");
    }
    bool available() {
        std::lock_guard lock(mutex);
        return std::any_of(nodes.begin(),nodes.end(),[](const Backend& b){ return b.healthy; });
    }
    struct Lease {
        Registry& owner;
        const size_t index;
        Lease(Registry& r, size_t i) : owner(r), index(i) {}
        Lease(const Lease&) = delete;
        ~Lease() {
            std::lock_guard lock(owner.mutex);
            --owner.nodes[index].active;
        }
    };
    std::unique_ptr<Lease> reserve(const std::string& ip,
                                   const std::vector<bool>& tried = {}) {
        std::lock_guard lock(mutex);
        std::vector<size_t> ids;
        for (size_t i = 0; i < nodes.size(); ++i)
            if (nodes[i].healthy && (tried.empty() || !tried.at(i))) ids.push_back(i);
        if (ids.empty()) return {};
        size_t pick = ids.front();
        if (strategy == "rr") {
            // Keep the cursor in registry coordinates. The eligible list shrinks
            // during retries and changes when health probes update a backend.
            auto next = std::lower_bound(ids.begin(), ids.end(), cursor);
            pick = next == ids.end() ? ids.front() : *next;
            cursor = (pick + 1) % nodes.size();
        }
        if (strategy == "ip_hash") pick = ids[std::hash<std::string>{}(ip) % ids.size()];
        if (strategy == "least")
            for (auto i : ids)
                if (nodes[i].active < nodes[pick].active) pick = i;
        if (strategy == "weighted") {
            long long total = 0;
            for (auto i : ids) {
                total += nodes[i].weight;
                nodes[i].credit += nodes[i].weight;
                if (nodes[i].credit > nodes[pick].credit) pick = i;
            }
            nodes[pick].credit -= total;
        }
        auto lease = std::make_unique<Lease>(*this, pick);
        ++nodes[pick].active;
        return lease;
    }
    bool probe(size_t i, bool ok, int failures, int recoveries) {
        std::lock_guard lock(mutex);
        auto& b = nodes.at(i);
        if (ok == b.healthy) b.streak = 0;
        else if (++b.streak >= (ok ? recoveries : failures)) {
            b.healthy = ok;
            b.credit = b.streak = 0;
            return true;
        }
        return false;
    }
};

// Only the accept loop owns the buckets.
class Limiter {
    using Time = Clock::time_point;
    struct Bucket { double tokens; Time last; };
    std::unordered_map<std::string, Bucket> buckets;
    double burst, rate;
    Time sweep{};
public:
    Limiter(int capacity, int perSecond) : burst(capacity), rate(perSecond) {}
    size_t size() const { return buckets.size(); }
    void expire(Time now = Clock::now()) {
        if (now >= sweep) {
            std::erase_if(buckets, [&](const auto& entry){
                return std::chrono::duration<double>(now-entry.second.last).count()
                    >= std::max(60.0, burst/rate);
            });
            sweep = now + std::chrono::seconds(30);
        }
    }
    bool allow(const std::string& ip, Time now = Clock::now()) {
        if (!rate) return true;
        expire(now);
        auto& b = buckets.try_emplace(ip, Bucket{burst, now}).first->second;
        double elapsed = std::chrono::duration<double>(now-b.last).count();
        b.tokens = std::min(burst, b.tokens + elapsed*rate);
        b.last = now;
        if (b.tokens < 1) return false;
        --b.tokens;
        return true;
    }
};
}
