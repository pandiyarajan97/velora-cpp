#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <map>
#include <mutex>
#include <queue>
#include <sstream>
#include <string>
#include <vector>

#include "http.hpp"
#include "json.hpp"

namespace velora {

inline std::vector<double> embed_text(const std::string& text, std::size_t dims = 64) {
    std::vector<double> vec(dims, 0.0);
    std::string cleaned;
    cleaned.reserve(text.size());
    for (unsigned char ch : text) {
        if (std::isalnum(ch)) cleaned.push_back(static_cast<char>(std::tolower(ch)));
        else cleaned.push_back(' ');
    }
    std::istringstream ss(cleaned);
    std::string tok;
    while (ss >> tok) {
        uint32_t h = 2166136261u;
        for (unsigned char ch : tok) { h ^= ch; h *= 16777619u; }
        vec[h % dims] += 1.0;
        if (tok.size() >= 3) {
            for (std::size_t i = 0; i <= tok.size() - 3; ++i) {
                uint32_t th = 5381u;
                for (std::size_t j = i; j < i + 3; ++j) th = ((th << 5) + th) + static_cast<unsigned char>(tok[j]);
                vec[th % dims] += 0.5;
            }
        }
    }
    double norm = 0.0;
    for (double v : vec) norm += v * v;
    norm = std::sqrt(norm);
    if (norm > 0.0) for (double& v : vec) v /= norm;
    return vec;
}

inline double cosine_similarity(const std::vector<double>& a, const std::vector<double>& b) {
    double dot = 0.0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) dot += a[i] * b[i];
    return dot;
}

inline std::vector<std::string> chunk_text(const std::string& text, std::size_t max_chars = 400) {
    std::vector<std::string> out;
    std::istringstream ss(text);
    std::string w, curr;
    while (ss >> w) {
        if (!curr.empty() && curr.size() + w.size() + 1 > max_chars) {
            out.push_back(curr);
            curr = w;
        } else {
            curr = curr.empty() ? w : (curr + " " + w);
        }
    }
    if (!curr.empty()) out.push_back(curr);
    return out;
}

class VectorStore {
public:
    struct Doc {
        std::string id;
        std::string text;
        std::vector<double> embedding;
    };

    void upsert(const std::string& id, const std::string& text) {
        std::lock_guard lock(mu_);
        docs_[id] = Doc{id, text, embed_text(text)};
    }

    JsonArray search(const std::string& query, int top_k = 5) const {
        auto q_vec = embed_text(query);
        struct Hit { std::string id; std::string text; double score; };
        std::vector<Hit> hits;
        {
            std::lock_guard lock(mu_);
            for (const auto& [_, d] : docs_) {
                double sc = std::round(cosine_similarity(q_vec, d.embedding) * 1e6) / 1e6;
                hits.push_back(Hit{d.id, d.text, sc});
            }
        }
        std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.score > b.score; });
        if (top_k > 0 && hits.size() > static_cast<std::size_t>(top_k)) {
            hits.resize(static_cast<std::size_t>(top_k));
        }
        JsonArray out;
        for (const auto& h : hits) {
            out.emplace_back(JsonObject{{"id", h.id}, {"text", h.text}, {"score", h.score}});
        }
        return out;
    }

    int count() const {
        std::lock_guard lock(mu_);
        return static_cast<int>(docs_.size());
    }

private:
    mutable std::mutex mu_;
    std::map<std::string, Doc> docs_;
};

class QueueManager {
public:
    void push(std::function<void()> job) {
        std::lock_guard lock(mu_);
        pending_.push(std::move(job));
    }

    int drain() {
        int cnt = 0;
        while (true) {
            std::function<void()> job;
            {
                std::lock_guard lock(mu_);
                if (pending_.empty()) break;
                job = std::move(pending_.front());
                pending_.pop();
            }
            job();
            ++cnt;
        }
        return cnt;
    }

private:
    std::mutex mu_;
    std::queue<std::function<void()>> pending_;
};

class AiManager {
public:
    QueueManager queue;
    VectorStore vector;

    void dispatch_index(const std::string& id, const std::string& text) {
        queue.push([this, id, text]() {
            auto chunks = chunk_text(text);
            for (std::size_t i = 0; i < chunks.size(); ++i) {
                vector.upsert(id + "#" + std::to_string(i), chunks[i]);
            }
        });
    }

    Response sse_response(const std::string& prompt, const JsonArray& ctx) const {
        std::string text = ctx.empty()
            ? ("Velora C++20 AI response for: " + prompt)
            : ("Based on " + std::to_string(ctx.size()) + " context snippet(s): " + prompt);
        std::ostringstream sse;
        std::istringstream words(text);
        std::string w;
        int idx = 0;
        while (words >> w) {
            sse << "data: " << JsonValue(JsonObject{{"token", w + " "}, {"index", idx++}}).dump() << "\n\n";
        }
        sse << "data: [DONE]\n\n";
        return Response{200, "text/event-stream; charset=utf-8", {{"Cache-Control", "no-cache"}}, sse.str()};
    }
};

class McpServer {
public:
    struct Tool {
        std::string name;
        std::string description;
        std::function<JsonValue(const JsonValue&)> handler;
    };

    McpServer(VectorStore& vector, VeloraApp& app) {
        tool("rag.search", "Semantic similarity search over indexed Velora VectorStore documents.", [&vector](const JsonValue& args) {
            auto q = args.get("query").as_string();
            int k = static_cast<int>(args.get("topK").as_int(5));
            return JsonValue(vector.search(q, k));
        });
        tool("routes.list", "List all HTTP routes registered in Velora C++20.", [&app](const JsonValue&) {
            JsonArray list;
            for (const auto& r : app.routes()) {
                list.emplace_back(JsonObject{{"method", r.method}, {"uri", r.uri}, {"name", r.name}});
            }
            return JsonValue(std::move(list));
        });
    }

    void tool(const std::string& name, const std::string& description, std::function<JsonValue(const JsonValue&)> fn) {
        tools_[name] = Tool{name, description, std::move(fn)};
    }

    JsonArray list_tools() const {
        JsonArray out;
        for (const auto& [_, t] : tools_) {
            out.emplace_back(JsonObject{{"name", t.name}, {"description", t.description}});
        }
        return out;
    }

    JsonValue handle_rpc(const JsonValue& payload) const {
        auto id = payload.get("id");
        auto method = payload.get("method").as_string();
        const auto& params = payload.get("params");

        if (method == "initialize") {
            return JsonValue(JsonObject{
                {"jsonrpc", "2.0"}, {"id", id},
                {"result", JsonObject{
                    {"protocolVersion", "2024-11-05"},
                    {"capabilities", JsonObject{{"tools", JsonObject{}}}},
                    {"serverInfo", JsonObject{{"name", "velora-cpp-mcp"}, {"version", "1.0.0"}}}
                }}
            });
        }
        if (method == "tools/list") {
            return JsonValue(JsonObject{
                {"jsonrpc", "2.0"}, {"id", id},
                {"result", JsonObject{{"tools", list_tools()}}}
            });
        }
        if (method == "tools/call") {
            auto name = params.get("name").as_string();
            auto it = tools_.find(name);
            if (it == tools_.end()) {
                return JsonValue(JsonObject{
                    {"jsonrpc", "2.0"}, {"id", id},
                    {"error", JsonObject{{"code", -32601}, {"message", "Unknown tool: " + name}}}
                });
            }
            auto result = it->second.handler(params.get("arguments"));
            return JsonValue(JsonObject{
                {"jsonrpc", "2.0"}, {"id", id},
                {"result", JsonObject{{"content", JsonArray{JsonValue(JsonObject{{"type", "text"}, {"text", result.dump()}})}}}}
            });
        }
        return JsonValue(JsonObject{
            {"jsonrpc", "2.0"}, {"id", id},
            {"error", JsonObject{{"code", -32601}, {"message", "Method not found: " + method}}}
        });
    }

private:
    std::map<std::string, Tool> tools_;
};

} // namespace velora
