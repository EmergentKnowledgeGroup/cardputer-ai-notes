/**
 * 飞书探针 v3：精确复现「取 tenant_access_token」这一步，打印真实返回码与错误。
 * 同时测 deepseek 作对照。结果打印到串口和屏幕。
 */
#include <M5Cardputer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "config.h"

WiFiClientSecure tls;

void scr(const String& s, uint16_t col, int y) {
    auto& d = M5Cardputer.Display;
    d.setCursor(2, y);
    d.setTextColor(col, TFT_BLACK);
    d.print(s.substring(0, 38));
}

int httpsPOST(const String& url, const String& body, String& out) {
    tls.stop();
    tls.setInsecure();
    tls.setTimeout(10);
    HTTPClient http;
    http.setConnectTimeout(8000);
    http.setTimeout(15000);
    http.setReuse(false);
    if (!http.begin(tls, url)) { tls.stop(); return -100; }
    http.addHeader("Content-Type", "application/json");
    int code = http.POST(body);
    out = (code > 0) ? http.getString() : http.errorToString(code);
    http.end();
    tls.stop();
    return code;
}

void setup() {
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);
    M5Cardputer.Display.setRotation(1);
    M5Cardputer.Display.setTextFont(&fonts::Font0);
    M5Cardputer.Display.setTextSize(1);
    M5Cardputer.Display.fillScreen(TFT_BLACK);
    Serial.begin(115200);
    delay(500);
    Serial.println("\n\n==== FEISHU PROBE v3 ====");

    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) delay(300);
    if (WiFi.status() != WL_CONNECTED) { scr("WiFi FAIL", TFT_RED, 2); Serial.println("WiFi FAIL"); return; }
    Serial.printf("WiFi OK %s heap=%u\n", WiFi.localIP().toString().c_str(), ESP.getFreeHeap());
    scr("WiFi OK " + WiFi.localIP().toString(), TFT_GREEN, 2);

    // 飞书取 token（与主程序完全一致）
    String out;
    String body = String("{\"app_id\":\"") + FEISHU_APP_ID + "\",\"app_secret\":\"" + FEISHU_APP_SECRET + "\"}";
    unsigned long a = millis();
    int code = httpsPOST("https://open.feishu.cn/open-apis/auth/v3/tenant_access_token/internal", body, out);
    Serial.printf("[feishu] code=%d %lums heap=%u\n  out=%s\n", code, millis() - a, ESP.getFreeHeap(), out.c_str());
    scr("feishu code=" + String(code) + " " + String(millis() - a) + "ms", code > 0 ? TFT_GREEN : TFT_RED, 22);
    scr(out.substring(0, 38), TFT_WHITE, 38);
    scr(out.substring(38, 76), TFT_WHITE, 52);

    // deepseek 对照
    String o2;
    a = millis();
    int c2 = httpsPOST("https://api.deepseek.com/v1/chat/completions",
                       "{\"model\":\"deepseek-chat\",\"messages\":[{\"role\":\"user\",\"content\":\"hi\"}],\"max_tokens\":3}", o2);
    Serial.printf("[deepseek] code=%d  out=%s\n", c2, o2.substring(0, 120).c_str());
    scr("deepseek code=" + String(c2), c2 > 0 ? TFT_GREEN : TFT_RED, 74);
    Serial.println("==== DONE ====");
}

void loop() { delay(1000); }
