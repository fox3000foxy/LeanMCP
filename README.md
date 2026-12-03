# LeanMCP

Experimental lightweight native Linux diagnostics MCP server in C++20.

## Build (Debian 13)
```sh
sudo apt install g++ cmake pkg-config libjson-c-dev libssl-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## Run
Run as an unprivileged user, from the directory containing tools.json.
```sh
export MCP_TOKEN="$(openssl rand -hex 32)"
export MCP_ENABLE_SHELL=0
./build/linux-mcp-native 8765
```
Release archives name the executable leanmcp. Install libjson-c5 and libssl3t64 on Debian 13.
The server listens only on 127.0.0.1. Endpoint: /mcp?token=YOUR_TOKEN.
Keep the token private; query strings may be logged by proxies.

## Tools
list_commands, execute_command, inspect_tmp, cleanup_tmp, and optional execute_shell.
Shell access grants the caller the full privileges of the service account; it is not a sandbox.
Use a trusted private transport and never expose an unauthenticated endpoint.

## Status
Experimental prerelease. Tested with the official Python MCP client and ChatGPT.
Standalone SSE GET returns 405; cancellation, HTTP hardening and destructive cleanup testing are incomplete.
Linux/glibc-specific; release builds target Debian 13. Other distributions are not guaranteed compatible.
