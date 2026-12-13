#include "UpgradeFirm.h"

updateFirm update;

void upgrade_firmware(int type, String path) {
    if (path == ""){
        path = getBinPath();   
    }
    bool userDataReady = putUserDataToRam();
    // сбросим файл статуса последнего обновления
    writeFile("ota.json", "{}");

    // обновление FS стирает файлы пользователя, без их полной копии в памяти начинать нельзя
    if (type != 1 && !userDataReady) {
        SerialPrint("E", F("Update"), F("FS update canceled: user files do not fit in RAM"));
        saveUpdeteStatus("fs", UPDATE_FAILED);
        HTTP.send(200, "text/html; charset=UTF-8", "<html><body>Обновление отменено: не хватает памяти для сохранения конфигурации.<br>Update canceled: not enough memory to keep configuration.<br><a href='/'>Home</a></body></html>");
        return;
    }

    // only build
    if (type == 1) {
        if (upgradeBuild(path)) {
            saveUserDataToFlash();
            restartEsp();
        }
    }

    // only littlefs
    else if (type == 2) {
        if (upgradeFS(path)) {
            saveUserDataToFlash();
            restartEsp();
        }
    }

    // littlefs and build
    else if (type == 3) {
        if (upgradeFS(path)) {
            saveUserDataToFlash();
            if (upgradeBuild(path)) {
                restartEsp();
            }
        }
    }
}

bool upgradeFS(String path) {
    bool ret = false;
#ifndef LIBRETINY   
    WiFiClient wifiClient;
    SerialPrint("!!!", F("Update"), "Start upgrade FS... " + path);

    if (path == "") {
        SerialPrint("E", F("Update"), F("FS Path error"));
        saveUpdeteStatus("fs", PATH_ERROR);
        return ret;
    } 
#ifdef ESP8266
    ESPhttpUpdate.rebootOnUpdate(false);
    t_httpUpdate_return retFS = ESPhttpUpdate.updateFS(wifiClient, path + "/littlefs.bin");
#endif
#ifdef ESP32
    httpUpdate.rebootOnUpdate(false);
    // обновляем little fs с помощью метода обновления spiffs!!!!
    HTTPUpdateResult retFS = httpUpdate.updateSpiffs(wifiClient, path + "/littlefs.bin");
#endif

    // если FS обновилась успешно
    if (retFS == HTTP_UPDATE_OK) {
        SerialPrint("!!!", F("Update"), F("FS upgrade done!"));
        // образ FS на флеше заменён, поэтому перемонтируем: запись по старым данным о блоках повредит новую FS
        FileFS.end();
        FileFS.begin();
        //HTTP.send(200, "text/plain", "FS upgrade done!");
        saveUpdeteStatus("fs", UPDATE_COMPLETED);
        ret = true;
    } else {
        saveUpdeteStatus("fs", UPDATE_FAILED);
        if (retFS == HTTP_UPDATE_FAILED) {
            SerialPrint("E", F("Update"), "HTTP_UPDATE_FAILED");
            String page = "<html><body>Ошибка обновления FS!<br>FS Update failed!<br><a href='/'>Home</a></body></html>";
            HTTP.send(200, "text/html; charset=UTF-8", page);
        } else if (retFS == HTTP_UPDATE_NO_UPDATES) {
            SerialPrint("E", F("Update"), "HTTP_UPDATE_NO_UPDATES! DELETE /localota !!!");
            //HTTP.send(200, "text/plain", "NO_UPDATES");
        }
    }
#endif    
    return ret;
}

bool upgradeBuild(String path) {
    bool ret = false;
#ifndef LIBRETINY     
    WiFiClient wifiClient;
    SerialPrint("!!!", F("Update"), "Start upgrade BUILD... " + path);

    if (path == "") {
        SerialPrint("E", F("Update"), F("Build Path error"));
        saveUpdeteStatus("build", PATH_ERROR);
        return ret;
    } 
#if defined(esp8266_4mb) || defined(esp8266_16mb) || defined(esp8266_1mb) || defined(esp8266_1mb_ota) || defined(esp8266_2mb) || defined(esp8266_2mb_ota)
    ESPhttpUpdate.rebootOnUpdate(false);
    t_httpUpdate_return retBuild = ESPhttpUpdate.update(wifiClient, path + "/firmware.bin");
#endif
#ifdef ESP32
    httpUpdate.rebootOnUpdate(false);
    HTTPUpdateResult retBuild = httpUpdate.update(wifiClient, path + "/firmware.bin");
#endif

    // если BUILD обновился успешно
    if (retBuild == HTTP_UPDATE_OK) {
        SerialPrint("!!!", F("Update"), F("BUILD upgrade done!"));
        String page = "<html><body>Обновление BUILD выполнено!<br>Build upgrade done!<br><a href='/'>Home</a></body></html>";
        HTTP.send(200, "text/html; charset=UTF-8", page);
        saveUpdeteStatus("build", UPDATE_COMPLETED);
        ret = true;
    } else {
        saveUpdeteStatus("build", UPDATE_FAILED);
        if (retBuild == HTTP_UPDATE_FAILED) {
            SerialPrint("E", F("Update"), "HTTP_UPDATE_FAILED");
            String page = "<html><body>Ошибка обновления прошивки!<br>Firmware update failed!<br><a href='/'>Home</a></body></html>";
            HTTP.send(200, "text/html; charset=UTF-8", page);
        } else if (retBuild == HTTP_UPDATE_NO_UPDATES) {
            SerialPrint("E", F("Update"), "HTTP_UPDATE_NO_UPDATES");
            String page = "<html><body>Нет обновлений!<br>No updates!<br><a href='/'>Home</a></body></html>";
            HTTP.send(200, "text/html; charset=UTF-8", page);
        }
    }
#endif    
    return ret;
}

void restartEsp() {
    Serial.println(F("Restart ESP...."));
    delay(1000);
    ESP.restart();
}

//теперь путь к обнавленю прошивки мы получаем из веб интерфейса
const String getBinPath() {
    String path = "error";
    int targetVersion = 400; //HACKFUCK local OTA version in PrepareServer.py
    String serverip;
    if (jsonRead(errorsHeapJson, F("chver"), targetVersion)) {
          if (targetVersion >= 400)
        {
            if (jsonRead(settingsFlashJson, F("serverip"), serverip))
            {
                if (serverip != "")
                {
                    path = jsonReadStr(settingsFlashJson, F("serverip")) + "/iotm/" + String(FIRMWARE_NAME) + "/" + String(targetVersion) + "/" ;
                }
            }
        }
    }
    else if (targetVersion >= 400) 
        {
            if (jsonRead(settingsFlashJson, F("serverlocal"), serverip)) {
                if (serverip != "") 
                {
                    path = jsonReadStr(settingsFlashJson, F("serverlocal")) + "/iotm/" + String(FIRMWARE_NAME) + "/" + String(targetVersion) + "/";
                }
            }
        }


    SerialPrint("i", F("Update"), "server local: " + path);
    return path;
}

// Читает файл целиком. loaded = true только если содержимое в памяти полностью совпадает по размеру с файлом.
// Возвращает false, если файл есть, но прочитать его целиком не удалось (не хватило памяти)
static bool loadUserFile(const String& filename, String& content, bool& loaded) {
    content = "";
    loaded = false;
    String path = filepath(filename);
    if (!FileFS.exists(path)) return true;  // сохранять нечего
    auto file = FileFS.open(path, FILE_READ);
    if (!file) return false;
    size_t size = file.size();
    content = file.readString();
    file.close();
    loaded = content.length() == size;
    if (!loaded) {
        SerialPrint("E", F("Update"), "file not loaded to RAM: " + path);
        content = "";
    }
    return loaded;
}

// https://t.me/IoTmanager/128814/164752 - убрал ограничение
bool putUserDataToRam() {
    saveValuesNow();  // в файле должны быть последние значения элементов
    bool ok = loadUserFile("config.json", update.configJson, update.configLoaded);
    ok = loadUserFile("settings.json", update.settingsFlashJson, update.settingsLoaded) && ok;
    ok = loadUserFile("layout.json", update.layoutJson, update.layoutLoaded) && ok;
    ok = loadUserFile("scenario.txt", update.scenarioTxt, update.scenarioLoaded) && ok;
    ok = loadUserFile("values.json", update.valuesJson, update.valuesLoaded) && ok;
    ok = loadUserFile("dash.json", update.dashJson, update.dashLoaded) && ok;
    // update.chartsData = createDataBaseSting();
    return ok;
}

// записываем только то, что было полностью прочитано
void saveUserDataToFlash() {
    if (update.configLoaded) writeFile("/config.json", update.configJson);
    if (update.settingsLoaded) writeFile("/settings.json", update.settingsFlashJson);
    if (update.layoutLoaded) writeFile("/layout.json", update.layoutJson);
    if (update.scenarioLoaded) writeFile("/scenario.txt", update.scenarioTxt);
    if (update.valuesLoaded) writeFile("/values.json", update.valuesJson);
    if (update.dashLoaded) writeFile("/dash.json", update.dashJson);
    // writeDataBaseSting(update.chartsData);
}

void saveUpdeteStatus(String key, int val) {
    const String path = "ota.json";
    String json = readFile(path, 1024);
    if (json == "failed") json = "{}";
    jsonWriteInt_(json, key, val);
    writeFile(path, json);
}