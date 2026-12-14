#pragma once
#include <Arduino.h>

// Часто используемые настройки из settings.json в готовом виде. Разбирать всю строку настроек
// при каждой записи в лог и каждую секунду дорого.
// После любого изменения settingsFlashJson нужно вызвать sysConfigRefresh()
struct SysConfig {
    int timezone = 0;
    int log = 0;          // показывать лог в веб-интерфейсе
    int serialLog = 0;    // лог в Serial: 0 - всё, 1 - только ошибки, 2 - ничего
    int udps = 0;         // автопоиск устройств
    bool mqttin = false;  // прием событий с других устройств
    bool stat = false;    // отправка статистики на iotmanager.org
};

extern SysConfig sysConfig;
void sysConfigRefresh();
