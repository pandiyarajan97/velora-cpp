# Velora C++20 Framework

**An enterprise-grade, Laravel-inspired C++20 web framework with zero external dependencies.**

---

## Feature Parity Matrix

| Domain | Header | Key Capabilities |
| :--- | :--- | :--- |
| **Core & IoC** | `include/velora/core.hpp` | `Container` (`bind`, `singleton`, `scoped` thread-local, circular detection), `EnvLoader`, `Str` |
| **JSON Engine** | `include/velora/json.hpp` | Zero-dependency recursive-descent JSON parser and serializer |
| **Database & ORM** | `include/velora/database.hpp` | Thread-safe `DatabaseManager`, `QueryBuilder`, `Model` (`SoftDeletes`, `Timestamps`, `paginate`, `sanitize`) |
| **Security & Auth** | `include/velora/security.hpp` | Pure C++20 `SHA-256`, `HMAC-SHA256`, `PBKDF2`, `HS256 JWT`, Sanctum PAT `AuthManager`, `Gate` policies |
| **HTTP & OpenAPI** | `include/velora/http.hpp` | Multi-threaded POSIX TCP `VeloraApp` HTTP server, `Router`, OpenAPI 3.1 (`/openapi.json`, `/docs`) |
| **AI-Native & MCP** | `include/velora/ai.hpp` | `GET /api/ai/stream` SSE token streaming, `POST /mcp` JSON-RPC 2.0 server, `QueueManager` + `VectorStore` RAG |

---

## Quick Start

```bash
cd velora-cpp
cp .env.example .env

# Compile & run tests
make test

# Inspect routes & MCP tools
./craft route:list
./craft mcp:tools

# Start the HTTP server (OpenAPI UI at http://127.0.0.1:8080/docs)
./craft serve --port=8080
```

## Documentation

- [Developer Guide](docs/developer-guide.md)
