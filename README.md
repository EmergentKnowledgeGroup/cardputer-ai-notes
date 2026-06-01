# Cardputer AI 速记终端

把 **M5Stack Cardputer** 变成一个掌上「速记 + AI + 语音」终端：

- **打字 或 语音**跟它说话，AI 自动判断意图：
  - 像在**记事** → 整理成带时间戳的条目，存入**飞书知识库文档**
  - 像在**提问/闲聊** → **流式**给出简短回答（打字机效果），问答也一并存档
- **语音输入**：按住 `Opt` 说话（开源 Whisper 转写）
- 长回复可滚屏；录音有动画
- AI、记录**设备直连云端，不依赖 Mac**；仅**语音转写**用到 Mac（见下）

---

## 硬件
- M5Stack **Cardputer**（ESP32-S3 / StampS3，8MB Flash，键盘 + 1.14" 屏 + WiFi + PDM 麦克风）

## 架构
```
Cardputer (ESP32-S3)
  ├─ HTTPS ─▶ open.bigmodel.cn        智谱 GLM-4.6（意图识别/问答，流式 + 联网搜索）
  ├─ HTTPS ─▶ open.feishu.cn (docx)   记录 & 问答 存入知识库文档
  └─ HTTP  ─▶ Mac:8090 (whisper.cpp)  语音转文字（局域网，仅语音用到 Mac）
```
> **为什么这套组合？** 设备走国内住宅网络（无代理）。实测：百度/智谱/DeepSeek/飞书 ✅ 直连；
> Anthropic/OpenAI/Notion ❌ 被墙。AI 用**智谱 GLM-4.6**（自带联网搜索，设备直连）；语音识别本地跑不动，用开源 Whisper 放在 Mac 上（免费/私密）。

---

## 快速开始

### A. 固件（Cardputer）
```bash
cp include/config.example.h include/config.h   # 填入 WiFi / DeepSeek / 飞书 / Mac IP
pio run -e cardputer -t upload
```

### B. 语音服务（Mac，仅用语音时需要）
```bash
brew install whisper-cpp
mkdir -p ~/whisper-models
# 中文模型（国内镜像，medium 准、small 快）
curl -L -o ~/whisper-models/ggml-medium.bin \
  https://hf-mirror.com/ggerganov/whisper.cpp/resolve/main/ggml-medium.bin
# 跑服务（或用 mac-stt/com.cardputer.whisper.plist 装成 launchd 常驻自启）
WHISPER_MODEL=~/whisper-models/ggml-medium.bin python3 mac-stt/whisper_stt_server.py
```

### config.h 配置项
| 项 | 说明 |
|----|------|
| `WIFI_SSID`/`WIFI_PASS` | 2.4GHz WiFi（ESP32 不支持 5GHz）|
| `ZHIPU_KEY`/`ZHIPU_MODEL` | bigmodel.cn 智谱 key；模型 `glm-4.6`（自带联网搜索）|
| `FEISHU_APP_ID`/`SECRET` | 自建应用，需开通 `docx:document` 权限并**发布版本** |
| `FEISHU_DOC_ID` | 应用有写权限的 docx document_id |
| `MAC_STT_HOST`/`PORT` | 跑 whisper 服务的 Mac 局域网 IP（默认 8090）|

> `config.h` 含密钥，已 `.gitignore`，不进仓库。

---

## 操作
| 操作 | 效果 |
|------|------|
| 打字 + `Enter` | 发给 AI，自动判断：记事→存飞书；提问→流式回答（问答也存档）|
| 按住 `Opt` 说话，松开 | 语音输入 → Whisper 转文字 → 同样走意图流程 |
| `Fn` + `;`/`.` | 滚动长回复 |
| 空输入 `Enter` | 长回复翻页 |

> 键盘是英文 QWERTY 无中文输入法 → 打英文/拼音；AI 用中文回复。语音可直接说中文。

---

## 关键技术笔记（踩坑实录）

1. **WiFi 干扰麦克风（语音关键）**：录音时 WiFi 射频严重干扰 PDM 麦（实测噪声 rms 6190，关 WiFi 后仅 12）。
   **方案**：录音前 `WiFi.mode(WIFI_OFF)`，录完再 `begin()` 重连发送 → 这就是**每次录音后"重连网络"2-4 秒**的原因，是干净录音的必要代价。

2. **录音处理**：降麦克风增益 `magnification=12` 防近讲削顶；服务端去孤立尖峰、裁前后静音、RMS 归一化；模型用 `medium`（中文准）。

3. **WiFi `rssi=0` 坏态**：loop 上下文发起 TLS 时射频异常致 `connect=-1`。修复：联网前检测 `RSSI()==0` 则强制重连；loop 只扫键盘不调 `M5.update()`；HTTPS 失败重试 3 次；开机预热 token。

4. **飞书写入**：自建应用进不了 wiki 协作者 → 让应用**自建文档**（天然有写权限）+ 组织内共享。需 `docx:document` 权限并发布版本。写入 `docx/v1/documents/{doc}/blocks/{doc}/children`，`index:0` 追加到顶。

5. **AI 意图**：system prompt 让模型首字符输出 `1`(记录)/`2`(问答)，固件据此路由；并把**真实日期时间**注入 prompt（否则 AI 瞎编日期）。

6. **诊断探针** `src/reach_test.cpp`：`pio run -e reachtest -t upload` 测各域名设备端可达性。

---

## 目录
```
platformio.ini          env：cardputer(主固件) / reachtest(诊断)
include/config.example.h 配置模板（config.h 含密钥不进 git）
src/main.cpp            主固件：速记 + AI(流式/意图) + 语音 + 飞书 + 动画
src/reach_test.cpp      网络可达性诊断
mac-stt/
  whisper_stt_server.py 开源 Whisper 语音识别服务（Mac，局域网）
  com.cardputer.whisper.plist  launchd 常驻配置（按需改路径后放 ~/Library/LaunchAgents/）
bridge/claude_bridge.py 【已弃用】最早的 Mac 中转 Claude 订阅方案，保留参考
```

## 演进
1. **v1**（弃用）：Mac 上 `claude_bridge.py` 中转 Claude 订阅，依赖 Mac。
2. **v2**：直连 DeepSeek + 飞书，脱离 Mac；前缀式交互。
3. **v3**：全对话 + 智能意图 + DeepSeek 流式 + 滚屏。
4. **v4**：语音输入（按住 Opt → Mac Whisper）+ 录音动画 + 问答存档 + 真实日期注入。
5. **v5（当前）**：AI 换 **智谱 GLM-4.6 + 联网搜索**（可查天气/新闻/实时信息，设备直连不依赖 Mac）。
