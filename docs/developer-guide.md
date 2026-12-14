# Velora C++20 — Developer Guide

## Overview
Velora C++20 compiles cleanly with `clang++ -std=c++20` (or `g++ -std=c++20`) and zero third-party dependencies.

## Build & Run
```bash
cd velora-cpp
make
make test
./craft route:list
./craft mcp:tools
./craft serve --port=8080
```

## Endpoints
- `GET /` — HTML welcome page
- `GET /health` — Health JSON
- `GET /openapi.json` & `GET /docs` — OpenAPI 3.1 spec & UI
- `POST /api/auth/register` & `POST /api/auth/login`
- `GET / POST / PUT / DELETE /api/posts` (with `SoftDeletes` & `Gate` policies)
- `GET /api/ai/stream` — SSE LLM token stream
- `POST /api/ai/rag/index` & `GET /api/ai/rag/query` — Background RAG embedding queue & cosine search
- `POST /mcp` — MCP JSON-RPC 2.0 (`initialize`, `tools/list`, `tools/call`)
