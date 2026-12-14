#include "utils/SysConfig.h"
#include "Global.h"

SysConfig sysConfig;

void sysConfigRefresh() {
    // e = false: отсутствие ключа или пустые настройки здесь не ошибка, действуют значения по умолчанию
    sysConfig.timezone = jsonReadInt(settingsFlashJson, F("timezone"), false);
    sysConfig.log = jsonReadInt(settingsFlashJson, F("log"), false);
    sysConfig.serialLog = jsonReadInt(settingsFlashJson, F("serlog"), false);
    sysConfig.udps = jsonReadInt(settingsFlashJson, F("udps"), false);
    sysConfig.mqttin = jsonReadBool(settingsFlashJson, F("mqttin"), false);
    sysConfig.stat = jsonReadInt(settingsFlashJson, F("stat"), false) != 0;
}
