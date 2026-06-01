#pragma once
// ============================================================
//  复制为 config.h 再填入你的信息（config.h 不进 git）
//  cp include/config.example.h include/config.h
// ============================================================

// ---- WiFi（必须 2.4GHz，ESP32 不支持 5GHz）----
#define WIFI_SSID   "你的WiFi_2.4G"
#define WIFI_PASS   "你的WiFi密码"

// ---- DeepSeek（AI 处理，国内直连）----
#define DEEPSEEK_KEY    "sk-你的key"        // platform.deepseek.com
#define DEEPSEEK_MODEL  "deepseek-chat"

// ---- 飞书（记录 / 问答 存档到知识库文档）----
#define FEISHU_APP_ID      "cli_你的appid"   // open.feishu.cn 自建应用
#define FEISHU_APP_SECRET  "你的appsecret"   // 需开通 docx:document 权限并发布版本
#define FEISHU_DOC_ID      "你的文档token"   // 应用有写权限的 docx document_id

// ---- 语音识别：Mac 上的开源 whisper.cpp 服务（局域网）----
//  Mac 需运行 mac-stt/whisper_stt_server.py（见 README）
#define MAC_STT_HOST   "192.168.1.x"        // 跑 whisper 服务的 Mac 局域网 IP
#define MAC_STT_PORT   8090
