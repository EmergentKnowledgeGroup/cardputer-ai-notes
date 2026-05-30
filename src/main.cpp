/**
 * Cardputer 速记 + AI 终端 (v2.1, 全国内直连, 不依赖 Mac)
 *  - 默认：打字 → Enter → 作为段落追加进「飞书知识库文档」(带时间戳)
 *  - 以 / 开头：交给 DeepSeek 处理小任务（总结/改写/答疑），结果也存档
 * 复用单个 TLS 客户端，避免反复分配导致的崩溃。
 */
#include <M5Cardputer.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include "config.h"

static const char* AI_SYSTEM =
    "你是装在速记掌机里的中文AI助手，帮用户快速处理小任务（总结、改写、出主意、答疑、转待办）。"
    "回答必须简短，60字以内，直接给结论，不要寒暄、不要用Markdown。";

// ---- 屏幕布局（旋转后 240x135）----
static const int SCR_W = 240, SCR_H = 135;
static const int TOP_H = 15, INPUT_H = 16;
static const int CHAT_Y = TOP_H, CHAT_H = SCR_H - TOP_H - INPUT_H;

#define C_BG TFT_BLACK
#define C_TOP 0x2945
#define C_USER TFT_CYAN
#define C_OK TFT_GREEN
#define C_ERR TFT_RED
#define C_AI TFT_WHITE
#define C_INPUT TFT_GREENYELLOW
#define C_INBG 0x1082

M5Canvas chat(&M5Cardputer.Display);
WiFiClientSecure tls;  // 全局复用

String inputBuf = "";
String lastUser = "";
String lastReply = "开机中…";
uint16_t replyColor = C_AI;

String feishuToken = "";
unsigned long feishuTokenExp = 0;

// ---------------- 显示 ----------------
void drawTop() {
    auto& d = M5Cardputer.Display;
    d.fillRect(0, 0, SCR_W, TOP_H, C_TOP);
    d.setFont(&fonts::Font0);
    d.setTextSize(1);
    d.setTextColor(TFT_WHITE, C_TOP);
    d.setCursor(3, 4);
    d.print("note->feishu  /=AI");
    String w = WiFi.isConnected() ? (String(WiFi.RSSI()) + "dB") : "no wifi";
    int tw = d.textWidth(w);
    d.setCursor(SCR_W - tw - 3, 4);
    d.setTextColor(WiFi.isConnected() ? TFT_GREENYELLOW : TFT_RED, C_TOP);
    d.print(w);
}

void drawChat() {
    chat.fillSprite(C_BG);
    chat.setFont(&fonts::efontCN_16);
    chat.setTextSize(1);
    chat.setTextWrap(true);
    chat.setCursor(0, 0);
    if (lastUser.length()) {
        chat.setTextColor(C_USER);
        chat.println(lastUser);
    }
    chat.setTextColor(replyColor);
    chat.print(lastReply);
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

void setReply(const String& s, uint16_t col) {
    lastReply = s;
    replyColor = col;
    redrawAll();
}

// 当前时间戳（NTP 同步后才有，否则返回空）
String nowStamp() {
    struct tm t;
    if (!getLocalTime(&t, 200)) return "";
    char buf[20];
    strftime(buf, sizeof(buf), "%m-%d %H:%M", &t);
    return String(buf);
}

// ---------------- WiFi ----------------
bool connectWiFi() {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    for (int attempt = 1; attempt <= 100 && WiFi.status() != WL_CONNECTED; attempt++) {
        WiFi.begin(WIFI_SSID, WIFI_PASS);
        unsigned long start = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
            setReply("连 WiFi… 第" + String(attempt) + "次", C_AI);
            delay(400);
        }
        if (WiFi.status() == WL_CONNECTED) return true;
        WiFi.disconnect(true);
        delay(1000);
    }
    return false;
}

// ---------------- 通用 HTTPS POST ----------------
int httpsPOST(const String& url, const String& auth, const String& body, String& out) {
    WiFi.setSleep(false);
    esp_wifi_set_ps(WIFI_PS_NONE);
    // 坏态（断开 或 RSSI=0 射频异常）→ 强制彻底重连，重置射频
    if (WiFi.status() != WL_CONNECTED || WiFi.RSSI() == 0) {
        Serial.printf("[net] bad state st=%d rssi=%d -> full reconnect\n",
                      (int)WiFi.status(), (int)WiFi.RSSI());
        WiFi.disconnect(true);
        delay(300);
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(false);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
        unsigned long w = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - w < 12000) delay(200);
        esp_wifi_set_ps(WIFI_PS_NONE);
    }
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
        Serial.printf("[http] try%d code=%d %s\n", attempt, code, url.c_str());
        if (code > 0) break;   // 拿到 HTTP 响应（含 4xx）即停止
        delay(700);            // 传输层失败 → 重试
    }
    return code;
}

// ---------------- 飞书：tenant_access_token（带缓存）----------------
bool feishuEnsureToken() {
    if (feishuToken.length() && millis() < feishuTokenExp) return true;
    JsonDocument req;
    req["app_id"] = FEISHU_APP_ID;
    req["app_secret"] = FEISHU_APP_SECRET;
    String body, out;
    serializeJson(req, body);
    int code = httpsPOST("https://open.feishu.cn/open-apis/auth/v3/tenant_access_token/internal",
                         "", body, out);
    if (code != 200) { lastReply = "飞书token HTTP" + String(code); return false; }
    JsonDocument d;
    if (deserializeJson(d, out)) { lastReply = "飞书token解析失败"; return false; }
    if ((int)(d["code"] | -1) != 0) { lastReply = String("飞书:") + (const char*)(d["msg"] | "err"); return false; }
    feishuToken = String((const char*)(d["tenant_access_token"] | ""));
    long expire = d["expire"] | 7200;
    feishuTokenExp = millis() + (unsigned long)((expire - 120) * 1000L);
    return feishuToken.length() > 0;
}

// ---------------- 飞书：把一条记录追加进知识库文档（顶部）----------------
bool feishuSaveNote(const String& text) {
    if (!feishuEnsureToken()) return false;
    String url = String("https://open.feishu.cn/open-apis/docx/v1/documents/") +
                 FEISHU_DOC_ID + "/blocks/" + FEISHU_DOC_ID + "/children";
    JsonDocument req;
    req["index"] = 0;  // 0 = 追加到文档最前（最新在上）
    JsonObject blk = req["children"].to<JsonArray>().add<JsonObject>();
    blk["block_type"] = 2;  // 文本段落
    JsonObject tr = blk["text"]["elements"].to<JsonArray>().add<JsonObject>();
    tr["text_run"]["content"] = text;
    String body, out;
    serializeJson(req, body);
    int code = httpsPOST(url, String("Bearer ") + feishuToken, body, out);
    if (code == 401) {  // token 失效，刷新重试一次
        feishuToken = "";
        if (!feishuEnsureToken()) return false;
        code = httpsPOST(url, String("Bearer ") + feishuToken, body, out);
    }
    if (code != 200) { lastReply = "飞书写入 HTTP" + String(code); return false; }
    JsonDocument d;
    if (deserializeJson(d, out)) { lastReply = "飞书解析失败"; return false; }
    if ((int)(d["code"] | -1) != 0) { lastReply = String("飞书:") + (const char*)(d["msg"] | "err"); return false; }
    return true;
}

// ---------------- DeepSeek ----------------
String askAI(const String& q) {
    JsonDocument req;
    req["model"] = DEEPSEEK_MODEL;
    req["stream"] = false;
    JsonArray msgs = req["messages"].to<JsonArray>();
    { JsonObject m = msgs.add<JsonObject>(); m["role"] = "system"; m["content"] = AI_SYSTEM; }
    { JsonObject m = msgs.add<JsonObject>(); m["role"] = "user"; m["content"] = q; }
    String body, out;
    serializeJson(req, body);
    int code = httpsPOST("https://api.deepseek.com/v1/chat/completions",
                         String("Bearer ") + DEEPSEEK_KEY, body, out);
    if (code != 200) return "[AI HTTP" + String(code) + "] " + out.substring(0, 80);
    JsonDocument d;
    if (deserializeJson(d, out)) return "[AI 解析失败]";
    const char* c = d["choices"][0]["message"]["content"];
    return c ? String(c) : "[AI 无回复]";
}

// ---------------- 提交 ----------------
void submit() {
    String q = inputBuf;
    inputBuf = "";
    q.trim();
    if (q.length() == 0) return;

    String ts = nowStamp();
    String pre = ts.length() ? ("[" + ts + "] ") : "";

    if (q.startsWith("/")) {  // ===== AI 模式 =====
        String ask = q.substring(1);
        ask.trim();
        if (ask.length() == 0) return;
        lastUser = "AI> " + ask;
        setReply("思考中…", C_AI);
        String ans = askAI(ask);
        setReply(ans, C_AI);
        feishuSaveNote(pre + "[AI] " + ask + " => " + ans);  // 同时存档
    } else {                  // ===== 记录模式 =====
        lastUser = "记> " + q;
        setReply("保存中…", C_AI);
        bool ok = feishuSaveNote(pre + q);
        if (ok) setReply("已记录到飞书 √", C_OK);
        else setReply("保存失败: " + lastReply, C_ERR);
    }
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
        delay(800);
        feishuEnsureToken();  // 预取 token + 预热 TLS/DNS
        setReply("就绪。打字=记录，/开头=问AI", C_OK);
    } else {
        setReply("WiFi 连接失败，检查 config.h", C_ERR);
    }
}

void loop() {
    // 只扫键盘（不调 M5.update，避免其电源/ADC 轮询干扰 WiFi）
    M5Cardputer.Keyboard.updateKeyList();
    M5Cardputer.Keyboard.updateKeysState();
    if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
        auto st = M5Cardputer.Keyboard.keysState();
        bool changed = false;
        for (auto c : st.word) { inputBuf += c; changed = true; }
        if (st.del && inputBuf.length() > 0) { inputBuf.remove(inputBuf.length() - 1); changed = true; }
        if (st.enter) { submit(); return; }
        if (changed) drawInput();
    }
    delay(10);
}
