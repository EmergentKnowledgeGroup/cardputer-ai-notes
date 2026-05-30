#pragma once
// ============================================================
//  把本文件复制为 config.h 再填入你的信息（config.h 不会进 git）
//  cp include/config.example.h include/config.h
// ============================================================

// ---- WiFi（注意：ESP32 只支持 2.4GHz，填 2.4G 的那个）----
#define WIFI_SSID   "你的WiFi名称_2.4G"
#define WIFI_PASS   "你的WiFi密码"

// ---- 大模型后端（任意 OpenAI 兼容接口）----
// USE_TLS: 1 = https（云端，如 DeepSeek/OpenAI）；0 = http（局域网，如本机 Ollama）
#define USE_TLS     1
#define API_HOST    "api.deepseek.com"     // 只填域名/IP，别带 https://
#define API_PORT    443                    // https=443；本地 Ollama=11434
#define API_PATH    "/v1/chat/completions"
#define API_KEY     "sk-你的key"            // Ollama 随便填 "ollama"
#define API_MODEL   "deepseek-chat"        // 例：gpt-4o-mini / deepseek-chat / qwen2.5:3b

// 常用预设（取消注释其一即可）：
//   DeepSeek : HOST="api.deepseek.com"  PORT=443  KEY="sk-..."  MODEL="deepseek-chat"  USE_TLS=1
//   OpenAI   : HOST="api.openai.com"    PORT=443  KEY="sk-..."  MODEL="gpt-4o-mini"    USE_TLS=1
//   Moonshot : HOST="api.moonshot.cn"   PORT=443  KEY="sk-..."  MODEL="moonshot-v1-8k" USE_TLS=1
//   本地Ollama: HOST="192.168.x.x"      PORT=11434 KEY="ollama" MODEL="qwen2.5:3b"     USE_TLS=0
