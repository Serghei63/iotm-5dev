#include "utils/SafeStart.h"
#include "Global.h"
#include "NTP.h"
#include "WsServer.h"

#if defined(ESP8266) || defined(ESP32)
#define HAS_RTC_MEMORY
#endif

#ifdef HAS_RTC_MEMORY
#include <sys/time.h>
#ifdef ESP8266
#include <Ticker.h>
#else
#include <esp_task_wdt.h>
#endif

#define RTC_MAGIC 0x496F5402UL
#define RTC_OFFSET 64  // в словах по 4 байта. Первые 32 слова занимает загрузчик при обновлении прошивки

enum RtcFlag : uint32_t {
    RTC_PLANNED = 1,  // перезагрузка по команде
    RTC_RETRY = 2,    // безопасный запуск закончился, пробуем обычный. Первый же сбой вернёт безопасный
    RTC_WATCH = 4     // основной цикл остановился, плату перезагрузил сторож
};

struct RtcRecord {
    uint32_t magic;
    uint32_t failures;  // сколько запусков подряд закончились сбоем
    uint32_t flags;
    uint32_t time;  // время, 0 - неизвестно
    uint32_t check;
};

#ifdef ESP32
RTC_NOINIT_ATTR static RtcRecord rtcMemory;
#endif

static RtcRecord record;
static bool safeMode = false;
static bool startedWell = false;
static unsigned long workingSince = 0;
static bool clockRestored = false;
static bool restartedByWatch = false;

static uint32_t recordCheck(const RtcRecord& r) {
    return hashFNV1a((const char*)&r, sizeof(r) - sizeof(r.check));
}

static void saveRecord() {
    record.magic = RTC_MAGIC;
    record.check = recordCheck(record);
#ifdef ESP8266
    ESP.rtcUserMemoryWrite(RTC_OFFSET, (uint32_t*)&record, sizeof(record));
#else
    rtcMemory = record;
#endif
}

static bool loadRecord() {
#ifdef ESP8266
    if (!ESP.rtcUserMemoryRead(RTC_OFFSET, (uint32_t*)&record, sizeof(record))) return false;
#else
    record = rtcMemory;
#endif
    return record.magic == RTC_MAGIC && record.check == recordCheck(record);
}

// Включение питания, кнопка Reset и выход из сна - не сбои
static bool startedAfterFailure() {
#ifdef ESP8266
    uint32_t reason = ESP.getResetInfoPtr()->reason;
    return reason != REASON_DEFAULT_RST && reason != REASON_EXT_SYS_RST && reason != REASON_DEEP_SLEEP_AWAKE;
#else
    esp_reset_reason_t reason = esp_reset_reason();
    return reason == ESP_RST_SW || reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT;
#endif
}

#ifdef ESP8266
// Ядро перезагружает плату, только если программа не отдаёт управление системе. Цикл, который ждёт ответа и при этом
// вызывает yield(), может ждать вечно, а реле в это время никто не управляет
#define LOOP_WATCH_STEP_S 10
static Ticker loopWatch;
static volatile uint8_t loopSilent = 0;

static void onLoopWatch() {
    if (++loopSilent < LOOP_WATCH_S / LOOP_WATCH_STEP_S) return;
    record.flags = RTC_WATCH;
    saveRecord();
    ESP.restart();
}
#endif

void safeStartInit() {
    if (!loadRecord()) memset(&record, 0, sizeof(record));
    uint32_t flags = record.flags;
    restartedByWatch = flags & RTC_WATCH;
    if (flags & RTC_RETRY) {
        record.failures = SAFE_START_FAILURES - 1;
    } else if ((flags & RTC_PLANNED) || !startedAfterFailure()) {
        record.failures = 0;
    } else {
        record.failures++;
    }
    record.flags = 0;
    safeMode = record.failures >= SAFE_START_FAILURES;
    if (record.time > MIN_DATETIME) {
        timeval tv{(time_t)record.time + 1, 0};
        settimeofday(&tv, nullptr);
        clockRestored = true;
    }
    saveRecord();
#ifdef ESP8266
    loopWatch.attach(LOOP_WATCH_STEP_S, onLoopWatch);
#endif
    if (safeMode) SerialPrint("E", F("CORE"), F("SAFE START: configuration and scenario are not loaded"));
}

bool safeStartActive() { return safeMode; }

static unsigned long usedAt = 0;
void safeStartInUse() { usedAt = millis(); }

void safeStartConfigured() {
    // если новая конфигурация тоже роняет плату, счётчик сбоев продолжит расти с прежнего значения
    if (safeMode) jsonWriteInt(errorsHeapJson, F("safe"), 0);
    safeMode = false;
    startedWell = false;
    workingSince = millis();
}

void longWork() {
#ifdef ESP8266
    loopSilent = 0;
#elif !defined(esp32c6_4mb) && !defined(esp32c6_8mb)
    esp_task_wdt_reset();
#endif
}

void safeStartLoop() {
#ifdef ESP8266
    loopSilent = 0;
#endif
    static unsigned long last = 0;
    unsigned long now = millis();
    if (now - last < 1000) return;
    last = now;

    record.time = isTimeSynch ? getSystemTime() : 0;
    if (!safeMode && !startedWell && now - workingSince >= SAFE_START_OK_MS) {
        startedWell = true;
        record.failures = 0;
    }
    saveRecord();

    if (safeMode && now >= SAFE_START_RETRY_MS && ((!getNumWSClients() && now - usedAt >= SAFE_START_RETRY_MS / 2) || now >= SAFE_START_RETRY_MAX_MS)) {
        record.flags = RTC_RETRY;
        saveRecord();
        ESP.restart();
    }
}

void safeStartSleep(uint32_t seconds) {
    record.time = isTimeSynch ? getSystemTime() + seconds : 0;
    record.flags = RTC_PLANNED;
    saveRecord();
}

void plannedRestart() {
    record.time = isTimeSynch ? getSystemTime() : 0;
    record.flags = RTC_PLANNED;
    saveRecord();
    ESP.restart();
}

bool timeRestored() { return clockRestored; }

// В безопасном режиме конфигурация не загружается, и выходами никто не управляет: вентилятор конденсатора стоял бы.
// Настройка safePins вида "12=1, 13=0" задаёт уровни выводов на это время. Например, 12=1 держит открытым
// оптосимистор вентилятора, то есть полная скорость
void safeStartOutputs() {
    String list = jsonReadStr(settingsFlashJson, F("safePins"));
    list.replace(';', ',');
    list.replace(' ', ',');
    int from = 0;
    while (from < (int)list.length()) {
        int to = list.indexOf(',', from);
        if (to < 0) to = list.length();
        String one = list.substring(from, to);
        from = to + 1;
        int eq = one.indexOf('=');
        if (eq <= 0) continue;
        int pin = one.substring(0, eq).toInt();
        int level = one.substring(eq + 1).toInt() ? HIGH : LOW;
#ifdef ESP8266
        bool ok = pin >= 0 && pin <= 16 && (pin < 6 || pin > 11);  // 6-11 - выводы flash
#else
        bool ok = pin >= 0 && pin < 40 && (pin < 6 || pin > 11);
#endif
        if (!ok) {
            SerialPrint("E", F("SafeStart"), String(F("safePins: вывод ")) + pin + F(" нельзя использовать"));
            continue;
        }
        digitalWrite(pin, level);  // уровень до включения выхода, чтобы не было короткого импульса
        pinMode(pin, OUTPUT);
        digitalWrite(pin, level);
        SerialPrint("I", F("SafeStart"), String(F("вывод ")) + pin + F(" = ") + (level == HIGH ? 1 : 0));
    }
}

String restartReason() {
    if (restartedByWatch) return String(F("сторож: основной цикл остановился на ")) + String(LOOP_WATCH_S) + F(" с");
    return ESP_getResetReason();
}

#else  // платы без такой памяти
void safeStartInit() {}
bool safeStartActive() { return false; }
void safeStartConfigured() {}
void safeStartInUse() {}
void safeStartLoop() {}
void safeStartSleep(uint32_t seconds) {}
void longWork() {}
void plannedRestart() { ESP.restart(); }
bool timeRestored() { return false; }
String restartReason() { return ESP_getResetReason(); }
void safeStartOutputs() {}
#endif
