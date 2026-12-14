#pragma once
#include "Global.h"

#if defined (ESP8266) || defined(LIBRETINY)
// эта библиотека встроена в ядро
#include "ESPAsyncUDP.h"
#elif defined(ESP32)
#include "AsyncUDP.h"
#endif
#ifndef LIBRETINY
extern AsyncUDP asyncUdp;
#endif

extern const String getThisDevice();
extern void addThisDeviceToList();
extern void udpListningInit();
extern void  udpBroadcastInit();
extern void udpLoop();
extern void jsonMergeArrays(String& existJson, String& incJson);