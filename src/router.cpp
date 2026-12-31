#include "netroute/graph.hpp"
#include "netroute/json.hpp"
#include <iostream>
#include <sstream>

int main(int argc, char** argv) try {
    using namespace nr;
    if (argc>2) throw std::invalid_argument("usage: router [topology.json]");
    File file(argc>1 ? argv[1] : "config/topology.json");
    fields(file.root,{"nodes","edges"});
    Graph graph;
    for (const auto& n : array(field(file.root,"nodes"))) graph.node(token(n));
    if (graph.empty()) throw std::invalid_argument("empty topology");
    for (const auto& e : array(field(file.root,"edges"))) {
        fields(e,{"a","b","weight"});
        graph.link(str(field(e,"a")),str(field(e,"b")),number(e,"weight",-1,0));
    }
    std::cout << "path A F | reachable A F | remove B D | restore B D | weight B D 5 | quit\n";
    for (std::string line; std::getline(std::cin,line);) {
        try {
            std::istringstream input(line);
            std::string action,a,b,extra;
            int w = 0;
            input >> action;
            if (action == "quit") {
                if (input >> extra) throw std::invalid_argument("invalid arguments");
                break;
            }
            if (!(input >> a >> b) || (action=="weight" && !(input>>w)) || input>>extra)
                throw std::invalid_argument("invalid arguments");
            if (action == "reachable") {
                std::cout << (graph.reachable(a,b) ? "reachable" : "unreachable") << '\n';
            } else if (action == "path" || action == "show") {
                auto result = graph.path(a,b);
                if (!result) { std::cout << "unreachable\n"; continue; }
                bool first = true;
                for (const auto& n : result->second) {
                    std::cout << (first ? "" : "-") << n;
                    first = false;
                }
                std::cout << " cost " << result->first << '\n';
            } else {
                graph.edit(a,b,action,w);
                std::cout << "ok\n";
            }
        } catch (const std::invalid_argument& e) { std::cout << e.what() << '\n'; }
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
