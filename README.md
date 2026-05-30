# Cardputer AI 速记终端

把 **M5Stack Cardputer** 变成一个掌上「速记 + AI」终端，**直接打字跟它说话**，AI 自动判断意图：
- 像在**记事** → 帮你整理成带时间戳的条目，存入**飞书知识库文档**
- 像在**提问 / 闲聊** → **流式**给出简短回答（打字机效果）
- **全程设备直连云端，不依赖 Mac/PC**：插电开机即用
- 长回复可滚屏查看

---

## 硬件

- M5Stack **Cardputer**（ESP32-S3 / StampS3，8MB Flash，自带键盘 + 1.14" 屏 + WiFi）

## 架构

```
Cardputer (ESP32-S3)
  ├─ HTTPS ─▶ api.deepseek.com         AI 处理小任务
  └─ HTTPS ─▶ open.feishu.cn (docx)    记录追加进知识库文档
```

> **为什么是 DeepSeek + 飞书？** 设备走的是国内住宅网络（无代理）。实测可达性：
> 百度 / DeepSeek / 飞书 ✅ 可直连；**Anthropic / OpenAI / Notion ❌ 被墙连不上**。
> 所以 AI 用 DeepSeek、记录用飞书（Mac 上能用 Claude/Notion 是因为挂了代理，设备没有）。

---

## 快速开始

```bash
# 1. 安装 PlatformIO (brew install platformio)
# 2. 复制配置模板并填值
cp include/config.example.h include/config.h
# 3. 编译并烧录
pio run -e cardputer -t upload
```

### config.h 配置项

| 项 | 说明 |
|----|------|
| `WIFI_SSID` / `WIFI_PASS` | 2.4GHz WiFi（ESP32 不支持 5GHz）|
| `DEEPSEEK_KEY` | platform.deepseek.com 的 `sk-` key |
| `FEISHU_APP_ID` / `FEISHU_APP_SECRET` | 飞书自建应用凭证（需开通 `docx:document` 权限并**发布版本**）|
| `FEISHU_DOC_ID` | 目标飞书文档的 document_id |

> `config.h` 含密钥，已在 `.gitignore` 中排除，不会进仓库。

---

## 操作说明

| 操作 | 效果 |
|------|------|
| 打字 + `Enter` | 发给 AI，自动判断：**记事**→整理后存入飞书（带 `[MM-DD HH:MM]` 时间戳）；**提问**→流式回答 |
| `Fn` + `;` / `.` | 上 / 下滚动查看长回复 |
| 空输入按 `Enter` | 长回复整屏翻页（到底回顶部）|
| `Backspace` | 删除字符 |

> 设备键盘是英文 QWERTY，无中文输入法 → 打英文/拼音；AI 可用中文回复。
> 意图识别：AI 输出首字符 `1`=记录 / `2`=问答，固件据此路由（见 `INTENT_PROMPT`）。

---

## 关键技术笔记（踩坑记录）

1. **WiFi `rssi=0` 坏态（最大的坑）**
   从 `loop()` 上下文发起 TLS 连接时，ESP32-S3 射频会进入 `WiFi.RSSI()==0` 的异常态，导致 `connect` 直接失败（`code=-1`），而从 `setup()` 里发起则正常。
   **修复**：① 每次联网前检测 `WiFi.status()!=连接 || RSSI()==0`，是则强制 `disconnect(true)+begin()` 彻底重连重置射频；② loop 里只调 `Keyboard.updateKeyList()/updateKeysState()`，**不调 `M5.update()`**（其电源/ADC 轮询会干扰射频）；③ HTTPS 失败自动重试 3 次；④ 开机预取 token 预热连接。

2. **飞书写入权限**
   自建应用**无法通过 wiki 知识库协作者 UI 添加**（组织限制）。解决方案：让应用**自建一篇文档**（`POST /open-apis/docx/v1/documents`，应用对自建文档天然有写权限），再设为「组织内可编辑」共享给本人。应用需开通 `docx:document` 权限并**创建版本发布**后才生效。
   写入用：`POST /open-apis/docx/v1/documents/{doc}/blocks/{doc}/children`，`index:0` 追加到顶部（最新在上）。

3. **可达性诊断**
   `src/reach_test.cpp` 是独立的可达性探针，可烧录测试各域名从设备本身能否直连：
   ```bash
   pio run -e reachtest -t upload
   ```

---

## 目录结构

```
├─ platformio.ini            两个 env：cardputer(主固件) / reachtest(诊断探针)
├─ include/
│   ├─ config.example.h      配置模板
│   └─ config.h              实际配置（gitignore，含密钥）
├─ src/
│   ├─ main.cpp              主固件：速记 + AI + 飞书同步
│   └─ reach_test.cpp        网络可达性诊断探针
└─ bridge/
    └─ claude_bridge.py      【已弃用】早期方案：Mac 上跑桥接服务，用本机 Claude Code 订阅。
                             因依赖 Mac 开机而弃用，保留作参考。
```

---

## 历史方案演进

1. **v1（已弃用）**：Cardputer → 局域网 → Mac 上的 `claude_bridge.py` → 本机 `claude` CLI（Claude 订阅）。免 API key 但强依赖 Mac 开机。
2. **v2**：Cardputer 直连 DeepSeek + 飞书，独立于 Mac。前缀式（默认记录 / `/` 问 AI）。
3. **v3（当前）**：全对话 + 智能意图识别（AI 自动判断记录 vs 问答）+ DeepSeek 流式输出 + 长回复滚屏。
