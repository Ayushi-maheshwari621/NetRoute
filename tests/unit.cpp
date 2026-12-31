#include "netroute/control.hpp"
#include "netroute/graph.hpp"
#include <type_traits>
#ifdef LOCAL_CHECK
#include <cassert>
#define TEST(group,name) void name()
#define CHECK(x) assert(x)
#else
#include <gtest/gtest.h>
#define CHECK(x) ASSERT_TRUE(x)
#endif
using namespace nr;
const std::vector<Backend> servers{{{"a",1},3},{{"b",2},1}};
TEST(Network, ownership) {
    static_assert(!std::is_copy_constructible_v<Socket>);
    int fd = open("/dev/null",O_RDONLY);
    CHECK(fd >= 0);
    {
        Socket a(fd), b(std::move(a));
        CHECK(!a && b);
        a = std::move(b);
        CHECK(a && !b);
    }
    CHECK(fcntl(fd,F_GETFD) == -1 && errno == EBADF);
}
TEST(Network, deadline) {
    int pair[2];
    CHECK(socketpair(AF_UNIX,SOCK_STREAM,0,pair)==0);
    Socket sender(pair[0]), receiver(pair[1]);
    // A full socket lets us test the non-writable timeout without a remote host.
    char data[4096]{};
    while (send(sender.get(),data,sizeof data,MSG_NOSIGNAL)>0) {}
    CHECK(errno == EAGAIN || errno == EWOULDBLOCK);
    auto until = Clock::now()+Ms(40);
    CHECK(!finishConnect(sender.get(),until));
    CHECK(Clock::now() >= until);
}
TEST(Control, strategies) {
    Registry rr(servers,"rr"), weighted(servers,"weighted"), least(servers,"least");
    for (int i=0; i<10; ++i) CHECK(rr.reserve("")->index == size_t(i%2));
    for (size_t i : {0,0,1,0}) CHECK(weighted.reserve("")->index == i);
    auto a = least.reserve("");
    CHECK(least.reserve("")->index == 1);
    a.reset();
    CHECK(least.reserve("")->index == 0);
    Registry hash(servers,"ip_hash");
    bool seen[2]{};
    for (int i=1; i<100; ++i) {
        auto ip = "10.0.0." + std::to_string(i);
        auto id = hash.reserve(ip)->index;
        CHECK(hash.reserve(ip)->index == id);
        seen[id] = true;
    }
    CHECK(seen[0] && seen[1]);
    for (int i : {0,1}) {
        CHECK(!rr.probe(i,false,2,2));
        CHECK(rr.probe(i,false,2,2));
    }
    CHECK(!rr.reserve(""));
    CHECK(!rr.probe(1,true,2,2));
    CHECK(rr.probe(1,true,2,2));
    CHECK(rr.reserve("")->index == 1);
}
TEST(Control, refill) {
    Limiter l(1,2);
    auto t = Clock::time_point{};
    CHECK(l.allow("a",t));
    CHECK(!l.allow("a",t+Ms(499)));
    CHECK(l.allow("b",t));
    CHECK(l.allow("a",t+Ms(500)));
    CHECK(l.size()==2);
    l.expire(t+Ms(60000));
    CHECK(l.size()==1);
    l.expire(t+Ms(90000));
    CHECK(l.size()==0);
    Limiter off(1,0);
    for (int i=0; i<500; ++i) CHECK(off.allow("a",t));
    CHECK(off.size()==0);
}
TEST(Control, shutdownPool) {
    std::promise<void> started, release;
    bool drained = false;
    {
        Pool pool(1,1);
        bool first = pool.submit([&]{ started.set_value(); release.get_future().wait(); });
        started.get_future().wait();
        bool second = pool.submit([&]{ drained=true; });
        bool overflow = pool.submit([]{});
        release.set_value();
        CHECK(first && second && !overflow);
    }
    CHECK(drained);
}

TEST(Routing, paths) {
    Graph g;
    for (auto n : {"A","B","C","D","E","F","X"}) g.node(n);
    g.link("A","B",4); g.link("A","C",2); g.link("B","C",1);
    g.link("B","D",5); g.link("C","E",8); g.link("D","E",2);
    g.link("D","F",6); g.link("E","F",3);
    Graph::Path first{13,{"A","C","B","D","E","F"}}, second{13,{"A","C","E","F"}};
    CHECK(g.path("A","F")==first);
    g.edit("D","B","remove");
    CHECK(g.path("A","F")==second);
    g.edit("B","D","restore");
    CHECK(g.path("A","F")==first);
    g.edit("A","C","weight",0);
    CHECK(g.path("A","F")->first==11);
    CHECK(!g.path("A","X"));
    CHECK(g.path("A","A")->first==0);
    bool unknown=false, negative=false;
    try { g.path("Z","A"); } catch (std::invalid_argument&) { unknown=true; }
    try { g.link("A","B",-1); } catch (std::invalid_argument&) { negative=true; }
    CHECK(unknown && negative);
}
TEST(Routing, zeroCycle) {
    Graph g;
    for (auto n : {"S","A","B","C","T"}) g.node(n);
    g.link("S","T",1);
    g.link("S","A",0);
    g.link("A","B",0);
    g.link("B","C",0);
    g.link("A","C",0);
    g.link("C","T",1);
    Graph::Path expected{1,{"S","A","B","C","T"}};
    CHECK(g.path("S","T")==expected);
    CHECK(g.reachable("T","S"));
    g.edit("C","T","remove");
    g.edit("S","T","remove");
    CHECK(!g.reachable("T","S"));
}
TEST(Control, concurrentLeases) {
    Registry registry(servers,"least");
    std::atomic<int> first{};
    std::promise<void> release;
    auto gate = release.get_future().share();
    std::vector<std::thread> threads;
    std::atomic<int> ready{};
    for (int i=0; i<24; ++i) threads.emplace_back([&]{
        auto lease = registry.reserve("");
        if (lease->index==0) ++first;
        ++ready;
        gate.wait();
    });
    while (ready<24) std::this_thread::yield();
    release.set_value();
    for (auto& thread : threads) thread.join();
    CHECK(first==12);
    CHECK(registry.reserve("")->index==0);
}
TEST(Control, thresholds) {
    for (auto mode : {"least","rr","weighted","ip_hash"}) {
        Registry r(servers,mode);
        CHECK(!r.probe(0,false,2,2));
        CHECK(!r.probe(0,true,2,2));
        CHECK(!r.probe(0,false,2,2));
        CHECK(r.probe(0,false,2,2));
        CHECK(r.reserve("ip")->index==1);
        CHECK(!r.reserve("ip",{false,true}));
        CHECK(r.probe(1,false,1,2));
        CHECK(!r.available() && !r.reserve("ip"));
        CHECK(!r.probe(0,true,2,2));
        CHECK(!r.probe(0,false,2,2));
        CHECK(!r.probe(0,true,2,2));
        CHECK(r.probe(0,true,2,2));
        CHECK(r.available() && r.reserve("ip")->index==0);
    }
}
#ifdef LOCAL_CHECK
int main() {
    ownership(); deadline(); strategies(); refill(); shutdownPool(); paths();
    zeroCycle(); concurrentLeases(); thresholds();
}
#endif
