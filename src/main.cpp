#include "netroute/control.hpp"
#include "netroute/json.hpp"
#include <csignal>
#include <iostream>
#include <set>
#include <sys/resource.h>

using namespace nr;
namespace {
struct Config {
    Endpoint listen;
    std::vector<Backend> nodes;
    std::string strategy;
    int workers, queue, timeout, idle, interval, failures, recoveries, burst, rate;

    explicit Config(const Json& j) {
        fields(j,{"bind","port","strategy","workers","queue","connect_ms","idle_ms",
                  "probe_ms","failures","recoveries","burst","rate","backends"});
        listen = {has(j,"bind") ? token(field(j,"bind")) : "127.0.0.1", number(j,"port",8080,1,65535)};
        strategy = has(j,"strategy") ? str(field(j,"strategy")) : "rr";
        workers = number(j,"workers",128,1,4096);
        queue = number(j,"queue",256);
        timeout = number(j,"connect_ms",1000);
        idle = number(j,"idle_ms",30000);
        interval = number(j,"probe_ms",1000);
        failures = number(j,"failures",2);
        recoveries = number(j,"recoveries",2);
        burst = number(j,"burst",200);
        rate = number(j,"rate",100,0);
        std::set<std::pair<std::string,int>> endpoints;
        for (const auto& b : array(field(j,"backends"))) {
            fields(b,{"host","port","weight"});
            auto host = token(field(b,"host"));
            int port = number(b,"port",0,1,65535);
            if (!endpoints.emplace(host,port).second)
                throw std::invalid_argument("duplicate backend");
            if (port == listen.port && (host == listen.host ||
                ((host == "localhost" || host == "127.0.0.1") &&
                 (listen.host == "localhost" || listen.host == "127.0.0.1" || listen.host == "0.0.0.0"))))
                throw std::invalid_argument("backend points to listener");
            nodes.push_back({{host,port},number(b,"weight",1)});
        }
        if (nodes.empty()) throw std::invalid_argument("empty backends");
    }
};

std::mutex output;
template<class... T> void logLine(T... parts) {
    std::lock_guard lock(output);
    (std::cerr << ... << parts) << '\n';
}
struct Metrics {
    std::atomic<unsigned long long> accepted{}, rejected{}, active{}, completed{}, errors{}, bytes{}, duration{};
    std::atomic<unsigned long long> peak{}, full{}, limited{}, unavailable{};
    void beginRelay() {
        auto count = ++active;
        auto old = peak.load();
        while (count > old && !peak.compare_exchange_weak(old,count)) {}
    }
    void report() {
        rusage usage{};
        getrusage(RUSAGE_SELF,&usage);
        auto rss = usage.ru_maxrss;
#ifdef __APPLE__
        rss /= 1024;
#endif
        auto cpu = [](timeval t){ return t.tv_sec*1000000LL + t.tv_usec; };
        logLine("accepted=",accepted.load()," rejected=",rejected.load()," active=",active.load(),
                " completed=",completed.load()," errors=",errors.load()," bytes=",bytes.load(),
                " total_ms=",duration.load()," peak=",peak.load()," full=",full.load(),
                " limited=",limited.load()," unavailable=",unavailable.load(),
                " cpu_us=",cpu(usage.ru_utime)+cpu(usage.ru_stime)," rss_kib=",rss);
    }
};

struct Proxy {
    const Config& c;
    Registry registry;
    Metrics metrics{};
    explicit Proxy(const Config& config) : c(config), registry(c.nodes,c.strategy) {}

    void serve(Socket client, const std::string& ip) {
        std::vector<bool> tried(c.nodes.size());
        while (!stopping) {
            auto slot = registry.reserve(ip,tried);
            if (!slot) break;
            auto i = slot->index;
            tried[i] = true;
            auto server = c.nodes[i].address.openSocket(false,c.timeout);
            if (!server) {
                if (stopping) break;
                ++metrics.errors;
                logLine("connect failed backend=",i);
                continue;
            }
            auto start = Clock::now();
            metrics.beginRelay();
            if (!relay(client.get(),server.get(),c.idle,metrics.bytes)) ++metrics.errors;
            --metrics.active;
            ++metrics.completed;
            metrics.duration += std::chrono::duration_cast<Ms>(Clock::now()-start).count();
            return;
        }
        ++metrics.rejected;
        if (!stopping) {
            ++metrics.unavailable;
            logLine("no available backend");
        }
    }

    void monitor() {
        while (!stopping) {
            for (size_t i=0; i<c.nodes.size() && !stopping; ++i) {
                bool ok = bool(c.nodes[i].address.openSocket(false,c.timeout));
                if (registry.probe(i,ok,c.failures,c.recoveries))
                    logLine("backend=",i,ok ? " up" : " down");
            }
            auto until = Clock::now()+Ms(c.interval);
            while (!stopping && Clock::now()<until)
                std::this_thread::sleep_until(std::min(until,Clock::now()+Ms(50)));
        }
    }

    void run() {
        auto listener = c.listen.openSocket(true);
        if (!listener) throw std::runtime_error("cannot bind listener");
        Limiter limit(c.burst,c.rate);
        {
            Pool pool(c.workers,c.queue);
            // Even if admission throws, stop the probe loop before joining workers.
            struct MonitorGuard {
                std::thread health;
                ~MonitorGuard() {
                    stopping = true;
                    health.join();
                }
            } guard{std::thread([this]{ monitor(); })};
            logLine("listening ",c.listen.host,":",c.listen.port," strategy=",c.strategy);
            auto next = Clock::now()+std::chrono::seconds(5);
            while (!stopping) {
                if (Clock::now() >= next) {
                    limit.expire();
                    metrics.report();
                    next = Clock::now()+std::chrono::seconds(5);
                }
                pollfd p{listener.get(),POLLIN,0};
                int n = poll(&p,1,100);
                if (!n || (n < 0 && retry())) continue;
                if (stopping) break;
                if (n < 0 || !(p.revents & POLLIN))
                    throw std::runtime_error("listener poll failed");
                sockaddr_in addr{};
                socklen_t len = sizeof addr;
                Socket client(accept(listener.get(),reinterpret_cast<sockaddr*>(&addr),&len));
                if (!client) {
                    if (!retry()) { ++metrics.errors; std::this_thread::sleep_for(Ms(20)); }
                    continue;
                }
                ++metrics.accepted;
                char ip[INET_ADDRSTRLEN]{};
                inet_ntop(AF_INET,&addr.sin_addr,ip,sizeof ip);
                if (!limit.allow(ip)) {
                    ++metrics.limited;
                } else if (!registry.available()) {
                    ++metrics.unavailable;
                    logLine("no available backend");
                } else if (pool.submit([this,s=std::move(client),key=std::string(ip)]() mutable {
                        serve(std::move(s),key);
                    })) {
                    continue;
                } else {
                    ++metrics.full;
                }
                ++metrics.rejected;
            }
            stopping = true;
            listener = Socket();
        }
        metrics.report();
    }
};
}
int main(int argc, char** argv) {
    std::signal(SIGINT, [](int){ stopping = true; });
    std::signal(SIGTERM, [](int){ stopping = true; });
    try {
        if (argc>2) throw std::invalid_argument("usage: netroute [config.json]");
        Config config(File(argc>1 ? argv[1] : "config/servers.json").root);
        Proxy(config).run();
    } catch (const std::exception& e) {
        std::cerr << "netroute: " << e.what() << '\n';
        return 1;
    }
}
