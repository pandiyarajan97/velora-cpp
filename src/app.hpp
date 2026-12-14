#pragma once

#include <memory>
#include <string>

#include "velora/ai.hpp"
#include "velora/core.hpp"
#include "velora/database.hpp"
#include "velora/http.hpp"
#include "velora/security.hpp"

namespace velora_app {

struct RuntimeContext {
    std::unique_ptr<velora::VeloraApp> app;
    std::unique_ptr<velora::AiManager> ai;
    std::unique_ptr<velora::McpServer> mcp;
};

inline RuntimeContext create_application(const std::string& env_path = ".env") {
    velora::EnvLoader::load(env_path);
    auto key = velora::EnvLoader::get("APP_KEY", "velora-cpp20-default-32-byte-secret");

    RuntimeContext ctx;
    ctx.app = std::make_unique<velora::VeloraApp>(key);
    ctx.ai = std::make_unique<velora::AiManager>();
    ctx.mcp = std::make_unique<velora::McpServer>(ctx.ai->vector, *ctx.app);

    auto& app = *ctx.app;
    auto& ai = *ctx.ai;
    auto& mcp = *ctx.mcp;

    // Policies
    auto owner_or_admin = [](const velora::Row& user, const velora::Row& post) {
        if (user.count("role") && user.at("role").as_string() == "admin") return true;
        return user.count("id") && post.count("user_id") && user.at("id").as_string() == post.at("user_id").as_string();
    };
    app.gate.policy("post", "update", owner_or_admin);
    app.gate.policy("post", "delete", owner_or_admin);

    // Web & Health
    app.route("GET", "/", "home", false, [](velora::Request&) {
        return velora::Response::html(200,
            "<!doctype html><html><body style=\"font-family:system-ui;max-width:760px;margin:48px auto\">"
            "<h1>Velora C++20 Enterprise Framework</h1>"
            "<p>Zero-dependency C++20 POSIX HTTP server with IoC Container, SoftDelete Models, Sanctum/JWT Auth, OpenAPI 3.1, SSE Streaming, MCP &amp; RAG Queue.</p>"
            "<p><a href=\"/docs\">OpenAPI Docs (/docs)</a> &middot; <a href=\"/health\">Health</a></p></body></html>");
    });

    app.route("GET", "/health", "health", false, [](velora::Request&) {
        return velora::Response::json(200, velora::JsonObject{
            {"status", "ok"}, {"runtime", "cpp20"}, {"timestamp", velora::utc_now_iso()}
        });
    });

    // MCP + AI SSE + Background RAG
    app.route("POST", "/mcp", "mcp.rpc", false, [&mcp](velora::Request& req) {
        return velora::Response::json(200, mcp.handle_rpc(req.json_body()));
    });

    app.route("GET", "/api/ai/stream", "api.ai.stream", false, [&ai](velora::Request& req) {
        auto prompt = req.query_param("prompt", "Hello Velora C++");
        return ai.sse_response(prompt, ai.vector.search(prompt, 3));
    });

    app.route("POST", "/api/ai/rag/index", "api.ai.rag.index", false, [&ai](velora::Request& req) {
        auto body = req.json_body();
        auto id = body.get("id").as_string();
        auto text = body.get("text").as_string();
        if (id.empty() || text.size() < 5) {
            return velora::Response::json(422, velora::JsonObject{{"message", "The given data was invalid."}});
        }
        ai.dispatch_index(id, text);
        return velora::Response::json(200, velora::JsonObject{{"queued", true}, {"id", id}});
    });

    app.route("GET", "/api/ai/rag/query", "api.ai.rag.query", false, [&ai](velora::Request& req) {
        auto q = req.query_param("q", "");
        return velora::Response::json(200, velora::JsonObject{{"query", q}, {"results", ai.vector.search(q, 3)}});
    });

    // Auth Routes
    app.route("POST", "/api/auth/register", "api.auth.register", false, [&app](velora::Request& req) {
        auto body = req.json_body();
        auto name = body.get("name").as_string();
        auto email = body.get("email").as_string();
        auto password = body.get("password").as_string();

        velora::JsonObject errors;
        if (name.size() < 2) errors["name"] = velora::JsonArray{"The name must be at least 2 characters."};
        if (email.find('@') == std::string::npos) errors["email"] = velora::JsonArray{"The email must be a valid email address."};
        if (password.size() < 6) errors["password"] = velora::JsonArray{"The password must be at least 6 characters."};
        if (!errors.empty()) {
            return velora::Response::json(422, velora::JsonObject{{"message", "The given data was invalid."}, {"errors", std::move(errors)}});
        }

        velora::Model users(app.db, "users", {"password"}, false);
        if (users.query().where("email", velora::JsonValue(email)).first().has_value()) {
            return velora::Response::json(422, velora::JsonObject{
                {"message", "The given data was invalid."},
                {"errors", velora::JsonObject{{"email", velora::JsonArray{"The email has already been taken."}}}}
            });
        }

        auto user = users.create(velora::Row{
            {"name", name},
            {"email", email},
            {"password", velora::HashManager::make(password)},
            {"role", "member"}
        });
        auto token = app.auth.issue_token(user, "api-token");
        return velora::Response::json(201, velora::JsonObject{{"user", users.sanitize(user)}, {"token", token}});
    });

    app.route("POST", "/api/auth/login", "api.auth.login", false, [&app](velora::Request& req) {
        auto body = req.json_body();
        auto user = app.auth.attempt(body.get("email").as_string(), body.get("password").as_string());
        if (!user.has_value()) {
            return velora::Response::json(401, velora::JsonObject{{"message", "Invalid credentials."}});
        }
        velora::Model users(app.db, "users", {"password"}, false);
        return velora::Response::json(200, velora::JsonObject{
            {"user", users.sanitize(*user)},
            {"token", app.auth.issue_token(*user, "api-token")}
        });
    });

    // Posts CRUD (SoftDeletes + Gate Policies)
    app.route("GET", "/api/posts", "posts.index", false, [&app](velora::Request&) {
        velora::Model posts(app.db, "posts", {}, true);
        return velora::Response::json(200, posts.query().where("published", true).latest("id").paginate(10, 1));
    });

    app.route("GET", "/api/posts/{post}", "posts.show", false, [&app](velora::Request& req) {
        velora::Model posts(app.db, "posts", {}, true);
        long long id = 0;
        try { id = std::stoll(req.params["post"]); } catch (...) {}
        auto p = posts.find(id);
        if (!p.has_value()) return velora::Response::json(404, velora::JsonObject{{"message", "Resource not found."}});
        return velora::Response::json(200, velora::JsonObject{{"data", *p}});
    });

    app.route("POST", "/api/posts", "posts.store", true, [&app](velora::Request& req) {
        auto body = req.json_body();
        auto title = body.get("title").as_string();
        auto content = body.get("body").as_string();
        if (title.size() < 3 || content.size() < 10) {
            return velora::Response::json(422, velora::JsonObject{{"message", "The given data was invalid."}});
        }
        velora::Model posts(app.db, "posts", {}, true);
        auto post = posts.create(velora::Row{
            {"user_id", req.user->at("id")},
            {"title", title},
            {"slug", velora::Str::slug(title) + "-" + velora::Str::random(5)},
            {"body", content},
            {"published", true}
        });
        return velora::Response::json(201, velora::JsonObject{{"data", post}});
    });

    app.route("PUT", "/api/posts/{post}", "posts.update", true, [&app](velora::Request& req) {
        velora::Model posts(app.db, "posts", {}, true);
        long long id = 0;
        try { id = std::stoll(req.params["post"]); } catch (...) {}
        auto p = posts.find(id);
        if (!p.has_value()) return velora::Response::json(404, velora::JsonObject{{"message", "Resource not found."}});
        if (!app.gate.allows(*req.user, "update", "post", *p)) {
            return velora::Response::json(403, velora::JsonObject{{"message", "This action is unauthorized."}});
        }
        auto body = req.json_body();
        velora::Row updates;
        if (!body.get("title").is_null()) updates["title"] = body.get("title").as_string();
        if (!body.get("body").is_null()) updates["body"] = body.get("body").as_string();
        auto updated = posts.update_by_id(id, std::move(updates));
        return velora::Response::json(200, velora::JsonObject{{"data", *updated}});
    });

    app.route("DELETE", "/api/posts/{post}", "posts.destroy", true, [&app](velora::Request& req) {
        velora::Model posts(app.db, "posts", {}, true);
        long long id = 0;
        try { id = std::stoll(req.params["post"]); } catch (...) {}
        auto p = posts.find(id);
        if (!p.has_value()) return velora::Response::json(404, velora::JsonObject{{"message", "Resource not found."}});
        if (!app.gate.allows(*req.user, "delete", "post", *p)) {
            return velora::Response::json(403, velora::JsonObject{{"message", "This action is unauthorized."}});
        }
        posts.soft_or_hard_delete(id);
        return velora::Response::no_content();
    });

    return ctx;
}

} // namespace velora_app
