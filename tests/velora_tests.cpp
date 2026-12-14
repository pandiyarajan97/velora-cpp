#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cassert>
#include <iostream>
#include <sstream>
#include <string>

#include "app.hpp"

namespace {

struct HttpReply {
    int status = 0;
    std::string headers;
    std::string body;
};

HttpReply send_http(int port, const std::string& method, const std::string& path,
                    const std::string& body = "", const std::string& bearer = "") {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = ::inet_addr("127.0.0.1");
    addr.sin_port = htons(static_cast<uint16_t>(port));
    int rc = ::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    assert(rc == 0);

    std::ostringstream req;
    req << method << " " << path << " HTTP/1.1\r\n"
        << "Host: 127.0.0.1\r\n"
        << "Content-Type: application/json\r\n"
        << "Content-Length: " << body.size() << "\r\n";
    if (!bearer.empty()) req << "Authorization: Bearer " << bearer << "\r\n";
    req << "Connection: close\r\n\r\n" << body;

    std::string raw = req.str();
    std::size_t sent = 0;
    while (sent < raw.size()) {
        ssize_t n = ::send(fd, raw.data() + sent, raw.size() - sent, 0);
        assert(n > 0);
        sent += static_cast<std::size_t>(n);
    }

    std::string full;
    char buf[4096];
    ssize_t n;
    while ((n = ::recv(fd, buf, sizeof(buf), 0)) > 0) {
        full.append(buf, static_cast<std::size_t>(n));
    }
    ::close(fd);

    auto sep = full.find("\r\n\r\n");
    assert(sep != std::string::npos);
    std::string hdrs = full.substr(0, sep);
    std::string resp_body = full.substr(sep + 4);

    auto sp1 = hdrs.find(' ');
    assert(sp1 != std::string::npos);
    int status = std::stoi(hdrs.substr(sp1 + 1, 3));
    return HttpReply{status, hdrs, resp_body};
}

} // namespace

int main() {
    auto ctx = velora_app::create_application(".env");
    auto& app = *ctx.app;

    // 1. IoC Container: transient, singleton, scoped, circular detection
    app.bind("rand", [](velora::Container&) { return velora::Str::random(12); });
    assert(app.make<std::string>("rand") != app.make<std::string>("rand"));

    app.singleton("app_ver", [](velora::Container&) { return std::string("1.0.0"); });
    assert(app.make<std::string>("app_ver") == "1.0.0");

    app.scoped("req_id", [](velora::Container&) { return velora::Str::random(10); });
    std::string r1 = app.run_in_scope([&]() {
        auto a = app.make<std::string>("req_id");
        auto b = app.make<std::string>("req_id");
        assert(a == b);
        return a;
    });
    std::string r2 = app.run_in_scope([&]() { return app.make<std::string>("req_id"); });
    assert(r1 != r2);

    app.bind("cyc_a", [](velora::Container& c) { return c.make<int>("cyc_b"); });
    app.bind("cyc_b", [](velora::Container& c) { return c.make<int>("cyc_a"); });
    bool caught_circular = false;
    try {
        app.make<int>("cyc_a");
    } catch (const std::runtime_error& e) {
        caught_circular = std::string(e.what()).find("Circular") != std::string::npos;
    }
    assert(caught_circular);

    // 2. Hashing & JWT
    auto hashed = velora::HashManager::make("secret123");
    assert(velora::HashManager::check("secret123", hashed));
    assert(!velora::HashManager::check("wrong", hashed));
    auto jwt = app.auth.issue_jwt(42, 3600);
    assert(jwt.find('.') != std::string::npos);

    // 3. Full-stack real POSIX TCP HTTP Server Tests
    int port = app.start(0);

    auto home = send_http(port, "GET", "/");
    assert(home.status == 200);
    assert(home.body.find("Velora C++20 Enterprise Framework") != std::string::npos);

    auto health = send_http(port, "GET", "/health");
    assert(health.status == 200);
    assert(health.body.find("cpp20") != std::string::npos);

    auto spec = send_http(port, "GET", "/openapi.json");
    assert(spec.status == 200);
    assert(spec.body.find("3.1.0") != std::string::npos);

    // Validation 422
    auto bad_reg = send_http(port, "POST", "/api/auth/register", R"({"name":"A","email":"bad","password":"12"})");
    assert(bad_reg.status == 422);

    // Register Ada
    auto reg = send_http(port, "POST", "/api/auth/register", R"({"name":"Ada Lovelace","email":"ada@velora.dev","password":"secret123"})");
    assert(reg.status == 201);
    auto ada_token = velora::JsonValue::parse(reg.body).get("token").as_string();
    assert(!ada_token.empty());

    // Create Post
    auto created = send_http(port, "POST", "/api/posts", R"({"title":"C++20 Velora","body":"Zero-dependency POSIX HTTP + SoftDeletes."})", ada_token);
    assert(created.status == 201);
    auto post_id = velora::JsonValue::parse(created.body).get("data").get("id").as_string();

    // Register Bob & check 403 policy enforcement
    auto bob_reg = send_http(port, "POST", "/api/auth/register", R"({"name":"Bob","email":"bob@velora.dev","password":"secret123"})");
    assert(bob_reg.status == 201);
    auto bob_token = velora::JsonValue::parse(bob_reg.body).get("token").as_string();

    auto hijack = send_http(port, "PUT", "/api/posts/" + post_id, R"({"title":"Hijacked"})", bob_token);
    assert(hijack.status == 403);

    // Ada soft-deletes her post
    auto del = send_http(port, "DELETE", "/api/posts/" + post_id, "", ada_token);
    assert(del.status == 204);
    auto after_del = send_http(port, "GET", "/api/posts/" + post_id);
    assert(after_del.status == 404);

    // 4. AI SSE Streaming + Background RAG Queue + MCP JSON-RPC Server
    auto idx = send_http(port, "POST", "/api/ai/rag/index", R"({"id":"doc-cpp","text":"Velora C++20 supports MCP JSON-RPC, SSE token streaming, and RAG embeddings."})");
    assert(idx.status == 200);
    assert(ctx.ai->queue.drain() == 1);
    assert(ctx.ai->vector.count() >= 1);

    auto rag_q = send_http(port, "GET", "/api/ai/rag/query?q=MCP+embeddings");
    assert(rag_q.status == 200);
    assert(rag_q.body.find("doc-cpp#0") != std::string::npos);

    auto sse = send_http(port, "GET", "/api/ai/stream?prompt=Hello+Cpp");
    assert(sse.status == 200);
    assert(sse.headers.find("text/event-stream") != std::string::npos);
    assert(sse.body.find("data: [DONE]") != std::string::npos);

    auto mcp = send_http(port, "POST", "/mcp", R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"rag.search","arguments":{"query":"MCP JSON-RPC"}}})");
    assert(mcp.status == 200);
    assert(mcp.body.find("doc-cpp#0") != std::string::npos);

    app.stop();
    std::cout << "ALL VELORA C++20 TESTS PASSED!\n";
    return 0;
}
