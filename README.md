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

## Experimental detached jobs (v0.2.0-rc.1)
Set `MCP_ENABLE_SHELL=1` and `MCP_ENABLE_JOBS=1` to expose `start_job`, `get_job`, `list_jobs`, `stop_job`, and `job_logs`. Jobs are **disabled by default**. Prefer the systemd user manager where available; otherwise a guarded portable-fork backend is used only outside systemd service cgroups. Output is capped at 1 MiB per job and job runtime/memory are bounded. Persistent metadata and logs live in `~/.local/state/leanmcp/jobs`.

This is a **prerelease**, not a production-grade job scheduler. The portable backend does not guarantee cleanup of descendants that escape the process group, does not fully eliminate PID reuse races, and cannot survive the container itself stopping. The file-size limit applies to each process, not to an arbitrary number of descendants writing the same file. Avoid untrusted commands. See `docs/detached-jobs.md` for design and tests.
