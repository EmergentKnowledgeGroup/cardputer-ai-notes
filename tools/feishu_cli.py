#!/usr/bin/env python3
"""飞书 CLI —— 用本项目自建应用凭证，直连飞书知识库文档。
凭证从 include/config.h 读取（本文件不存任何密钥）。

用法：
  feishu token          取 tenant_access_token（验证应用凭证）
  feishu doc            显示文档标题 / 修订号
  feishu list [N]       列出最近 N 条记录（默认 15）
  feishu add "文本"      追加一条记录到文档顶部
  feishu watch [N]      每 4s 刷新最近 N 条，实时盯设备同步
"""
import json, os, re, sys, time, urllib.request, urllib.error

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CFG = os.path.join(ROOT, "include", "config.h")
API = "https://open.feishu.cn/open-apis"


def cfg(name):
    try:
        txt = open(CFG, encoding="utf-8").read()
    except FileNotFoundError:
        sys.exit(f"找不到 {CFG}（先 cp include/config.example.h include/config.h）")
    m = re.search(r'#define\s+%s\s+"([^"]*)"' % re.escape(name), txt)
    if not m:
        sys.exit(f"config.h 缺少 {name}")
    return m.group(1)


def _req(url, method="GET", data=None, headers=None):
    h = {"Content-Type": "application/json", **(headers or {})}
    body = json.dumps(data).encode() if data is not None else None
    req = urllib.request.Request(url, data=body, headers=h, method=method)
    try:
        with urllib.request.urlopen(req, timeout=15) as r:
            return json.load(r)
    except urllib.error.HTTPError as e:
        return json.loads(e.read().decode() or "{}")


def token():
    d = _req(f"{API}/auth/v3/tenant_access_token/internal", "POST",
             {"app_id": cfg("FEISHU_APP_ID"), "app_secret": cfg("FEISHU_APP_SECRET")})
    if d.get("code") != 0:
        sys.exit(f"取 token 失败: {d}")
    return d["tenant_access_token"]


def block_text(b):
    t = ""
    for v in b.values():
        if isinstance(v, dict) and "elements" in v:
            for el in v["elements"]:
                t += el.get("text_run", {}).get("content", "")
    return t


def fetch(n):
    tok, doc = token(), cfg("FEISHU_DOC_ID")
    d = _req(f"{API}/docx/v1/documents/{doc}/blocks?page_size={max(n + 3, 10)}",
             headers={"Authorization": f"Bearer {tok}"})
    if d.get("code") != 0:
        sys.exit(f"读取失败: {d}")
    return [block_text(b).strip() for b in d["data"]["items"] if block_text(b).strip()][:n]


def cmd_token():
    print(token())


def cmd_doc():
    tok, doc = token(), cfg("FEISHU_DOC_ID")
    d = _req(f"{API}/docx/v1/documents/{doc}", headers={"Authorization": f"Bearer {tok}"})
    if d.get("code") != 0:
        sys.exit(f"读取失败: {d}")
    doc = d["data"]["document"]
    print(f"标题: {doc.get('title')}\n文档ID: {doc.get('document_id')}\n修订号: {doc.get('revision_id')}")


def cmd_list(n=15):
    for i, t in enumerate(fetch(int(n)), 1):
        print(f"{i:2}. {t}")


def cmd_add(text):
    tok, doc = token(), cfg("FEISHU_DOC_ID")
    body = {"index": 0, "children": [{"block_type": 2,
            "text": {"elements": [{"text_run": {"content": text}}]}}]}
    d = _req(f"{API}/docx/v1/documents/{doc}/blocks/{doc}/children", "POST", body,
             {"Authorization": f"Bearer {tok}"})
    if d.get("code") != 0:
        sys.exit(f"写入失败: {d}")
    print("已写入 ✓")


def cmd_watch(n=8):
    n = int(n)
    last = None
    print("盯同步中（Ctrl-C 退出）…")
    while True:
        cur = fetch(n)
        if cur != last:
            os.system("clear")
            print(f"最近 {n} 条（每 4s 刷新）:\n")
            for i, t in enumerate(cur, 1):
                print(f"{i:2}. {t}")
            last = cur
        time.sleep(4)


CMDS = {"token": cmd_token, "doc": cmd_doc, "list": cmd_list, "add": cmd_add, "watch": cmd_watch}

if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] not in CMDS:
        print(__doc__)
        sys.exit(0)
    try:
        CMDS[sys.argv[1]](*sys.argv[2:])
    except KeyboardInterrupt:
        pass
