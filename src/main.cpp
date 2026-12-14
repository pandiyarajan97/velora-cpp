#include <chrono>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>

#include "app.hpp"

int main(int argc, char* argv[]) {
    std::string cmd = argc > 1 ? argv[1] : "list";
    auto ctx = velora_app::create_application(".env");

    if (cmd == "list") {
        std::cout << "Velora C++20 Craft CLI\n"
                  << "  list         Show available commands\n"
                  << "  route:list   List all registered routes\n"
                  << "  mcp:tools    List built-in MCP server tools\n"
                  << "  serve        Start POSIX HTTP server (--port=8080)\n";
        return 0;
    }

    if (cmd == "route:list") {
        for (const auto& r : ctx.app->routes()) {
            std::cout << std::left << std::setw(8) << r.method
                      << std::setw(24) << r.uri
                      << r.name << "\n";
        }
        return 0;
    }

    if (cmd == "mcp:tools") {
        std::cout << ctx.mcp->list_tools().size() << " MCP tool(s) registered:\n"
                  << velora::JsonValue(ctx.mcp->list_tools()).dump() << "\n";
        return 0;
    }

    if (cmd == "serve") {
        int port = 8080;
        for (int i = 2; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg.rfind("--port=", 0) == 0) {
                port = std::stoi(arg.substr(7));
            }
        }
        int bound = ctx.app->start(port);
        std::cout << "Velora C++20 listening on http://127.0.0.1:" << bound << " (Docs: /docs)\n";
        while (true) {
            std::this_thread::sleep_for(std::chrono::seconds(60));
        }
    }

    std::cerr << "Unknown command: " << cmd << "\n";
    return 1;
}
