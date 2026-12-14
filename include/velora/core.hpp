#pragma once

#include <any>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace velora {

struct Str {
    static std::string slug(const std::string& input) {
        std::string out;
        bool last_dash = true;
        for (unsigned char ch : input) {
            if (std::isalnum(ch)) {
                out.push_back(static_cast<char>(std::tolower(ch)));
                last_dash = false;
            } else if (!last_dash) {
                out.push_back('-');
                last_dash = true;
            }
        }
        while (!out.empty() && out.back() == '-') out.pop_back();
        return out;
    }

    static std::string random(std::size_t len = 16) {
        static constexpr char hex[] = "0123456789abcdef";
        std::random_device rd;
        std::mt19937_64 gen(rd());
        std::string out;
        out.reserve(len);
        for (std::size_t i = 0; i < len; ++i) {
            out.push_back(hex[gen() % 16]);
        }
        return out;
    }

    static std::string trim(const std::string& s) {
        auto b = s.find_first_not_of(" \t\r\n");
        if (b == std::string::npos) return "";
        auto e = s.find_last_not_of(" \t\r\n");
        return s.substr(b, e - b + 1);
    }
};

class EnvLoader {
public:
    static void load(const std::string& path, bool overwrite = false) {
        std::ifstream f(path);
        if (!f.is_open()) return;
        std::string line;
        while (std::getline(f, line)) {
            line = Str::trim(line);
            if (line.empty() || line[0] == '#') continue;
            auto eq = line.find('=');
            if (eq == std::string::npos || eq == 0) continue;
            auto key = Str::trim(line.substr(0, eq));
            auto val = Str::trim(line.substr(eq + 1));
            if (val.size() >= 2 && ((val.front() == '"' && val.back() == '"') || (val.front() == '\'' && val.back() == '\''))) {
                val = val.substr(1, val.size() - 2);
            }
            setenv(key.c_str(), val.c_str(), overwrite ? 1 : 0);
        }
    }

    static std::string get(const std::string& key, const std::string& fallback = "") {
        const char* v = std::getenv(key.c_str());
        return (v && *v) ? std::string(v) : fallback;
    }
};

/// Laravel-inspired IoC Dependency Injection Container supporting transient, singleton, and thread-local request-scoped bindings.
class Container {
public:
    using Factory = std::function<std::any(Container&)>;

    void bind(const std::string& key, Factory factory) {
        std::lock_guard lock(mu_);
        bindings_[key] = {std::move(factory), false, false};
    }

    void singleton(const std::string& key, Factory factory) {
        std::lock_guard lock(mu_);
        bindings_[key] = {std::move(factory), true, false};
    }

    void scoped(const std::string& key, Factory factory) {
        std::lock_guard lock(mu_);
        bindings_[key] = {std::move(factory), false, true};
    }

    void instance(const std::string& key, std::any val) {
        std::lock_guard lock(mu_);
        instances_[key] = std::move(val);
    }

    template <typename Fn>
    auto run_in_scope(Fn&& fn) {
        struct ScopeGuard {
            ScopeGuard() { scope_map() = std::make_unique<std::unordered_map<std::string, std::any>>(); }
            ~ScopeGuard() { scope_map().reset(); }
        } guard;
        return fn();
    }

    template <typename T>
    T make(const std::string& key) {
        {
            std::lock_guard lock(mu_);
            if (auto it = instances_.find(key); it != instances_.end()) {
                return std::any_cast<T>(it->second);
            }
        }

        Binding b;
        {
            std::lock_guard lock(mu_);
            auto it = bindings_.find(key);
            if (it == bindings_.end()) {
                throw std::runtime_error("Container binding not found: " + key);
            }
            b = it->second;
        }

        if (b.is_scoped && scope_map()) {
            if (auto it = scope_map()->find(key); it != scope_map()->end()) {
                return std::any_cast<T>(it->second);
            }
        }

        auto& active = resolving_set();
        if (!active.insert(key).second) {
            throw std::runtime_error("Circular dependency detected while resolving: " + key);
        }

        std::any created;
        try {
            created = b.factory(*this);
        } catch (...) {
            active.erase(key);
            throw;
        }
        active.erase(key);

        if (b.is_singleton) {
            std::lock_guard lock(mu_);
            instances_[key] = created;
        } else if (b.is_scoped && scope_map()) {
            (*scope_map())[key] = created;
        }
        return std::any_cast<T>(created);
    }

private:
    struct Binding {
        Factory factory;
        bool is_singleton = false;
        bool is_scoped = false;
    };

    static std::unique_ptr<std::unordered_map<std::string, std::any>>& scope_map() {
        thread_local std::unique_ptr<std::unordered_map<std::string, std::any>> map;
        return map;
    }

    static std::set<std::string>& resolving_set() {
        thread_local std::set<std::string> active;
        return active;
    }

    std::mutex mu_;
    std::unordered_map<std::string, Binding> bindings_;
    std::unordered_map<std::string, std::any> instances_;
};

} // namespace velora
