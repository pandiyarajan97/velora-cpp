#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cstring>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "core.hpp"
#include "database.hpp"
#include "json.hpp"
#include "security.hpp"

namespace velora {

struct Request {
    std::string method;
    std::string path;
    std::map<std::string, std::string> headers;
    std::map<std::string, std::string> query;
    std::map<std::string, std::string> params;
    std::string raw_body;
    std::optional<Row> user;

    JsonValue json_body() const {
        if (Str::trim(raw_body).empty()) return JsonValue(JsonObject{});
        try { return JsonValue::parse(raw_body); } catch (...) { return JsonValue(JsonObject{}); }
    }

    std::string bearer_token() const {
        auto it = headers.find("authorization");
        if (it == headers.end()) return "";
        const auto& v = it->second;
        if (v.rfind("Bearer ", 0) == 0 || v.rfind("bearer ", 0) == 0) return Str::trim(v.substr(7));
        return "";
    }

    std::string query_param(const std::string& k, const std::string& fallback = "") const {
        auto it = query.find(k);
        return it != query.end() ? it->second : fallback;
    }
};

struct Response {
    int status = 200;
    std::string content_type = "application/json; charset=utf-8";
    std::map<std::string, std::string> headers;
    std::string body;

    static Response json(int code, const JsonValue& v) {
        return Response{code, "application/json; charset=utf-8", {}, v.dump()};
    }
    static Response html(int code, std::string h) {
        return Response{code, "text/html; charset=utf-8", {}, std::move(h)};
    }
    static Response no_content() {
        return Response{204, "text/plain; charset=utf-8", {}, ""};
    }
};

struct RouteDef {
    std::string method;
    std::string uri;
    std::string name;
    bool require_auth = false;
    std::function<Response(Request&)> handler;
    std::vector<std::string> segments;
};

/// Velora C++20 Application, IoC Container, Router, OpenAPI 3.1 Generator & POSIX TCP HTTP Server.
class VeloraApp : public Container {
public:
    DatabaseManager db;
    AuthManager auth;
    Gate gate;

    explicit VeloraApp(std::string app_key = "velora-cpp20-default-32-byte-secret")
        : auth(db, std::move(app_key)) {
        db.create_table("users");
        db.create_table("posts");
        db.create_table("personal_access_tokens");

        route("GET", "/openapi.json", "openapi", false, [this](Request&) {
            return Response::json(200, openapi_spec());
        });
        route("GET", "/docs", "docs", false, [](Request&) {
            return Response::html(200,
                "<!doctype html><html><body style=\"font-family:system-ui;max-width:860px;margin:40px auto\">"
                "<h1>Velora C++20 — OpenAPI 3.1</h1>"
                "<p><a href=\"/openapi.json\">/openapi.json</a></p>"
                "<pre id=\"s\"></pre><script>fetch('/openapi.json').then(r=>r.json()).then(d=>s.textContent=JSON.stringify(d,null,2));</script>"
                "</body></html>");
        });
    }

    ~VeloraApp() { stop(); }

    void route(const std::string& method, const std::string& uri, const std::string& name,
               bool require_auth, std::function<Response(Request&)> handler) {
        routes_.push_back(RouteDef{method, uri, name, require_auth, std::move(handler), split_segments(uri)});
    }

    const std::vector<RouteDef>& routes() const { return routes_; }

    Response dispatch(Request& req) {
        return run_in_scope([&]() -> Response {
            auto req_segs = split_segments(req.path);
            bool path_matched = false;
            for (const auto& r : routes_) {
                auto params = match_segments(r.segments, req_segs);
                if (!params.has_value()) continue;
                path_matched = true;
                if (r.method != req.method) continue;

                req.params = *params;
                if (r.require_auth) {
                    auto u = auth.verify_token(req.bearer_token());
                    if (!u.has_value()) {
                        return Response::json(401, JsonObject{{"message", "Unauthenticated."}});
                    }
                    req.user = u;
                }
                return r.handler(req);
            }
            if (path_matched) {
                return Response::json(405, JsonObject{{"message", "Method Not Allowed."}});
            }
            return Response::json(404, JsonObject{{"message", "Not Found."}});
        });
    }

    JsonValue openapi_spec() const {
        JsonObject paths;
        for (const auto& r : routes_) {
            if (r.uri == "/openapi.json" || r.uri == "/docs") continue;
            JsonObject ops;
            if (auto it = paths.find(r.uri); it != paths.end() && it->second.is_object()) {
                ops = std::get<JsonObject>(it->second.data);
            }
            JsonObject op{{"summary", r.name}};
            if (r.require_auth) {
                op["security"] = JsonArray{JsonValue(JsonObject{{"BearerAuth", JsonArray{}}})};
            }
            std::string m_lower = r.method;
            for (char& c : m_lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            ops[m_lower] = JsonValue(std::move(op));
            paths[r.uri] = JsonValue(std::move(ops));
        }
        return JsonValue(JsonObject{
            {"openapi", "3.1.0"},
            {"info", JsonObject{{"title", "Velora C++20"}, {"version", "1.0.0"}}},
            {"paths", JsonValue(std::move(paths))}
        });
    }

    int start(int port = 8080) {
        listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listen_fd_ < 0) throw std::runtime_error("socket() failed");
        int opt = 1;
        ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = ::inet_addr("127.0.0.1");
        addr.sin_port = htons(static_cast<uint16_t>(port));
        if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
            throw std::runtime_error("bind() failed");
        }
        if (::listen(listen_fd_, 128) < 0) {
            ::close(listen_fd_);
            listen_fd_ = -1;
            throw std::runtime_error("listen() failed");
        }
        socklen_t len = sizeof(addr);
        ::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&addr), &len);
        int bound_port = ntohs(addr.sin_port);

        running_ = true;
        accept_thread_ = std::thread([this]() {
            while (running_) {
                sockaddr_in cli{};
                socklen_t clen = sizeof(cli);
                int cfd = ::accept(listen_fd_, reinterpret_cast<sockaddr*>(&cli), &clen);
                if (cfd < 0) break;
                std::thread([this, cfd]() {
                    handle_client(cfd);
                    ::close(cfd);
                }).detach();
            }
        });
        return bound_port;
    }

    void stop() {
        if (!running_.exchange(false)) return;
        if (listen_fd_ >= 0) {
            ::shutdown(listen_fd_, SHUT_RDWR);
            ::close(listen_fd_);
            listen_fd_ = -1;
        }
        if (accept_thread_.joinable()) accept_thread_.join();
    }

private:
    void handle_client(int fd) {
        std::string buf;
        char chunk[4096];
        std::size_t header_end = std::string::npos;
        while ((header_end = buf.find("\r\n\r\n")) == std::string::npos) {
            ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) return;
            buf.append(chunk, static_cast<std::size_t>(n));
            if (buf.size() > 1048576) return;
        }

        std::string hdr_block = buf.substr(0, header_end);
        std::string body = buf.substr(header_end + 4);
        std::istringstream hs(hdr_block);
        std::string req_line;
        std::getline(hs, req_line);
        if (!req_line.empty() && req_line.back() == '\r') req_line.pop_back();

        std::istringstream rl(req_line);
        std::string method, target;
        rl >> method >> target;

        Request req;
        req.method = method;
        auto qpos = target.find('?');
        if (qpos == std::string::npos) {
            req.path = target;
        } else {
            req.path = target.substr(0, qpos);
            parse_query(target.substr(qpos + 1), req.query);
        }

        std::size_t content_len = 0;
        std::string line;
        while (std::getline(hs, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            auto col = line.find(':');
            if (col == std::string::npos) continue;
            auto k = Str::trim(line.substr(0, col));
            for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            auto v = Str::trim(line.substr(col + 1));
            req.headers[k] = v;
            if (k == "content-length") {
                try { content_len = std::stoull(v); } catch (...) {}
            }
        }

        while (body.size() < content_len) {
            ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0) break;
            body.append(chunk, static_cast<std::size_t>(n));
        }
        if (body.size() > content_len) body.resize(content_len);
        req.raw_body = std::move(body);

        Response resp = dispatch(req);
        std::ostringstream out;
        out << "HTTP/1.1 " << resp.status << " OK\r\n"
            << "Content-Type: " << resp.content_type << "\r\n"
            << "Content-Length: " << resp.body.size() << "\r\n"
            << "Connection: close\r\n";
        for (const auto& [k, v] : resp.headers) {
            out << k << ": " << v << "\r\n";
        }
        out << "\r\n" << resp.body;
        std::string wire = out.str();
        std::size_t sent = 0;
        while (sent < wire.size()) {
            ssize_t n = ::send(fd, wire.data() + sent, wire.size() - sent, 0);
            if (n <= 0) break;
            sent += static_cast<std::size_t>(n);
        }
    }

    static std::vector<std::string> split_segments(const std::string& p) {
        std::vector<std::string> out;
        std::istringstream ss(p);
        std::string seg;
        while (std::getline(ss, seg, '/')) {
            if (!seg.empty()) out.push_back(seg);
        }
        return out;
    }

    static std::optional<std::map<std::string, std::string>> match_segments(
        const std::vector<std::string>& route_segs,
        const std::vector<std::string>& req_segs) {
        if (route_segs.size() != req_segs.size()) return std::nullopt;
        std::map<std::string, std::string> params;
        for (std::size_t i = 0; i < route_segs.size(); ++i) {
            const auto& rs = route_segs[i];
            if (rs.size() >= 2 && rs.front() == '{' && rs.back() == '}') {
                params[rs.substr(1, rs.size() - 2)] = req_segs[i];
            } else if (rs != req_segs[i]) {
                return std::nullopt;
            }
        }
        return params;
    }

    static void parse_query(const std::string& qs, std::map<std::string, std::string>& out) {
        std::istringstream ss(qs);
        std::string pair;
        while (std::getline(ss, pair, '&')) {
            auto eq = pair.find('=');
            if (eq == std::string::npos) out[pair] = "";
            else out[pair.substr(0, eq)] = pair.substr(eq + 1);
        }
    }

    std::vector<RouteDef> routes_;
    std::atomic<bool> running_{false};
    int listen_fd_ = -1;
    std::thread accept_thread_;
};

} // namespace velora
