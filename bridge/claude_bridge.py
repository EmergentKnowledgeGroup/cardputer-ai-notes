#!/usr/bin/env python3
"""
Cardputer ←→ Claude 桥接服务（"代理"）
在 Mac 上监听局域网，把 OpenAI 格式的 /v1/chat/completions 请求
转给本机已登录的 claude CLI（用你现有的 Claude Code 订阅，无需 API key）。

启动：  python3 claude_bridge.py
环境变量可调：BRIDGE_PORT(默认8088) BRIDGE_MODEL(默认haiku)
"""
import json, os, subprocess, sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

CLAUDE     = os.path.expanduser("~/.local/bin/claude")
WORKDIR    = "/tmp/cardputer-bridge"          # 干净空目录：避开项目级 CLAUDE.md
PORT       = int(os.environ.get("BRIDGE_PORT", "8088"))
MODEL      = os.environ.get("BRIDGE_MODEL", "haiku")
PERSONA    = ("你是运行在2寸小屏掌机上的简洁助手。直接输出要说的话，不要加任何前缀，"
             "不要使用任何工具。回答务必简短，控制在60字以内，用用户使用的语言回答。")
DISALLOWED = "Bash Edit Write Read Glob Grep WebSearch WebFetch Task NotebookEdit TodoWrite"

os.makedirs(WORKDIR, exist_ok=True)


def build_prompt(messages):
    """把 OpenAI messages 拼成一段可读对话；system 由 PERSONA 接管，这里忽略。"""
    lines = []
    for m in messages:
        role = m.get("role")
        c = m.get("content", "")
        if isinstance(c, list):  # 兼容 OpenAI 的分段 content
            c = "".join(p.get("text", "") for p in c if isinstance(p, dict))
        if role == "user":
            lines.append("User: " + c)
        elif role == "assistant":
            lines.append("Assistant: " + c)
    return "\n".join(lines) if lines else "User: (empty)"


def call_claude(prompt):
    cmd = [CLAUDE, "-p", prompt,
           "--output-format", "json",
           "--system-prompt", PERSONA,
           "--no-session-persistence",
           "--model", MODEL,
           "--mcp-config", '{"mcpServers":{}}', "--strict-mcp-config",
           "--disallowedTools", DISALLOWED]
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, cwd=WORKDIR, timeout=90)
    except subprocess.TimeoutExpired:
        return "[桥接超时] claude 90s 未返回"
    if p.returncode != 0:
        return "[桥接错误] " + (p.stderr.strip()[:200] or ("claude rc=%d" % p.returncode))
    try:
        data = json.loads(p.stdout)
    except Exception:
        return "[桥接错误] 无法解析 claude 输出: " + p.stdout[:160]
    if data.get("is_error"):
        return "[claude错误] " + str(data.get("result"))[:200]
    return data.get("result", "") or "(空回复)"


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *a):
        sys.stderr.write("[bridge] " + (fmt % a) + "\n")

    def _send(self, code, obj):
        b = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        self._send(200, {"status": "ok", "model": MODEL, "service": "cardputer-claude-bridge"})

    def do_POST(self):
        try:
            n = int(self.headers.get("Content-Length", 0))
            body = json.loads(self.rfile.read(n) or b"{}")
            prompt = build_prompt(body.get("messages", []))
            print("[bridge] -> " + prompt[-100:].replace("\n", " | "), flush=True)
            reply = call_claude(prompt)
            print("[bridge] <- " + reply[:100].replace("\n", " "), flush=True)
            self._send(200, {
                "id": "chatcmpl-bridge", "object": "chat.completion", "model": MODEL,
                "choices": [{"index": 0, "finish_reason": "stop",
                             "message": {"role": "assistant", "content": reply}}],
                "usage": {},
            })
        except Exception as e:
            self._send(500, {"error": {"message": str(e)}})


if __name__ == "__main__":
    print(f"[bridge] listening on 0.0.0.0:{PORT}  model={MODEL}", flush=True)
    print(f"[bridge] claude = {CLAUDE}", flush=True)
    ThreadingHTTPServer(("0.0.0.0", PORT), Handler).serve_forever()
