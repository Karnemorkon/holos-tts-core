#!/usr/bin/env python3
"""Smoke test for a running HolosTTS server (healthz + synth + clone + delete).

Usage: python3 scripts/smoke_api.py [base_url] [expected_version]
"""
import base64
import io
import json
import math
import os
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import wave

# Voice names are Ukrainian; the Windows CI console defaults to cp1252 and
# would otherwise crash on the first non-ASCII print after a successful synth.
if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")

BASE = (sys.argv[1] if len(sys.argv) > 1 else "http://127.0.0.1:8004").rstrip("/")
EXPECT_VERSION = sys.argv[2] if len(sys.argv) > 2 else None
EXPECTED_VOICES = int(os.environ.get("SMOKE_EXPECTED_VOICES", "17"))
NAME = "Smoke Portable"
MCP_NAME = "MCP Smoke Voice"


def request(path, payload=None, method=None, allow_404=False):
    data = None
    headers = {}
    if payload is not None:
        data = json.dumps(payload).encode()
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(BASE + path, data=data, headers=headers, method=method)
    try:
        with urllib.request.urlopen(req, timeout=180) as resp:
            raw = resp.read()
            ctype = resp.headers.get("Content-Type", "")
            if "json" in ctype:
                return json.loads(raw)
            return raw
    except urllib.error.HTTPError as e:
        body = e.read().decode(errors="replace")
        if allow_404 and e.code == 404:
            return {"status": "not_found"}
        raise SystemExit(f"HTTP {e.code} on {method or 'GET'} {path}: {body}")


def wav_5s():
    buf = io.BytesIO()
    rate = 16000
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        frames = bytearray()
        for i in range(rate * 5):
            frames += struct.pack("<h", int(12000 * math.sin(2 * math.pi * 220 * i / rate)))
        w.writeframes(bytes(frames))
    return buf.getvalue()


def request_raw(path, data, headers=None, method="POST"):
    req = urllib.request.Request(BASE + path, data=data, headers=headers or {},
                                 method=method)
    try:
        with urllib.request.urlopen(req, timeout=180) as resp:
            return resp.status, resp.read()
    except urllib.error.HTTPError as e:
        return e.code, e.read()


def mcp_rpc(method, params=None, id=1):
    msg = {"jsonrpc": "2.0", "method": method}
    if id is not None:
        msg["id"] = id
    if params is not None:
        msg["params"] = params
    status, raw = request_raw("/mcp", json.dumps(msg).encode("utf-8"),
                              {"Content-Type": "application/json",
                               "Accept": "application/json, text/event-stream"})
    assert status == 200, f"MCP {method}: HTTP {status}: {raw[:300]!r}"
    return json.loads(raw)


def mcp_tool(name, arguments=None, id=1):
    params = {"name": name}
    if arguments is not None:
        params["arguments"] = arguments
    j = mcp_rpc("tools/call", params, id=id)
    assert "result" in j, j
    return j["result"]


def mcp_meta(result):
    texts = [c["text"] for c in result.get("content", []) if c.get("type") == "text"]
    assert texts, result
    return json.loads(texts[0])


def mcp_audio(result):
    aud = [c for c in result.get("content", []) if c.get("type") == "audio"]
    assert aud, result
    assert aud[0].get("mimeType") == "audio/wav", aud[0].get("mimeType")
    return base64.b64decode(aud[0]["data"])


READY_TIMEOUT = int(os.environ.get("SMOKE_READY_TIMEOUT", "300"))


def wait_ready(timeout=READY_TIMEOUT):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            return request("/healthz")
        except SystemExit:
            time.sleep(2)
        except Exception:
            time.sleep(2)
    raise SystemExit("server is not ready")


h = wait_ready()
assert h.get("status") == "ok", h
assert h.get("cloning") is True, f"cloning disabled: {h}"
assert h.get("voices") == EXPECTED_VOICES, f"voices {h.get('voices')} != {EXPECTED_VOICES}"
if EXPECT_VERSION:
    assert h.get("version") == EXPECT_VERSION, f"version {h.get('version')} != {EXPECT_VERSION}"
print(f"healthz OK: version={h.get('version')} voices={h.get('voices')}")

# --- MCP Streamable HTTP (POST /mcp, JSON-RPC 2.0) ---
init = mcp_rpc("initialize", {"protocolVersion": "2025-11-25", "capabilities": {},
                              "clientInfo": {"name": "smoke", "version": "1"}}, id=1)
assert init["result"]["protocolVersion"] == "2025-11-25", init
assert init["result"]["serverInfo"]["name"] == "holos-tts-core", init
assert init["result"]["serverInfo"]["version"] == h.get("version"), init
status, body = request_raw("/mcp", json.dumps(
    {"jsonrpc": "2.0", "method": "notifications/initialized"}).encode("utf-8"),
    {"Content-Type": "application/json"})
assert status == 202 and body == b"", (status, body)
discover = mcp_rpc("server/discover", {}, id=20)["result"]
assert discover.get("resultType") == "complete", discover
assert discover.get("ttlMs") == 0 and discover.get("cacheScope") in ("public", "private"), discover
tools_res = mcp_rpc("tools/list", {}, id=2)["result"]
assert tools_res.get("resultType") == "complete", tools_res
assert tools_res.get("ttlMs") == 0 and tools_res.get("cacheScope") in ("public", "private"), tools_res
tools = tools_res["tools"]
tool_names = {t["name"] for t in tools}
assert tool_names == {"synthesize", "synthesize_dialogue", "list_voices",
                      "clone_voice", "delete_voice", "verbalize", "info"}, tool_names
info_r = mcp_tool("info", {}, id=3)
assert not info_r.get("isError") and info_r.get("resultType") == "complete", info_r
info_m = mcp_meta(info_r)
assert info_m["version"] == h.get("version"), info_m
assert info_m["provider"] == h.get("provider"), (info_m["provider"], h.get("provider"))
assert info_m["model_format"] == h.get("model_format", info_m["model_format"]), info_m
voices_r = mcp_tool("list_voices", {}, id=4)
assert not voices_r.get("isError"), voices_r
voices_m = mcp_meta(voices_r)
assert len(voices_m["voices"]) >= EXPECTED_VOICES and voices_m["default"], voices_m
vb_r = mcp_tool("verbalize", {"text": "У 2024 році 5%", "mode": "rule"}, id=5)
assert not vb_r.get("isError"), vb_r
vb_m = mcp_meta(vb_r)
assert "дві тисячі" in vb_m["text"] and vb_m["changed"] is True, vb_m
vb_off = mcp_meta(mcp_tool("verbalize", {"text": "123", "mode": "off"}, id=6))
assert vb_off["text"] == "123" and vb_off["changed"] is False and vb_off["mode"] == "off", vb_off
syn_r = mcp_tool("synthesize", {"text": "Привіт, це тест MCP.", "voice": "",
                                "auto_verbalize": "off"}, id=7)
assert not syn_r.get("isError"), syn_r
syn_m = mcp_meta(syn_r)
syn_wav = mcp_audio(syn_r)
assert syn_wav[:4] == b"RIFF" and syn_wav[8:12] == b"WAVE" and len(syn_wav) > 10000, len(syn_wav)
assert syn_m["format"] == "wav" and syn_m["sample_rate"] == 24000, syn_m
assert syn_m["duration_sec"] > 0.5 and syn_m["timings"]["total_ms"] > 0, syn_m
dia_r = mcp_tool("synthesize_dialogue", {"segments": [
    {"text": "Перша репліка діалогу.", "auto_verbalize": "off"},
    {"text": "Друга репліка діалогу.", "auto_verbalize": "off"},
]}, id=8)
assert not dia_r.get("isError"), dia_r
dia_m = mcp_meta(dia_r)
dia_wav = mcp_audio(dia_r)
assert len(dia_wav) > 10000 and dia_wav[:4] == b"RIFF", len(dia_wav)
assert len(dia_m["segments"]) == 2 and dia_m["segments"][0]["start_offset_ms"] == 0, dia_m
assert abs(dia_m["segments"][1]["start_offset_ms"] -
           dia_m["segments"][0]["duration_sec"] * 1000) < 5, dia_m["segments"]
err_r = mcp_tool("synthesize", {"text": "x"}, id=9)
assert err_r.get("isError") is True, err_r
unknown_r = mcp_rpc("tools/call", {"name": "no_such_tool", "arguments": {}}, id=10)
assert unknown_r.get("error", {}).get("code") == -32602, unknown_r
print(f"MCP OK: tools={len(tools)} synth={syn_m['duration_sec']:.2f}s "
      f"dialogue={dia_m['duration_sec']:.2f}s")

synth = request("/api/synthesize", {"text": "Привіт, це тест портативної збірки."})
assert synth["duration_sec"] > 0.5, synth
assert len(base64.b64decode(synth["audio_base64"])) > 10000
print(f"synth OK: {synth['duration_sec']:.2f}s voice={synth['voice']}")

request("/api/voices/" + urllib.parse.quote(NAME), method="DELETE", allow_404=True)
request("/api/voices/" + urllib.parse.quote(MCP_NAME), method="DELETE", allow_404=True)
saved = request("/api/voices", {
    "name": NAME,
    "audio_base64": base64.b64encode(wav_5s()).decode(),
})
assert saved.get("voice") == NAME or saved.get("name") == NAME, saved
print(f"clone OK: {NAME}")

synth2 = request("/api/synthesize", {"text": "Клонований голос працює.", "voice": NAME})
assert synth2["voice"] == NAME, synth2
assert synth2["duration_sec"] > 0.2
print(f"cloned synth OK: {synth2['duration_sec']:.2f}s")

# MCP: клонований голос видно у list_voices і можна синтезувати; delete_voice.
lv = mcp_meta(mcp_tool("list_voices", {}, id=20))
assert NAME in lv["custom"] and NAME in lv["voices"], lv
cs = mcp_tool("synthesize", {"text": "Клонований голос через MCP.", "voice": NAME,
                             "auto_verbalize": "off"}, id=21)
assert not cs.get("isError"), cs
assert len(mcp_audio(cs)) > 10000, "MCP cloned synth audio"
cd = mcp_tool("delete_voice", {"name": NAME}, id=22)
assert not cd.get("isError") and mcp_meta(cd)["voice"] == NAME, cd
voices_now = request("/api/voices")
assert NAME not in voices_now.get("custom", []), voices_now
print("MCP cloned voice + delete_voice OK")

# MCP clone_voice + REST delete (перевірка обох шляхів).
mc = mcp_tool("clone_voice", {"name": MCP_NAME,
                              "audio_base64": base64.b64encode(wav_5s()).decode()}, id=23)
assert not mc.get("isError"), mc
mc_m = mcp_meta(mc)
assert mc_m["voice"] == MCP_NAME and mc_m["duration_sec"] > 4.5, mc_m
voices_now = request("/api/voices")
assert MCP_NAME in voices_now.get("custom", []), voices_now
request("/api/voices/" + urllib.parse.quote(MCP_NAME), method="DELETE")
voices_now = request("/api/voices")
assert MCP_NAME not in voices_now.get("custom", []), voices_now
print("MCP clone_voice + REST delete OK")

# stdio-проксі holos-mcp (якщо шлях передано у HOLOS_MCP_BIN).
MCP_BIN = os.environ.get("HOLOS_MCP_BIN", "")
if MCP_BIN:
    assert os.path.isfile(MCP_BIN), f"HOLOS_MCP_BIN not found: {MCP_BIN}"
    msgs = [
        {"jsonrpc": "2.0", "id": 1, "method": "initialize",
         "params": {"protocolVersion": "2025-11-25", "capabilities": {},
                    "clientInfo": {"name": "smoke-proxy", "version": "1"}}},
        {"jsonrpc": "2.0", "method": "notifications/initialized"},
        {"jsonrpc": "2.0", "id": 2, "method": "tools/list"},
        {"jsonrpc": "2.0", "id": 3, "method": "tools/call",
         "params": {"name": "info", "arguments": {}}},
        {"jsonrpc": "2.0", "id": 4, "method": "tools/call",
         "params": {"name": "verbalize", "arguments": {"text": "У 2024 році 5%",
                                                       "mode": "rule"}}},
    ]
    stdin_data = "".join(json.dumps(m, ensure_ascii=False) + "\n" for m in msgs).encode("utf-8")
    env = dict(os.environ)
    env.pop("HOLOS_MCP_URL", None)
    p = subprocess.run([MCP_BIN, "--url", BASE + "/mcp"], input=stdin_data,
                       capture_output=True, timeout=180, env=env)
    assert p.returncode == 0, (p.returncode, p.stderr[-1000:])
    lines = [ln for ln in p.stdout.decode("utf-8").splitlines() if ln.strip()]
    assert len(lines) == 4, (len(lines), p.stdout[:500])
    rs = [json.loads(ln) for ln in lines]
    assert rs[0]["id"] == 1 and rs[0]["result"]["protocolVersion"] == "2025-11-25", rs[0]
    assert rs[1]["id"] == 2 and len(rs[1]["result"]["tools"]) == 7, rs[1]
    assert rs[2]["id"] == 3 and not rs[2]["result"]["isError"], rs[2]
    assert rs[3]["id"] == 4 and "дві тисячі" in mcp_meta(rs[3]["result"])["text"], rs[3]
    print(f"MCP stdio proxy OK: {os.path.basename(MCP_BIN)}")
else:
    print("MCP stdio proxy skipped (HOLOS_MCP_BIN not set)")

# Словник наголосів користувача: GET -> POST (додавання) -> DELETE (прибирання).
su = request("/api/stress-user")
assert "words" in su and "count" in su, su
print(f"stress-user GET OK: count={su['count']} path={su.get('path', '')}")
TEST_WORD = "тест+ове"
added = request("/api/stress-user", {"word": TEST_WORD}, method="POST")
assert added.get("status") == "ok", added
assert any(w["raw"] == TEST_WORD for w in added.get("words", [])), added
print(f"stress-user POST OK: count={added['count']}")
request("/api/stress-user/" + urllib.parse.quote(TEST_WORD), method="DELETE")
after = request("/api/stress-user")
assert not any(w["raw"] == TEST_WORD for w in after.get("words", [])), after
print(f"stress-user DELETE OK: count={after['count']}")

print("SMOKE PASSED")
