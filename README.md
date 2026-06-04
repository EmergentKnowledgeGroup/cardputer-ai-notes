# Cardputer AI 速记终端

把 **M5Stack Cardputer** 变成一个掌上「速记 + AI + 语音」终端：

- **打字 或 语音**跟它说话，AI 自动判断意图：
  - 像在**记事** → 整理成带时间戳的条目，存入**飞书知识库文档**
  - 像在**提问/闲聊** → **流式**给出简短回答（打字机效果，自带联网搜索），问答也一并存档
- **语音输入**：按住 `Opt` 说话（最长 ~5 秒，自适应），松开即转写
- 长回复可滚屏；录音有动画
- **全程设备直连云端，完全不依赖 Mac**（AI / 记录 / 语音转写都在设备上直连）

---

## 硬件
- M5Stack **Cardputer**（ESP32-S3 / StampS3，8MB Flash，键盘 + 1.14" 屏 + WiFi + PDM 麦克风）

## 架构
```
Cardputer (ESP32-S3)
  ├─ glm-4.6(关思考)  意图分类：1记录 / 2直接答 / 3需联网(给搜索词)
  ├─ web_search API   marker=3 时查实时信息(天气/股价/新闻) → 再用 glm-4.6 据此简短作答
  ├─ glm-asr          语音转文字（按住 Opt，最长 ~5s）
  └─ open.feishu.cn   docx：记录 & 问答 都存入知识库文档
   前三者都在 open.bigmodel.cn（智谱），一个 key 全包
```
> **为什么这套组合？** 设备走国内住宅网络（无代理）。实测：百度/智谱/DeepSeek/飞书 ✅ 直连；
> Anthropic/OpenAI/Notion ❌ 被墙。AI 与语音识别都用**智谱**，一个 key 全搞定，**设备完全自主，不需要 Mac 开机**。
> 联网搜索由**模型自己判断**：闲聊/记录走 2 秒快速路径，只有天气/股价等实时问题才触发搜索（~5 秒拿真实数据）。

---

## 快速开始

```bash
cp include/config.example.h include/config.h   # 填入 WiFi / 智谱 / 飞书
pio run -e cardputer -t upload
```
烧录完即用——不需要在 Mac 上跑任何服务。

### 离线队列回放 smoke

运行一个公开安全的离线队列回放模拟，不需要 Cardputer 设备、飞书、智谱、
WiFi、密钥或真实笔记：

```bash
python scripts/offline_queue_replay_smoke.py
```

预期输出：

```text
Cardputer offline queue replay smoke: 4 scenarios checked, 4 passed, 0 failed
```

该命令读取 `tests/fixtures/offline-queue-replay/scenarios.json`，并写入
`reports/offline-queue-replay-smoke.json`。覆盖内容包括离线笔记入队、重连后
回放、重复回放去重、失败上传重试，以及已完成本地状态清理。

### config.h 配置项
| 项 | 说明 |
|----|------|
| `WIFI_SSID`/`WIFI_PASS` | 2.4GHz WiFi（ESP32 不支持 5GHz）|
| `ZHIPU_KEY`/`ZHIPU_MODEL` | bigmodel.cn 智谱 key；模型 `glm-4.6`（自带联网搜索）；语音转写复用同一 key 调 `glm-asr` |
| `FEISHU_APP_ID`/`SECRET` | 自建应用，需开通 `docx:document` 权限并**发布版本** |
| `FEISHU_DOC_ID` | 应用有写权限的 docx document_id |

> `config.h` 含密钥，已 `.gitignore`，不进仓库。

---

## 操作
| 操作 | 效果 |
|------|------|
| 打字 + `Enter` | 发给 AI，自动判断：记事→存飞书；提问→流式回答（问答也存档）|
| 按住 `Opt` 说话，松开 | 语音输入（最长 ~5 秒）→ 智谱 glm-asr 转文字 → 同样走意图流程 |
| `Fn` + `;`/`.` | 滚动长回复 |
| 空输入 `Enter` | 长回复翻页 |

> 键盘是英文 QWERTY 无中文输入法 → 打英文/拼音；AI 用中文回复。语音可直接说中文。

---

## 关键技术笔记（踩坑实录）

1. **WiFi 干扰麦克风（语音关键）**：录音时 WiFi 射频严重干扰 PDM 麦（实测噪声 rms 6190，关 WiFi 后仅 12）。
   **方案**：录音前 `WiFi.mode(WIFI_OFF)`，录完再 `begin()` 重连发送 → 这就是**每次录音后"重连网络"2-4 秒**的原因，是干净录音的必要代价。

2. **语音转写直连智谱**：录音 16kHz/16bit/单声道 PCM，设备端拼成 WAV + multipart，直接 POST 到智谱 `audio/transcriptions`（`glm-asr`）。
   **内存**：无 PSRAM、堆约 240KB → 单缓冲零拷贝（录音直接录进 multipart 缓冲中部，PCM 偏移 4 字节对齐保证 DMA）；**按可用内存定时长并预留 100KB 给随后的 TLS 上传**（否则录音缓冲吃光内存 → 上传握手 OOM → 转写返回空，表现为"没听清"）。降增益 `magnification=12` 防近讲削顶。

3. **WiFi `rssi=0` 坏态**：loop 上下文发起 TLS 时射频异常致 `connect=-1`。修复：联网前检测 `RSSI()==0` 则强制重连；loop 只扫键盘不调 `M5.update()`；HTTPS 失败重试；开机预热 token。

4. **飞书写入**：自建应用进不了 wiki 协作者 → 让应用**自建文档**（天然有写权限）+ 组织内共享。需 `docx:document` 权限并发布版本。写入 `docx/v1/documents/{doc}/blocks/{doc}/children`，`index:0` 追加到顶。

5. **AI 意图(1/2/3)**：prompt 让模型首字符输出 `1`记录 / `2`直接答 / `3`需联网(紧跟搜索词)，固件据此路由；**few-shot 示例**大幅提升标记遵循率（否则偶尔漏标记，把搜索词当答案回显）。注入真实日期时间（否则瞎编）。

6. **联网搜索两步走 + 关思考（核心坑）**：智谱把 `glm-4.6` 路由到思考模型 `glm-4.7-ali`，开思考（尤其配 chat 内置 web_search 工具）会陷 50s+ 思维链、只出 `reasoning_content` 无 `content` → 设备超时拿到空回复。**修复**：所有 chat 调用 `thinking:disabled`；联网改用**独立 `web_search` API**（绕开思考模型）取结果，再喂给关思考的 glm-4.6 作答。搜索正文必须**按 UTF-8 字符边界截断**（从多字节中文中间切 → 非法 UTF-8 → 智谱 400）。

7. **飞书偶发 -1**：连续多次 TLS 后对 feishu 首连偶尔 `connection refused`（`maxblk` 显示内存充足，非碎片）→ `httpsPOST` 失败退避 + 重连 WiFi 重试 4 次自动救回。

8. **诊断**：串口触发口 `T:文字`（Mac `printf 'T:你好\n' > /dev/cu.usbmodemXXX` 即可不用键盘/麦克风测 AI→飞书全链路）；`src/reach_test.cpp` 测域名可达性。

---

## 目录
```
platformio.ini          env：cardputer(主固件) / reachtest(诊断)
include/config.example.h 配置模板（config.h 含密钥不进 git）
src/main.cpp            主固件：速记 + AI(流式/意图/联网) + 语音(直连智谱) + 飞书 + 动画
src/reach_test.cpp      网络可达性诊断
mac-stt/                【已弃用】早期 Mac 本地 Whisper 方案，语音已改设备直连智谱，保留参考
bridge/claude_bridge.py 【已弃用】最早的 Mac 中转 Claude 订阅方案，保留参考
```

## 演进
1. **v1**（弃用）：Mac 上 `claude_bridge.py` 中转 Claude 订阅，依赖 Mac。
2. **v2**：直连 DeepSeek + 飞书，脱离 Mac；前缀式交互。
3. **v3**：全对话 + 智能意图 + 流式 + 滚屏。
4. **v4**：语音输入（按住 Opt → Mac Whisper）+ 录音动画 + 问答存档 + 真实日期注入。
5. **v5**：AI 换 **智谱 GLM-4.6 + 联网搜索**（可查天气/新闻/实时信息，设备直连）。
6. **v6**：**语音转写也改设备直连智谱 glm-asr**（弃用 Mac Whisper），单缓冲零拷贝 + 自适应时长（~5s）。**至此全程不依赖 Mac**。
7. **v7（当前）**：联网搜索修复并增强——意图三分类（记录/直答/需联网），独立 `web_search` API + 关思考（绕开思维链死循环），UTF-8 安全截断，飞书写入失败重连重试。三大功能（最新模型 / 联网搜索 / 飞书同步）全部端到端实测通过（真实天气、股价已验证写入）。
