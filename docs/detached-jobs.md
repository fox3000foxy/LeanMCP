# Detached jobs: portability and safety contract

## Why
`execute_shell` currently uses `posix_spawn(POSIX_SPAWN_SETSID)` and a
pipe, but the child remains in `leanmcp.service`'s systemd cgroup. The
service's MemoryCurrent therefore includes the child and its descendants.
A service restart can terminate them. This is not proof of a server leak.

## Design
Separate short-lived synchronous commands from durable asynchronous jobs.
Expose `start_job`, `get_job`, `list_jobs`, `stop_job` only when the job backend
is available. A successful start must mean that the manager has accepted the
job, not that the job has completed successfully.

Backend selection is by verified capability, not by distro:
- systemd user transient service when an accessible user bus and `systemd-run`
  are present; independent cgroup, explicit limits, log and result persistence
- non-systemd portable supervisor *only after* an independent daemon lifecycle
  is implemented and tested; never silently treat `setsid` as independence
- otherwise explicit `unsupported` result with diagnostics, no silent fallback

Persistent job record: random 128-bit identifier, uid, sanitized argv/cwd,
created/started/completed times, backend, unit or supervisor ID, lifecycle
status, exit code/signal, bounded stdout/stderr paths, limits, and error.
Use exclusive create, atomic rename, owner-only directories, no secret-bearing
command line in logs, and strict path validation.

Lifecycle: queued -> running -> exited/failed/timed_out/cancelled.
All operations idempotent and recoverable after LeanMCP restart.
Never allow arbitrary user-supplied unit names or filesystem traversal.
`stop_job` must terminate the job's process tree, not the MCP server.

Tests required before enabling public tools:
- run/exit 0, nonzero exit, nonexistent executable, invalid cwd
- 1KB/100MB output with truncation, Unicode/invalid UTF-8
- timeout, stop while starting, stop twice, start failure
- child/grandchild termination, concurrent jobs and capacity limits
- restart LeanMCP mid-job and recover status/results
- systemd user service, no systemd, containers, read-only home, missing bus
- CPU/memory limits, disk full, job retention and cleanup
- no token leaks, no zombie processes, no cgroup membership in LeanMCP

Do not enable job tools in a release until these tests pass on supported
architectures. Do not change the running Stella service during development.
