#pragma once
#include <functional>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace nr {
class Graph {
    struct Edge { int weight; bool up; };
    std::map<std::string,std::map<std::string,Edge>> adj;
    void check(const std::string& name) const {
        if (!adj.contains(name)) throw std::invalid_argument("unknown node " + name);
    }
public:
    using Path = std::pair<long long,std::vector<std::string>>;
    bool empty() const { return adj.empty(); }
    void node(const std::string& name) {
        if (name.empty() || !adj.try_emplace(name).second)
            throw std::invalid_argument("empty or duplicate node");
    }
    bool reachable(const std::string& from, const std::string& to) const {
        check(from);
        check(to);
        std::queue<std::string> pending;
        std::set<std::string> seen{from};
        pending.push(from);
        while (!pending.empty()) {
            auto u = pending.front();
            pending.pop();
            if (u == to) return true;
            for (const auto& [v,e] : adj.at(u))
                if (e.up && seen.insert(v).second) pending.push(v);
        }
        return false;
    }
    void link(std::string a, std::string b, int weight) {
        check(a);
        check(b);
        if (weight < 0) throw std::invalid_argument("negative weight");
        if (adj[a].contains(b)) throw std::invalid_argument("duplicate link");
        adj[a][b] = adj[b][a] = Edge{weight,true};
    }
    void edit(std::string a, std::string b, const std::string& action, int value=0) {
        check(a);
        check(b);
        if (!adj[a].contains(b)) throw std::invalid_argument("unknown link");
        auto& e = adj[a][b];
        if (action == "remove") e.up = false;
        else if (action == "restore") e.up = true;
        else if (action == "weight" && value >= 0) e.weight = value;
        else throw std::invalid_argument("invalid command or weight");
        adj[b][a] = e;
    }
    std::optional<Path> path(std::string from, std::string to) const {
        check(from);
        check(to);
        // Pair ordering compares cost first, then the complete node sequence.
        std::priority_queue<Path,std::vector<Path>,std::greater<Path>> heap;
        std::set<std::string> settled;
        heap.push({0,{from}});
        while (!heap.empty()) {
            auto [cost,route] = heap.top();
            heap.pop();
            auto u = route.back();
            if (!settled.insert(u).second) continue;
            if (u == to) return Path{cost,route};
            for (const auto& [v,e] : adj.at(u)) {
                if (!e.up || settled.contains(v)) continue;
                route.push_back(v);
                heap.push({cost+e.weight,route});
                route.pop_back();
            }
        }
        return {};
    }
};
}
