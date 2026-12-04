"""Regression tests using only the Python standard library."""
import http.client
import json
import os
import secrets
import socket
import subprocess
import time

token = secrets.token_urlsafe(48)
with socket.socket() as sock:
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
p = subprocess.Popen(["./build/linux-mcp-native", str(port)],
                     env={**os.environ, "MCP_TOKEN": token, "MCP_ENABLE_SHELL": "1"})
session = None

def request(body=None, method="POST", duplicate=None):
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
    conn.putrequest(method, "/mcp?token=" + token)
    conn.putheader("Accept", "application/json, text/event-stream")
    if duplicate:
        conn.putheader(*duplicate)
    if session:
        conn.putheader("Mcp-Session-Id", session)
        conn.putheader("Mcp-Protocol-Version", "2025-11-25")
    if body is not None:
        conn.putheader("Content-Type", "application/json")
        conn.putheader("Content-Length", str(len(body)))
    conn.endheaders(body)
    r = conn.getresponse()
    status, headers, data = r.status, dict(r.getheaders()), r.read()
    conn.close()
    return status, headers, data

def rpc(method, params, id=1):
    return json.dumps({"jsonrpc":"2.0","id":id,"method":method,"params":params},
                      ensure_ascii=False).encode()

try:
    for _ in range(50):
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=.1):
                break
        except OSError:
            time.sleep(.1)
    status, headers, _ = request(rpc("initialize", {"protocolVersion":"2025-11-25"}))
    assert status == 200
    session = headers["Mcp-Session-Id"]
    assert request(method="GET", duplicate=("Accept","text/event-stream"))[0] == 405
    assert request(rpc("ping", {}), duplicate=("Content-Length","1"))[0] == 400
    for value in ["Île-de-France", "Ã\u008ele-de-France", "éàç", "😀", "a\\b\"c"]:
        import shlex
        status, _, data = request(rpc("tools/call", {"name":"execute_shell",
            "_meta":{"region":value}, "arguments":{"command":"printf %s "+shlex.quote(value)}}))
        assert status == 200, (status,data)
        result = json.loads(data.split(b"data: ",1)[1])["result"]["structuredContent"]
        assert result["stdout"] == value, result
    for body in [b'{"x":"\xff"}', b'{"x":"\xc0\xaf"}', b'{"x":"\xed\xa0\x80"}',
                 b'{"x":"\xf4\x90\x80\x80"}', b'{"x":"\xc3"}',
                 b'{"jsonrpc":"2.0","id":1,"method":"ping",}',
                 b'{"jsonrpc":"2.0","id":1,"method":"ping"} garbage']:
        assert request(body)[0] == 400, body
    print("HTTP and Unicode regression tests passed")
finally:
    p.terminate()
    p.wait(timeout=10)
