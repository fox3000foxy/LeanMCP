#!/bin/bash
set -euo pipefail
/opt/leanmcp 18766 >/tmp/server.log 2>&1 & pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
sleep .3
kill -0 "$pid"
request() {
 local body="$1" sid="${2:-}" line
 exec 3<>/dev/tcp/127.0.0.1/18766
 printf 'POST /mcp?token=%s HTTP/1.1\r\nHost: localhost\r\nAccept: application/json, text/event-stream\r\nContent-Type: application/json\r\n' "$MCP_TOKEN" >&3
 if [[ -n "$sid" ]]; then printf 'Mcp-Session-Id: %s\r\n' "$sid" >&3; fi
 printf 'Content-Length: %s\r\n\r\n%s' "${#body}" "$body" >&3
 timeout 8 head -c 8192 <&3 || true
 exec 3<&- 3>&-
}
init=$(request '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"docker-test","version":"1"}}}')
sid=$(printf '%s' "$init" | sed -n 's/^Mcp-Session-Id: \([a-f0-9]*\).*/\1/p' | head -1)
[[ -n "$sid" ]]
echo 'INITIALIZE_OK'
call='{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"start_job","arguments":{"command":"true"}}}'
res=$(request "$call" "$sid")
[[ "$res" == *'"backend\":\"portable-fork'* ]] || { echo "PORTABLE_ERROR: $res"; exit 1; }
echo 'PORTABLE_BACKEND_OK'
# Launch a long-running portable job, restart MCP, and stop it through the API.
longcall='{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"start_job","arguments":{"command":"sleep 30","timeout":60}}}'
longres=$(request "$longcall" "$sid")
jobid=$(printf '%s' "$longres" | grep -o 'leanmcp-[a-f0-9]\{32\}' | head -1)
[[ -n "$jobid" ]]
kill "$pid"; wait "$pid" || true
/opt/leanmcp 18766 >/tmp/server2.log 2>&1 & pid=$!
sleep .3
kill -0 "$pid"
init=$(request '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25","capabilities":{},"clientInfo":{"name":"docker-test","version":"1"}}}')
sid=$(printf '%s' "$init" | sed -n 's/^Mcp-Session-Id: \([a-f0-9]*\).*/\1/p' | head -1)
getcall="{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"tools/call\",\"params\":{\"name\":\"get_job\",\"arguments\":{\"id\":\"$jobid\"}}}"
res=$(request "$getcall" "$sid")
[[ "$res" == *'\"state\":\"running\"'* ]] || { echo "BAD_RECOVERY: $res"; exit 1; }
echo 'PORTABLE_RESTART_RECOVERY_OK'
stopcall="{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"tools/call\",\"params\":{\"name\":\"stop_job\",\"arguments\":{\"id\":\"$jobid\"}}}"
res=$(request "$stopcall" "$sid")
[[ "$res" != *'\"isError\":true'* ]] || { echo "BAD_STOP: $res"; exit 1; }
echo 'PORTABLE_STOP_OK'

# Fill a bounded filesystem, then verify the job store refuses writes.
dd if=/dev/zero of=/scratch/full bs=1024 count=1024 status=none 2>/tmp/fillerr || true
if printf x >>/scratch/full 2>/tmp/enospc; then echo 'ENOSPC_NOT_TRIGGERED'; exit 1; fi
res=$(request "$call" "$sid")
[[ "$res" == *'"isError":true'* ]]
[[ "$res" == *'job store'* ]] || { echo "UNEXPECTED_ERROR: $res"; exit 1; }
echo 'FULL_DISK_ERROR_OK'
