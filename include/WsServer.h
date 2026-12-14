#pragma once
#include "Global.h"
#include "utils/WiFiUtils.h"
#include "DeviceList.h"
#include "ESPConfiguration.h"
#include "UpgradeFirm.h"

#ifdef STANDARD_WEB_SOCKETS
extern void standWebSocketsInit();
extern void wsCheckClients();
extern void webSocketEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length);
extern void reconfigureIfAsked();
#ifdef ESP32
extern void hexdump(const void* mem, uint32_t len, uint8_t cols);
#endif
#endif

void publishStatusWs(const String& topic, const String& data);
void publishJsonWs(const String& topic, String& json);
void periodicWsSend();

// src/WsSender.cpp
void wsSenderReset(uint8_t num);
void wsSendPing(uint8_t num);
void wsSendLoop();                             // отправка очередей, вызывается каждый проход loop()
void wsFileChanging(const String& path);       // файл сейчас изменится: остаток, который отправляется странице, уйдёт сразу
void sendTextToWs(uint8_t num, const __FlashStringHelper* text);
void sendAllParams(uint8_t num);
void sendCharsToWs(const char* header, const char* payload, size_t plen, int client_id);
void sendFileToWsByFrames(const String& filename, const String& header, const String& json, int client_id, size_t frameSize);
void sendStringToWs(const String& header, String& payload, int client_id);
void disconnectWSClient(uint8_t client_id);
void sendDeviceList(uint8_t num);
int getNumWSClients();