#pragma once
#include <fstream>
#include <algorithm>
#include <initializer_list>
#include <set>
#include <string_view>
#include <vector>
#include <string>
#include <stdexcept>
#ifdef LOCAL_CHECK
#include <simdjson.h>
#else
#include <nlohmann/json.hpp>
#endif

namespace nr {
#ifdef LOCAL_CHECK
using Json = simdjson::dom::element;
struct File {
    simdjson::dom::parser parser;
    Json root;
    explicit File(const std::string& path) : root(parser.load(path).value()) {}
};
inline Json field(Json j, const char* k) { return j.at_key(k).value(); }
inline bool has(Json j, const char* k) { return !j.at_key(k).error(); }
inline auto array(Json j) { return j.get_array().value(); }
inline std::string str(Json j) { return std::string(j.get_string().value()); }
inline long long integer(Json j) { return j.get_int64().value(); }
#else
using Json = nlohmann::json;
struct File {
    Json root;
    explicit File(const std::string& path) {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("cannot open " + path);
        // The DOM normally overwrites duplicate keys. Reject them during parsing.
        std::vector<std::set<std::string>> objects;
        root = Json::parse(in, [&](int, Json::parse_event_t event, Json& value) {
            using Event = Json::parse_event_t;
            if (event == Event::object_start) objects.emplace_back();
            if (event == Event::object_end) objects.pop_back();
            if (event == Event::key && !objects.back().insert(value.get<std::string>()).second)
                throw std::invalid_argument("duplicate JSON field");
            return true;
        });
    }
};
inline const Json& field(const Json& j, const char* k) { return j.at(k); }
inline bool has(const Json& j, const char* k) { return j.contains(k); }
inline const Json& array(const Json& j) {
    if (!j.is_array()) throw std::invalid_argument("expected array");
    return j;
}
inline std::string str(const Json& j) { return j.get<std::string>(); }
inline long long integer(const Json& j) {
    if (j.is_number_unsigned()) {
        auto n = j.get<unsigned long long>();
        if (n > 2147483647ULL) throw std::invalid_argument("integer too large");
        return static_cast<long long>(n);
    }
    if (!j.is_number_integer() || j > 2147483647LL || j < -2147483648LL)
        throw std::invalid_argument("expected 32-bit integer");
    return j.get<long long>();
}
#endif
inline void fields(const Json& j, std::initializer_list<std::string_view> allowed) {
#ifdef LOCAL_CHECK
    std::set<std::string_view> seen;
    auto object = j.get_object().value();
    for (auto entry : object) {
        auto key = entry.key;
        if (!seen.insert(key).second) throw std::invalid_argument("duplicate JSON field");
#else
    if (!j.is_object()) throw std::invalid_argument("expected object");
    for (auto it = j.begin(); it != j.end(); ++it) {
        std::string_view key = it.key();
#endif
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end())
            throw std::invalid_argument("unknown field " + std::string(key));
    }
}
inline std::string token(const Json& j) {
    auto text = str(j);
    if (text.empty() || std::any_of(text.begin(),text.end(),[](unsigned char c){
            return c <= 32 || c == 127;
        })) throw std::invalid_argument("expected nonempty name without whitespace");
    return text;
}
inline int number(const Json& j, const char* key, int fallback, int low=1, int high=2147483647) {
    auto n = has(j,key) ? integer(field(j,key)) : fallback;
    if (n < low || n > high) throw std::invalid_argument(key);
    return static_cast<int>(n);
}
}
