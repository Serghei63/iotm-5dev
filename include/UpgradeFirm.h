#pragma once
#include "Global.h"
// #include "Upgrade.h"
#ifdef ESP8266
// #include "ESP8266.h"
#elif ESP32
#include <HTTPUpdate.h>
#endif

struct updateFirm {
    String settingsFlashJson;
    String configJson;
    String layoutJson;
    String scenarioTxt;
    String valuesJson;
    String dashJson;
    String chartsData;
    // признаки того, что файл полностью прочитан в память
    bool settingsLoaded = false;
    bool configLoaded = false;
    bool layoutLoaded = false;
    bool scenarioLoaded = false;
    bool valuesLoaded = false;
    bool dashLoaded = false;
};

extern void upgradeInit();
extern void getLastVersion();
extern void upgrade_firmware(int type, String path);
extern bool upgradeFS(String path);
extern bool upgradeBuild(String path);
extern void restartEsp();

// Приём firmware.bin или littlefs.bin файлом через веб-сервер
extern void fileUpdateBegin(size_t size, const String& md5);
extern void fileUpdateWrite(uint8_t* data, size_t size);
extern String fileUpdateEnd(bool aborted);  // возвращает текст ошибки. Пустая строка - всё записано, можно перезагружаться

extern const String getBinPath();
extern bool putUserDataToRam();
extern void saveUserDataToFlash();
extern void saveUpdeteStatus(String key, int val);