/**
 * Cardputer AI 速记终端 (v3)
 *  - 全对话 + 智能意图：直接打字 → AI 判断「记录」还是「问答」并执行
 *    · 记录 → 整理后存入飞书文档（带时间戳）
 *    · 问答 → 流式显示答案
 *  - AI 流式输出（打字机效果）
 *  - 长回复滚屏：Fn+;/. 或 空输入按 Enter 翻页
 */
#include <M5Cardputer.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include "mbedtls/base64.h"
#include "config.h"

// 意图识别 system prompt：第一个字符 1=记录 / 2=问答
static const char* INTENT_PROMPT =
    "你是掌机速记助手，判断用户每句话的意图并严格按格式输出：\n"
    "- 若用户在记录事项/想法/待办/信息：第一个字符输出数字 1，紧跟你帮其整理后的简洁记录文本。\n"
    "- 若用户在提问/闲聊/下达指令：第一个字符输出数字 2，紧跟简短中文回答（60字内）。\n"
    "硬性要求：输出的第一个字符必须是 1 或 2，后面不要加引号或任何其它前缀。";

static const int SCR_W = 240, SCR_H = 135;
static const int TOP_H = 15, INPUT_H = 16;
static const int CHAT_Y = TOP_H, CHAT_H = SCR_H - TOP_H - INPUT_H;
static const int LINE_H = 16;

#define C_BG TFT_BLACK
#define C_TOP 0x2945
#define C_USER TFT_CYAN
#define C_OK TFT_GREEN
#define C_ERR TFT_RED
#define C_AI TFT_WHITE
#define C_INPUT TFT_GREENYELLOW
#define C_INBG 0x1082

M5Canvas chat(&M5Cardputer.Display);
WiFiClientSecure tls;

String inputBuf = "", lastUser = "", lastReply = "开机中…";
uint16_t replyColor = C_AI;
int scrollOffset = 0, maxScroll = 0;
bool stickBottom = true;

String feishuToken = "";
unsigned long feishuTokenExp = 0;

String nowStamp() {
    struct tm t;
    if (!getLocalTime(&t, 200)) return "";
    char b[20];
    strftime(b, sizeof(b), "%m-%d %H:%M", &t);
    return String(b);
}

// 完整日期+星期，喂给 AI 让它答对时间类问题
String nowFull() {
    struct tm t;
    if (!getLocalTime(&t, 200)) return "";
    static const char* wd[] = {"日", "一", "二", "三", "四", "五", "六"};
    char b[64];
    snprintf(b, sizeof(b), "%04d年%02d月%02d日 星期%s %02d:%02d",
             t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, wd[t.tm_wday], t.tm_hour, t.tm_min);
    return String(b);
}

// ---------------- 显示 ----------------
void drawTop() {
    auto& d = M5Cardputer.Display;
    d.fillRect(0, 0, SCR_W, TOP_H, C_TOP);
    d.setFont(&fonts::Font0);
    d.setTextSize(1);
    d.setTextColor(TFT_WHITE, C_TOP);
    d.setCursor(3, 4);
    d.print("AI speed-note");
    String w = WiFi.isConnected() ? (String(WiFi.RSSI()) + "dB") : "no wifi";
    int tw = d.textWidth(w);
    d.setCursor(SCR_W - tw - 3, 4);
    d.setTextColor(WiFi.isConnected() ? TFT_GREENYELLOW : TFT_RED, C_TOP);
    d.print(w);
}

void drawChat() {
    // 测量：先在 offset 0 渲染一次拿内容总高
    chat.fillSprite(C_BG);
    chat.setFont(&fonts::efontCN_16);
    chat.setTextSize(1);
    chat.setTextWrap(true);
    chat.setCursor(0, 0);
    if (lastUser.length()) { chat.setTextColor(C_USER); chat.println(lastUser); }
    chat.setTextColor(replyColor);
    chat.print(lastReply);
    int contentH = chat.getCursorY();
    maxScroll = contentH > CHAT_H ? (contentH - CHAT_H) : 0;
    if (stickBottom) scrollOffset = maxScroll;
    if (scrollOffset < 0) scrollOffset = 0;
    if (scrollOffset > maxScroll) scrollOffset = maxScroll;
    // 真正渲染（带滚动偏移）
    chat.fillSprite(C_BG);
    chat.setCursor(0, -scrollOffset);
    if (lastUser.length()) { chat.setTextColor(C_USER); chat.println(lastUser); }
    chat.setTextColor(replyColor);
    chat.print(lastReply);
    // 右侧滚动条
    if (maxScroll > 0) {
        int barH = CHAT_H * CHAT_H / contentH;
        int barY = (CHAT_H - barH) * scrollOffset / maxScroll;
        chat.fillRect(SCR_W - 2, barY, 2, barH, TFT_DARKGREY);
    }
    chat.pushSprite(0, CHAT_Y);
}

void drawInput() {
    auto& d = M5Cardputer.Display;
    int y = SCR_H - INPUT_H;
    d.fillRect(0, y, SCR_W, INPUT_H, C_INBG);
    d.setFont(&fonts::Font0);
    d.setTextSize(1);
    d.setTextColor(C_INPUT, C_INBG);
    d.setCursor(3, y + 4);
    String shown = "> " + inputBuf + "_";
    int maxChars = (SCR_W - 6) / 6;
    if ((int)shown.length() > maxChars) shown = shown.substring(shown.length() - maxChars);
    d.print(shown);
}

void redrawAll() { drawTop(); drawChat(); drawInput(); }
void setReply(const String& s, uint16_t col, bool stick = true) {
    lastReply = s; replyColor = col; stickBottom = stick;
    redrawAll();
}

// 录音动画：脉冲红点 + 滚动声波条
void drawRecAnim() {
    chat.fillSprite(C_BG);
    chat.setFont(&fonts::efontCN_16);
    chat.setTextSize(1);
    unsigned long t = millis();
    int dotR = 5 + (int)((t / 80) % 6);  // 脉冲红点
    chat.fillCircle(12, 14, dotR, C_ERR);
    chat.setTextColor(C_ERR);
    chat.setCursor(26, 6);
    chat.print("录音中");
    chat.setTextColor(TFT_DARKGREY);
    chat.setCursor(2, 30);
    chat.print("按住 Opt 说话，松开结束");
    int base = CHAT_H - 4;
    for (int i = 0; i < 9; i++) {
        int h = 5 + (int)((t / 60 + i * 7) % 26);
        chat.fillRect(18 + i * 23, base - h, 12, h, TFT_GREENYELLOW);
    }
    chat.pushSprite(0, CHAT_Y);
}

// ---------------- WiFi ----------------
void ensureWifi() {
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    if (WiFi.status() != WL_CONNECTED || WiFi.RSSI() == 0) {
        WiFi.disconnect(true);
        delay(300);
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(false);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
        unsigned long w = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - w < 12000) delay(200);
        esp_wifi_set_ps(WIFI_PS_NONE);
    }
}

bool connectWiFi() {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    for (int a = 1; a <= 100 && WiFi.status() != WL_CONNECTED; a++) {
        WiFi.begin(WIFI_SSID, WIFI_PASS);
        unsigned long s = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - s < 12000) {
            setReply("连 WiFi… 第" + String(a) + "次", C_AI);
            delay(400);
        }
        if (WiFi.status() == WL_CONNECTED) return true;
        WiFi.disconnect(true);
        delay(1000);
    }
    return false;
}

// ---------------- 飞书：POST（带重试）----------------
int httpsPOST(const String& url, const String& auth, const String& body, String& out) {
    ensureWifi();
    int code = -1;
    for (int attempt = 1; attempt <= 3; attempt++) {
        tls.stop();
        tls.setInsecure();
        tls.setTimeout(10);
        HTTPClient http;
        http.setConnectTimeout(8000);
        http.setTimeout(15000);
        http.setReuse(false);
        if (!http.begin(tls, url)) { tls.stop(); code = -100; delay(500); continue; }
        http.addHeader("Content-Type", "application/json");
        if (auth.length()) http.addHeader("Authorization", auth);
        code = http.POST(body);
        out = (code > 0) ? http.getString() : http.errorToString(code);
        http.end();
        tls.stop();
        if (code > 0) break;
        delay(700);
    }
    return code;
}

bool feishuEnsureToken() {
    if (feishuToken.length() && millis() < feishuTokenExp) return true;
    JsonDocument req;
    req["app_id"] = FEISHU_APP_ID;
    req["app_secret"] = FEISHU_APP_SECRET;
    String body, out;
    serializeJson(req, body);
    int code = httpsPOST("https://open.feishu.cn/open-apis/auth/v3/tenant_access_token/internal", "", body, out);
    if (code != 200) { lastReply = "飞书token HTTP" + String(code); return false; }
    JsonDocument d;
    if (deserializeJson(d, out)) return false;
    if ((int)(d["code"] | -1) != 0) { lastReply = String("飞书:") + (const char*)(d["msg"] | "err"); return false; }
    feishuToken = String((const char*)(d["tenant_access_token"] | ""));
    feishuTokenExp = millis() + (unsigned long)(((long)(d["expire"] | 7200) - 120) * 1000L);
    return feishuToken.length() > 0;
}

bool feishuSaveNote(const String& text) {
    if (!feishuEnsureToken()) return false;
    String url = String("https://open.feishu.cn/open-apis/docx/v1/documents/") +
                 FEISHU_DOC_ID + "/blocks/" + FEISHU_DOC_ID + "/children";
    JsonDocument req;
    req["index"] = 0;
    JsonObject blk = req["children"].to<JsonArray>().add<JsonObject>();
    blk["block_type"] = 2;
    blk["text"]["elements"].to<JsonArray>().add<JsonObject>()["text_run"]["content"] = text;
    String body, out;
    serializeJson(req, body);
    int code = httpsPOST(url, String("Bearer ") + feishuToken, body, out);
    if (code == 401) { feishuToken = ""; if (feishuEnsureToken()) code = httpsPOST(url, String("Bearer ") + feishuToken, body, out); }
    if (code != 200) { lastReply = "飞书写入 HTTP" + String(code); return false; }
    JsonDocument d;
    if (deserializeJson(d, out)) return false;
    if ((int)(d["code"] | -1) != 0) { lastReply = String("飞书:") + (const char*)(d["msg"] | "err"); return false; }
    return true;
}

// 去掉首位意图标记，返回展示内容
String stripMarker(const String& full) {
    if (full.length() && (full[0] == '1' || full[0] == '2')) {
        String s = full.substring(1);
        s.trim();
        return s;
    }
    return full;
}

// ---------------- DeepSeek 流式 ----------------
// 返回完整文本（首字符为意图标记）；过程中流式渲染到屏幕
String askAIStream(const String& userInput) {
    JsonDocument req;
    req["model"] = ZHIPU_MODEL;
    req["stream"] = true;
    // 联网搜索工具（智谱服务端自动判断是否搜）
    { JsonObject t = req["tools"].to<JsonArray>().add<JsonObject>(); t["type"] = "web_search"; t["web_search"]["enable"] = true; }
    JsonArray msgs = req["messages"].to<JsonArray>();
    String sysPrompt = String(INTENT_PROMPT);
    String nf = nowFull();
    if (nf.length()) sysPrompt += "\n（当前真实时间：" + nf + "。回答日期/星期/时间相关问题时以此为准，不要编造。）";
    sysPrompt += "\n（遇到天气/新闻/价格/股价/最新动态等时效性问题，必须联网搜索获取真实数据，不要编造。）";
    { JsonObject m = msgs.add<JsonObject>(); m["role"] = "system"; m["content"] = sysPrompt; }
    { JsonObject m = msgs.add<JsonObject>(); m["role"] = "user"; m["content"] = userInput; }
    String body;
    serializeJson(req, body);

    for (int attempt = 1; attempt <= 3; attempt++) {
        ensureWifi();
        tls.stop();
        tls.setInsecure();
        tls.setTimeout(20);
        HTTPClient http;
        http.setConnectTimeout(8000);
        http.setTimeout(25000);
        http.setReuse(false);
        if (!http.begin(tls, "https://open.bigmodel.cn/api/paas/v4/chat/completions")) { tls.stop(); delay(600); continue; }
        http.addHeader("Content-Type", "application/json");
        http.addHeader("Authorization", String("Bearer ") + ZHIPU_KEY);
        const char* hdrs[] = {"Transfer-Encoding"};
        http.collectHeaders(hdrs, 1);
        int code = http.POST(body);
        if (code != 200) {
            String e = (code > 0) ? http.getString() : String("");
            http.end();
            tls.stop();
            if (code > 0) return "2[AI HTTP" + String(code) + "] " + e.substring(0, 60);
            delay(700);
            continue;  // 传输层失败 → 重连重试
        }
        bool chunked = http.header("Transfer-Encoding").indexOf("chunked") >= 0;
        WiFiClient* s = http.getStreamPtr();
        String full = "", buf = "";
        unsigned long last = millis();
        bool done = false;
        while (!done && http.connected() && millis() - last < 25000) {
            if (!s->available()) { delay(5); continue; }
            last = millis();
            if (chunked) {
                String sizeLine = s->readStringUntil('\n');
                sizeLine.trim();
                if (sizeLine.length() == 0) continue;
                long clen = strtol(sizeLine.c_str(), nullptr, 16);
                if (clen <= 0) break;
                String chunk;
                chunk.reserve(clen + 1);
                while ((long)chunk.length() < clen && (s->available() || http.connected()) && millis() - last < 25000) {
                    if (s->available()) { chunk += (char)s->read(); last = millis(); }
                    else delay(1);
                }
                s->read(); s->read();  // \r\n
                buf += chunk;
            } else {
                buf += s->readStringUntil('\n');
                buf += "\n";
            }
            int nl;
            while ((nl = buf.indexOf('\n')) >= 0) {
                String line = buf.substring(0, nl);
                buf.remove(0, nl + 1);
                line.trim();
                if (!line.startsWith("data:")) continue;
                String data = line.substring(5);
                data.trim();
                if (data == "[DONE]") { done = true; break; }
                JsonDocument d;
                if (deserializeJson(d, data)) continue;
                const char* c = d["choices"][0]["delta"]["content"];
                if (c && *c) {
                    full += c;
                    lastReply = stripMarker(full);
                    if (lastReply.length() == 0) lastReply = "…";
                    stickBottom = true;
                    drawChat();
                }
            }
        }
        http.end();
        tls.stop();
        return full;
    }
    return "2[AI 连接失败，请重试]";
}

// ---------------- 提交（核心交互）----------------
void submit() {
    String q = inputBuf;
    inputBuf = "";
    q.trim();
    if (q.length() == 0) return;

    lastUser = "> " + q;
    scrollOffset = 0;
    setReply("…", C_AI);

    String full = askAIStream(q);
    char marker = full.length() ? full[0] : '2';
    String content = stripMarker(full);

    if (marker == '1') {  // 记录
        String ts = nowStamp();
        String pre = ts.length() ? ("[" + ts + "] ") : "";
        bool ok = feishuSaveNote(pre + content);
        setReply((ok ? "已记录 √\n" : "保存失败:" + lastReply + "\n") + content,
                 ok ? C_OK : C_ERR);
    } else {  // 问答：显示 + 也存档到飞书
        setReply(content.length() ? content : "(空)", C_AI);
        String ts = nowStamp();
        String pre = ts.length() ? ("[" + ts + "] ") : "";
        feishuSaveNote(pre + "[问] " + q + "  [答] " + content);
    }
}

// ---------------- 语音：智谱 glm-asr（设备直连，multipart 上传 WAV）----------------
#define STT_BND "----cardputerBoundaryX7y9Q"

// 写 16kHz/16bit/单声道 WAV 头(44字节)
void writeWavHeader(uint8_t* h, uint32_t dataLen) {
    uint32_t sr = 16000, br = sr * 2, riff = 36 + dataLen;
    memcpy(h, "RIFF", 4);
    h[4] = riff; h[5] = riff >> 8; h[6] = riff >> 16; h[7] = riff >> 24;
    memcpy(h + 8, "WAVEfmt ", 8);
    h[16] = 16; h[17] = 0; h[18] = 0; h[19] = 0;
    h[20] = 1; h[21] = 0; h[22] = 1; h[23] = 0;
    h[24] = sr; h[25] = sr >> 8; h[26] = sr >> 16; h[27] = sr >> 24;
    h[28] = br; h[29] = br >> 8; h[30] = br >> 16; h[31] = br >> 24;
    h[32] = 2; h[33] = 0; h[34] = 16; h[35] = 0;
    memcpy(h + 36, "data", 4);
    h[40] = dataLen; h[41] = dataLen >> 8; h[42] = dataLen >> 16; h[43] = dataLen >> 24;
}

// 上传已拼好的 multipart body 到智谱语音识别
String zhipuTranscribe(uint8_t* body, size_t len) {
    ensureWifi();
    String out; int code = -1;
    for (int attempt = 1; attempt <= 3; attempt++) {
        tls.stop(); tls.setInsecure(); tls.setTimeout(15);
        HTTPClient http;
        http.setConnectTimeout(8000); http.setTimeout(30000); http.setReuse(false);
        if (!http.begin(tls, "https://open.bigmodel.cn/api/paas/v4/audio/transcriptions")) { tls.stop(); delay(500); continue; }
        http.addHeader("Content-Type", "multipart/form-data; boundary=" STT_BND);
        http.addHeader("Authorization", String("Bearer ") + ZHIPU_KEY);
        code = http.POST(body, len);
        out = (code > 0) ? http.getString() : http.errorToString(code);
        http.end(); tls.stop();
        if (code > 0) break;
        delay(700);
    }
    Serial.printf("[stt] http=%d resp=%s\n", code, out.substring(0, 160).c_str());
    if (code != 200) { lastReply = "STT HTTP" + String(code); return ""; }
    JsonDocument d;
    if (deserializeJson(d, out)) { lastReply = "STT解析失败"; return ""; }
    const char* t = d["text"];
    return t ? String(t) : "";
}

// ---------------- 语音录制 + 识别 ----------------
void voiceCapture() {
    // 预构造 multipart 前导，并补齐 filename 使 PCM 偏移 4 字节对齐（DMA 安全）
    String fn = "a.wav";
    String pre = "--" STT_BND "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nglm-asr\r\n"
                 "--" STT_BND "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" + fn +
                 "\"\r\nContent-Type: audio/wav\r\n\r\n";
    while ((pre.length() % 4) != 0) {
        fn = "a" + fn;
        pre = "--" STT_BND "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\nglm-asr\r\n"
              "--" STT_BND "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" + fn +
              "\"\r\nContent-Type: audio/wav\r\n\r\n";
    }
    String postb = "\r\n--" STT_BND "--\r\n";
    size_t preLen = pre.length(), postLen = postb.length();
    // 自适应时长：从 5s 起，内存不够自动缩短（单缓冲零拷贝，永不 OOM）
    size_t MAXN = 0;
    uint8_t* buf = NULL;
    for (int secs = 5; secs >= 2 && !buf; secs--) {
        MAXN = (size_t)secs * 16000;
        buf = (uint8_t*)malloc(preLen + 44 + MAXN * 2 + postLen);
    }
    if (!buf) { setReply("内存不足，无法录音", C_ERR); return; }
    int16_t* pcm = (int16_t*)(buf + preLen + 44);  // 录音直接录进缓冲中部
    lastUser = "🎤 语音输入";
    setReply("准备…", C_AI);
    // 关 WiFi 再录音：否则 WiFi 射频严重干扰 PDM 麦克风（实测噪声 6190→12）
    WiFi.mode(WIFI_OFF);
    delay(250);
    M5Cardputer.Speaker.end();
    auto mc = M5Cardputer.Mic.config();
    mc.magnification = 12;
    M5Cardputer.Mic.config(mc);
    M5Cardputer.Mic.begin();
    M5Cardputer.Mic.record(pcm, MAXN, 16000);
    unsigned long t0 = millis();
    drawTop();
    while (M5Cardputer.Mic.isRecording()) {  // 按住 Opt 期间持续录
        M5Cardputer.Keyboard.updateKeyList();
        M5Cardputer.Keyboard.updateKeysState();
        if (!M5Cardputer.Keyboard.keysState().opt) break;  // 松开即停
        drawRecAnim();
        delay(40);
    }
    M5Cardputer.Mic.end();
    size_t got = (size_t)((double)(millis() - t0) / 1000.0 * 16000.0);
    if (got > MAXN) got = MAXN;
    setReply("重连网络…", C_AI);
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    unsigned long w = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - w < 12000) delay(150);
    if (got < 8000) { setReply("太短：按住 Opt 说完再松开", C_ERR); free(buf); return; }
    setReply("识别中…", C_AI);
    size_t pcmBytes = got * 2;
    memcpy(buf, pre.c_str(), preLen);                              // 前导
    writeWavHeader(buf + preLen, pcmBytes);                        // WAV 头（PCM 紧随其后）
    memcpy(buf + preLen + 44 + pcmBytes, postb.c_str(), postLen);  // 结尾
    String text = zhipuTranscribe(buf, preLen + 44 + pcmBytes + postLen);
    free(buf);
    if (text.length() == 0) { setReply("没听清/失败：" + lastReply, C_ERR); return; }
    inputBuf = text;
    drawInput();
    submit();  // 识别结果走智能意图：记录 or 问答
}

// ---------------- 生命周期 ----------------
void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.setBrightness(120);
    chat.setColorDepth(8);
    chat.createSprite(SCR_W, CHAT_H);
    Serial.begin(115200);

    setReply("开机中…", C_AI);
    if (connectWiFi()) {
        configTime(8 * 3600, 0, "ntp.aliyun.com", "ntp.tencent.com", "cn.pool.ntp.org");
        setReply("联网成功，预热中…", C_AI);
        feishuEnsureToken();
        setReply("就绪。打字 或 按 Opt 说话：\n记事存飞书 / 提问直接答。", C_OK);
    } else {
        setReply("WiFi 连接失败，检查 config.h", C_ERR);
    }
}

void loop() {
    M5Cardputer.Keyboard.updateKeyList();
    M5Cardputer.Keyboard.updateKeysState();
    if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
        auto st = M5Cardputer.Keyboard.keysState();
        // 滚屏：Fn + ; / .
        if (st.fn) {
            for (auto c : st.word) {
                if (c == ';') { stickBottom = false; scrollOffset -= LINE_H; }
                if (c == '.') { stickBottom = false; scrollOffset += LINE_H; }
            }
            drawChat();
            return;
        }
        // Opt 键 = 语音输入
        if (st.opt) { voiceCapture(); return; }
        bool changed = false;
        for (auto c : st.word) { inputBuf += c; changed = true; }
        if (st.del && inputBuf.length() > 0) { inputBuf.remove(inputBuf.length() - 1); changed = true; }
        if (st.enter) {
            if (inputBuf.length() > 0) { submit(); return; }
            // 空输入按 Enter：长回复翻页
            if (maxScroll > 0) {
                stickBottom = false;
                scrollOffset += CHAT_H - LINE_H;
                if (scrollOffset > maxScroll) scrollOffset = 0;  // 到底回到顶
                drawChat();
            }
            return;
        }
        if (changed) drawInput();
    }
    delay(10);
}
