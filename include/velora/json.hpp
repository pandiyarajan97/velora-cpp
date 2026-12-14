#pragma once

#include <cctype>
#include <iomanip>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>

namespace velora {

struct JsonValue;
using JsonArray = std::vector<JsonValue>;
using JsonObject = std::map<std::string, JsonValue>;

/// Lightweight, self-contained C++20 JSON value, serializer, and recursive-descent parser.
struct JsonValue {
    using Storage = std::variant<std::nullptr_t, bool, long long, double, std::string, JsonArray, JsonObject>;
    Storage data;

    JsonValue() : data(nullptr) {}
    JsonValue(std::nullptr_t) : data(nullptr) {}
    JsonValue(bool b) : data(b) {}
    JsonValue(int i) : data(static_cast<long long>(i)) {}
    JsonValue(long long i) : data(i) {}
    JsonValue(double d) : data(d) {}
    JsonValue(const char* s) : data(std::string(s ? s : "")) {}
    JsonValue(std::string s) : data(std::move(s)) {}
    JsonValue(JsonArray a) : data(std::move(a)) {}
    JsonValue(JsonObject o) : data(std::move(o)) {}

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(data); }
    bool is_object() const { return std::holds_alternative<JsonObject>(data); }
    bool is_array() const { return std::holds_alternative<JsonArray>(data); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }

    std::string as_string(const std::string& fallback = "") const {
        if (auto p = std::get_if<std::string>(&data)) return *p;
        if (auto p = std::get_if<long long>(&data)) return std::to_string(*p);
        if (auto p = std::get_if<bool>(&data)) return *p ? "true" : "false";
        return fallback;
    }

    long long as_int(long long fallback = 0) const {
        if (auto p = std::get_if<long long>(&data)) return *p;
        if (auto p = std::get_if<double>(&data)) return static_cast<long long>(*p);
        if (auto p = std::get_if<std::string>(&data)) {
            try { return std::stoll(*p); } catch (...) { return fallback; }
        }
        return fallback;
    }

    bool as_bool(bool fallback = false) const {
        if (auto p = std::get_if<bool>(&data)) return *p;
        return fallback;
    }

    const JsonValue& get(const std::string& key) const {
        static const JsonValue null_val{};
        if (auto o = std::get_if<JsonObject>(&data)) {
            if (auto it = o->find(key); it != o->end()) return it->second;
        }
        return null_val;
    }

    static std::string escape(const std::string& s) {
        std::string out;
        out.reserve(s.size() + 4);
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default: out.push_back(static_cast<char>(c)); break;
            }
        }
        return out;
    }

    std::string dump() const {
        if (std::holds_alternative<std::nullptr_t>(data)) return "null";
        if (auto p = std::get_if<bool>(&data)) return *p ? "true" : "false";
        if (auto p = std::get_if<long long>(&data)) return std::to_string(*p);
        if (auto p = std::get_if<double>(&data)) {
            std::ostringstream os;
            os << *p;
            return os.str();
        }
        if (auto p = std::get_if<std::string>(&data)) return "\"" + escape(*p) + "\"";
        if (auto p = std::get_if<JsonArray>(&data)) {
            std::string out = "[";
            for (std::size_t i = 0; i < p->size(); ++i) {
                if (i > 0) out += ",";
                out += (*p)[i].dump();
            }
            return out + "]";
        }
        const auto& obj = std::get<JsonObject>(data);
        std::string out = "{";
        bool first = true;
        for (const auto& [k, v] : obj) {
            if (!first) out += ",";
            out += "\"" + escape(k) + "\":" + v.dump();
            first = false;
        }
        return out + "}";
    }

    static JsonValue parse(const std::string& src) {
        std::size_t pos = 0;
        return parse_val(src, pos);
    }

private:
    static void skip_ws(const std::string& s, std::size_t& p) {
        while (p < s.size() && std::isspace(static_cast<unsigned char>(s[p]))) ++p;
    }

    static std::string parse_str(const std::string& s, std::size_t& p) {
        if (p >= s.size() || s[p] != '"') throw std::runtime_error("JSON: expected '\"'");
        ++p;
        std::string out;
        while (p < s.size() && s[p] != '"') {
            if (s[p] == '\\' && p + 1 < s.size()) {
                ++p;
                switch (s[p]) {
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    default: out.push_back(s[p]); break;
                }
            } else {
                out.push_back(s[p]);
            }
            ++p;
        }
        if (p >= s.size()) throw std::runtime_error("JSON: unterminated string");
        ++p;
        return out;
    }

    static JsonValue parse_val(const std::string& s, std::size_t& p) {
        skip_ws(s, p);
        if (p >= s.size()) return JsonValue{};
        char c = s[p];
        if (c == '"') return JsonValue(parse_str(s, p));
        if (c == '{') {
            ++p;
            JsonObject obj;
            skip_ws(s, p);
            if (p < s.size() && s[p] == '}') { ++p; return JsonValue(std::move(obj)); }
            while (p < s.size()) {
                skip_ws(s, p);
                auto k = parse_str(s, p);
                skip_ws(s, p);
                if (p < s.size() && s[p] == ':') ++p;
                obj[std::move(k)] = parse_val(s, p);
                skip_ws(s, p);
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == '}') { ++p; break; }
                break;
            }
            return JsonValue(std::move(obj));
        }
        if (c == '[') {
            ++p;
            JsonArray arr;
            skip_ws(s, p);
            if (p < s.size() && s[p] == ']') { ++p; return JsonValue(std::move(arr)); }
            while (p < s.size()) {
                arr.push_back(parse_val(s, p));
                skip_ws(s, p);
                if (p < s.size() && s[p] == ',') { ++p; continue; }
                if (p < s.size() && s[p] == ']') { ++p; break; }
                break;
            }
            return JsonValue(std::move(arr));
        }
        if (s.compare(p, 4, "true") == 0) { p += 4; return JsonValue(true); }
        if (s.compare(p, 5, "false") == 0) { p += 5; return JsonValue(false); }
        if (s.compare(p, 4, "null") == 0) { p += 4; return JsonValue(nullptr); }
        std::size_t start = p;
        bool is_float = false;
        while (p < s.size() && (std::isdigit(static_cast<unsigned char>(s[p])) || s[p] == '-' || s[p] == '.' || s[p] == 'e' || s[p] == 'E')) {
            if (s[p] == '.' || s[p] == 'e' || s[p] == 'E') is_float = true;
            ++p;
        }
        auto num_str = s.substr(start, p - start);
        if (num_str.empty()) return JsonValue{};
        return is_float ? JsonValue(std::stod(num_str)) : JsonValue(std::stoll(num_str));
    }
};

} // namespace velora
