#include "ESPConfiguration.h"
#include "classes/IoTGpio.h"
//#include "classes/IoTDiscovery.h"

extern IoTGpio IoTgpio;

std::list<IoTItem*> IoTItems;
void* getAPI(String subtype, String params);

// Следующий элемент массива конфигурации: объект от { до парной }. Скобки внутри строк не считаются: раньше
// элемент обрезался на первой }, и если она была в описании или шаблоне сообщения, элемент выпадал с ошибкой
static bool nextConfigElement(File& file, String& out) {
    out = "";
    int c;
    do {
        c = file.read();
        if (c < 0 || c == ']') return false;
    } while (c != '{');
    out.reserve(256);
    int depth = 0;
    bool inString = false, escaped = false;
    while (c >= 0) {
        out += (char)c;
        if (inString) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') inString = false;
        } else if (c == '"') {
            inString = true;
        } else if (c == '{') {
            depth++;
        } else if (c == '}' && --depth == 0) {
            return true;
        }
        c = file.read();
    }
    return false;  // файл оборвался посреди элемента
}

void configure(String path) {
    File file = seekFile(path);
    if (!file) {
        SerialPrint(F("E"), F("FS"), F("configure file open error"));
        return;
    }
    file.setTimeout(0);  // данные файла доступны сразу, иначе в конце файла find() ждёт 1 секунду
    file.find("[");
    String jsonArrayElement;
    while (nextConfigElement(file, jsonArrayElement)) {
        {
            IoTItem* myIoTItem;
            String subtype;
            if (!jsonRead(jsonArrayElement, F("subtype"), subtype)) {  //если нет такого ключа в представленном json или он не валидный
                SerialPrint(F("E"), F("Config"), String(F("json error ")) + subtype);
                continue;
            } else {
                //(IoTItem*) - getAPI вернула ссылку, что бы ее привести к классу IoTItem используем
                myIoTItem = (IoTItem*)getAPI(subtype, jsonArrayElement);
                if (!myIoTItem) {
                    // прошивку собирают в Configurator с выбранными модулями: элемент без своего модуля раньше пропадал молча
                    String id;
                    jsonRead(jsonArrayElement, F("id"), id, false);
                    SerialPrint(F("E"), F("Config"), String(F("модуля ")) + subtype + F(" нет в этой прошивке, элемент ") + id + F(" не создан"));
                }
                if (myIoTItem) {
                    void* driver;
                    // пробуем спросить драйвер GPIO
                    if (driver = myIoTItem->getGpioDriver()) IoTgpio.regDriver((IoTGpio*)driver);
#ifdef mod_RtcDriver
                    // пробуем спросить драйвер RTC
                    if (driver = myIoTItem->getRtcDriver()) rtcItem = (IoTItem*)driver;
#endif
                    // пробуем спросить драйвер CAM
                    //if (driver = myIoTItem->getCAMDriver()) camItem = (IoTItem*)driver;
                    // пробуем спросить драйвер Benchmark
                    if (driver = myIoTItem->getBenchmarkTask()) benchTaskItem = ((IoTBench*)driver);
                    if (driver = myIoTItem->getBenchmarkLoad()) benchLoadItem = ((IoTBench*)driver);
                    // пробуем спросить драйвер для интеграций
                    if (driver = myIoTItem->getHOMEdDiscovery()) HOMEdDiscovery = ((IoTDiscovery*)driver);
                    if (driver = myIoTItem->getHADiscovery()) HADiscovery = ((IoTDiscovery*)driver);
                    // пробуем спросить драйвер Telegram_v2
                    if (driver = myIoTItem->getTlgrmDriver()) tlgrmItem = (IoTItem*)driver;
                    IoTItems.push_back(myIoTItem);
                }
            }
        }
    }
    file.close();
    SerialPrint("i", "Config", F("Configured"));
    pruneValues();
/*      
#ifdef ESP32
  if(HOMEdDiscovery)
        HOMEdDiscovery->mqttSubscribeDiscovery();
    if(HADiscovery)
        HADiscovery->mqttSubscribeDiscovery();
        // оттправляем все статусы
    if(HOMEdDiscovery || HADiscovery)
    {
        for (std::list<IoTItem *>::iterator it = IoTItems.begin(); it != IoTItems.end(); ++it)
        {
            if ((*it)->iAmLocal)
            {
                publishStatusMqtt((*it)->getID(), (*it)->getValue());
                (*it)->onMqttWsAppConnectEvent();
            }
        }
    }
#endif
*/
}

void clearConfigure() {
    Serial.printf_P(PSTR("Start clearing config\n"));
#ifdef mod_RtcDriver
    rtcItem = nullptr;
#endif
    //camItem = nullptr;
    tlgrmItem = nullptr;
    IoTgpio.clearDrivers();
    for (std::list<IoTItem*>::iterator it = IoTItems.begin(); it != IoTItems.end(); ++it) {
        Serial.printf_P(PSTR("Start delete iotitem %s \n"), (*it)->getID().c_str());
        if (*it) delete *it;
    }
    IoTItems.clear();
#ifdef LIBRETINY
    valuesFlashJson.remove(0, valuesFlashJson.length());
#else
    valuesFlashJson.clear();
#endif
    benchTaskItem = nullptr; 
    benchLoadItem = nullptr; 
    HOMEdDiscovery = nullptr;
    HADiscovery = nullptr;
}