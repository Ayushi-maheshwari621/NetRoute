#pragma once
#include <sys/socket.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace nr {
using Clock = std::chrono::steady_clock;
using Ms = std::chrono::milliseconds;
inline std::atomic<bool> stopping{false};
static_assert(std::atomic<bool>::is_always_lock_free);

class Socket {
    int fd;
public:
    explicit Socket(int n = -1) : fd(n) {
        if (fd < 0) return;
        int flags;
        do { flags = fcntl(fd,F_GETFL); } while (flags < 0 && errno == EINTR);
        int rc = -1;
        if (flags >= 0) {
            do { rc = fcntl(fd,F_SETFL,flags | O_NONBLOCK); } while (rc < 0 && errno == EINTR);
        }
        if (rc < 0) {
            close(fd);
            fd = -1;
        }
    }
    ~Socket() { if (fd >= 0) close(fd); }
    Socket(Socket&& s) noexcept : fd(std::exchange(s.fd, -1)) {}
    Socket& operator=(Socket&& s) noexcept {
        Socket old(std::move(s));
        std::swap(fd, old.fd);
        return *this;
    }
    int get() const { return fd; }
    explicit operator bool() const { return fd >= 0; }
};

inline bool retry() { return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK; }

// Wait for a pending nonblocking connect. Writability alone does not imply success.
inline bool finishConnect(int fd, Clock::time_point deadline) {
    pollfd p{fd, POLLOUT, 0};
    while (!stopping) {
        auto left = std::chrono::ceil<Ms>(deadline - Clock::now()).count();
        if (left <= 0) return false;
        int n = poll(&p, 1, std::min<long long>(100, left));
        if (!n || (n < 0 && retry())) continue;
        int error = 0;
        socklen_t len = sizeof error;
        if (n < 0) break;
        int rc;
        do { rc = getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&len); }
        while (rc < 0 && errno == EINTR);
        if (!rc && !error && (p.revents & POLLOUT)) return true;
        break;
    }
    return false;
}

struct Endpoint {
    std::string host;
    int port;
    Socket openSocket(bool listener, int timeout = 0) const {
        addrinfo hints{}, *raw = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &raw))
            return Socket();
        std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> list(raw, freeaddrinfo);
        auto deadline = Clock::now() + Ms(timeout);
        for (auto a = raw; a && !stopping; a = a->ai_next) {
            if (!listener && Clock::now() >= deadline) break;
            int rawFd;
            do { rawFd = socket(AF_INET, SOCK_STREAM, 0); } while (rawFd < 0 && errno == EINTR);
            Socket s(rawFd);
            if (!s) continue;
            int fd = s.get(), one = 1;
            if (listener) {
                setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
                if (!bind(fd, a->ai_addr, a->ai_addrlen) && !listen(fd, 512)) return s;
                continue;
            }
            if (!connect(fd, a->ai_addr, a->ai_addrlen)) return s;
            if (errno != EINPROGRESS && !retry()) continue;
            if (finishConnect(fd,deadline)) return s;
        }
        return Socket();
    }
};

// One pending chunk per direction. Read again only after it drains.
inline bool relay(int client, int server, int idle, std::atomic<unsigned long long>& bytes) {
    struct Flow {
        char data[32768];
        size_t pos = 0, end = 0;
        bool done = false;
    } flow[2];
    int fd[] = {client, server};
    auto last = Clock::now();
    while (!stopping && !(flow[0].done && flow[1].done)) {
        auto left = std::chrono::ceil<Ms>(last + Ms(idle) - Clock::now()).count();
        if (left <= 0) return false;
        pollfd p[2]{};
        for (int i : {0,1}) {
            auto& f = flow[i];
            if (f.pos < f.end) p[1-i].events |= POLLOUT;
            else if (!f.done) p[i].events |= POLLIN;
        }
        for (int i : {0,1}) p[i].fd = p[i].events ? fd[i] : -1;
        if (poll(p, 2, std::min<long long>(100, left)) < 0) {
            if (retry()) continue;
            return false;
        }
        for (int i : {0,1}) {
            auto& f = flow[i];
            if (f.done) continue;
            bool writing = f.pos < f.end;
            int j = writing ? 1-i : i;
            if (!(p[j].revents & ((writing ? POLLOUT : POLLIN) | POLLHUP | POLLERR | POLLNVAL)))
                continue;
            auto n = writing ? send(fd[j], f.data + f.pos, f.end - f.pos, MSG_NOSIGNAL)
                             : recv(fd[j], f.data, sizeof f.data, 0);
            if (n < 0) {
                if (retry()) continue;
                return false;
            }
            if (!n) {
                if (writing) return false;
                f.done = true;
                while (shutdown(fd[1-i], SHUT_WR) < 0) {
                    if (errno == EINTR) continue;
                    if (errno != ENOTCONN) return false;
                    break;
                }
            } else if (writing) {
                f.pos += n;
                bytes += n;
            } else {
                f.pos = 0;
                f.end = n;
            }
            last = Clock::now();
        }
    }
    return true;
}
}
