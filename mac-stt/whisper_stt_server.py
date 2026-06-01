#!/usr/bin/env python3
"""
Cardputer 语音识别服务（开源 Whisper，跑在 Mac）
设备把原始 PCM(16kHz/16bit/单声道) 发到本服务 → whisper.cpp 转中文文字 → 返回 {"text": "..."}

启动：python3 whisper_stt_server.py
环境变量：STT_PORT(默认8090) WHISPER_BIN(默认whisper-cli) WHISPER_MODEL STT_LANG(默认zh)
"""
import json, os, subprocess, sys, tempfile, wave
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

WHISPER = os.environ.get("WHISPER_BIN", "whisper-cli")
MODEL   = os.environ.get("WHISPER_MODEL", os.path.expanduser("~/whisper-models/ggml-small.bin"))
PORT    = int(os.environ.get("STT_PORT", "8090"))
LANG    = os.environ.get("STT_LANG", "zh")


def transcribe(pcm: bytes) -> str:
    import array, math, shutil, wave as _wave
    try:  # 存原始音频供排查
        with _wave.open('/tmp/cardputer_raw.wav', 'wb') as ww:
            ww.setnchannels(1); ww.setsampwidth(2); ww.setframerate(16000); ww.writeframes(pcm)
    except Exception:
        pass
    a = array.array('h')
    try:
        a.frombytes(pcm)
    except Exception:
        pass
    if len(a) > 3200:      # 去掉开头 0.2s 麦克风启动爆音
        a = a[3200:]
    n0 = len(a)
    if n0 == 0:
        return ""
    # 去孤立尖峰(点击/爆音)：钳到 99 百分位，避免单个尖峰卡住增益与裁剪
    absv = sorted(abs(x) for x in a)
    cap = max(absv[int(n0 * 0.99)], 800)
    for i in range(n0):
        if a[i] > cap: a[i] = cap
        elif a[i] < -cap: a[i] = -cap
    # 裁掉前后静音：按 100ms 窗口找有声区，只保留人声段
    win = 1600
    we = []
    for i in range(0, n0, win):
        w = a[i:i + win]
        we.append(math.sqrt(sum(x * x for x in w) / len(w)) if len(w) else 0.0)
    mx = max(we) if we else 0.0
    thr = max(300.0, mx * 0.2)
    idx = [i for i, e in enumerate(we) if e > thr]
    if idx:
        s = max(0, idx[0] - 2) * win
        e = min(len(we), idx[-1] + 3) * win
        a = a[s:e]
    n = len(a)
    if n == 0:
        return ""
    rms = math.sqrt(sum(x * x for x in a) / n)
    peak = max((abs(x) for x in a), default=1)
    # 归一化增益：目标 rms~6000，限峰值不爆、最多 30 倍
    g = 1.0
    if rms > 1:
        g = max(1.0, min(6000.0 / rms, 30000.0 / max(peak, 1), 30.0))
    if g > 1.05:
        for i in range(n):
            v = int(a[i] * g)
            a[i] = 32767 if v > 32767 else (-32768 if v < -32768 else v)
    pcm2 = a.tobytes()
    print(f"[stt] n0={n0} kept={n} peak={peak} rms={int(rms)} gain={g:.1f}", flush=True)
    with tempfile.TemporaryDirectory() as td:
        wav = os.path.join(td, "a.wav")
        with wave.open(wav, "wb") as w:
            w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
            w.writeframes(pcm2)
        try:
            shutil.copy(wav, "/tmp/cardputer_last.wav")  # 存一份供排查
        except Exception:
            pass
        cmd = [WHISPER, "-m", MODEL, "-f", wav, "-l", LANG, "-nt", "-np"]
        try:
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=90)
        except Exception as e:
            print("[stt] whisper error:", e, flush=True)
            return ""
        return (r.stdout or "").replace("\n", " ").strip()


class H(BaseHTTPRequestHandler):
    def log_message(self, f, *a):
        sys.stderr.write("[stt] " + (f % a) + "\n")

    def _send(self, obj):
        b = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        self._send({"status": "ok", "model": os.path.basename(MODEL)})

    def do_POST(self):
        n = int(self.headers.get("Content-Length", 0))
        pcm = self.rfile.read(n)
        print(f"[stt] recv {len(pcm)} bytes", flush=True)
        text = transcribe(pcm)
        print(f"[stt] -> {text!r}", flush=True)
        self._send({"text": text})


if __name__ == "__main__":
    print(f"[stt] whisper server on 0.0.0.0:{PORT}  model={MODEL}", flush=True)
    if not os.path.exists(MODEL):
        print(f"[stt] WARNING: model not found at {MODEL}", flush=True)
    ThreadingHTTPServer(("0.0.0.0", PORT), H).serve_forever()
