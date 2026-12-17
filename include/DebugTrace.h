#pragma once

#include "Global.h"

#if defined(ESP32) && !defined(esp32c3m_4mb) && !defined(esp32c6_4mb) && !defined(esp32c6_8mb)
#ifndef RESTART_DEBUG_INFO
#define RESTART_DEBUG_INFO
#endif
#endif

#if defined(RESTART_DEBUG_INFO)
#define CONFIG_RESTART_DEBUG_STACK_DEPTH 15

typedef struct {
  size_t heap_total;
  size_t heap_free;
  size_t heap_free_min;
  time_t heap_min_time;
  uint32_t backtrace[CONFIG_RESTART_DEBUG_STACK_DEPTH];
} re_restart_debug_t;

extern __NOINIT_ATTR int8_t bootloop_panic_count;

void IRAM_ATTR debugUpdate();
re_restart_debug_t debugGet(bool clearAfterRead = true);
#endif // RESTART_DEBUG_INFO

#ifdef __INTELLISENSE__
void __real_esp_panic_handler(void*);
#else
extern "C" void __real_esp_panic_handler(void*) __attribute__((weak));
#endif

void printDebugTrace();
void sendDebugTraceAndFreeMemory(bool postMsg);

void startWatchDog();
void verifyFirmware();
