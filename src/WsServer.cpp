#include "WsServer.h"
#include "classes/IoTScenario.h"
extern IoTScenario iotScen;

// авторизация веб-интерфейса, см. StandWebServer.cpp
extern String settingsFlashJson;
extern bool wsClientAuthenticated[WEBSOCKETS_CLIENT_MAX];
extern bool webAuthEnabled();
extern bool webCredsMatch(const String& user, const String& pass);
extern bool authTokenValid(const String& token);
void sendCharsToWs(const char* header, const char* payload, size_t plen, int client_id);

#ifdef STANDARD_WEB_SOCKETS
// сколько проверок подряд (раз в 3 секунды) клиент может не отвечать, прежде чем соединение будет закрыто
#define WS_ALIVE_CHECKS 3

static void wsClientAlive(uint8_t num) {
    if (num < WEBSOCKETS_CLIENT_MAX) ws_clients[num] = WS_ALIVE_CHECKS;
}

// Проверка соединений, вызывается раз в 3 секунды. Используется ping протокола WebSocket: на него отвечает сам браузер,
// даже если вкладка в фоне и таймеры страницы (команда /pi|) приторможены.
// Работает и в режиме точки доступа, иначе пропавшие клиенты занимают места до перезагрузки
void wsCheckClients() {
    for (uint8_t i = 0; i < WEBSOCKETS_CLIENT_MAX; i++) {
        if (!standWebSocket.clientIsConnected(i)) {
            ws_clients[i] = -1;
            continue;
        }
        if (ws_clients[i] < 0) wsClientAlive(i);  // соединение есть, но рукопожатие ещё не закончено
        if (ws_clients[i] == 0) {
            disconnectWSClient(i);
            ws_clients[i] = -1;
        } else {
            ws_clients[i]--;
            standWebSocket.sendPing(i);
        }
    }
}

void standWebSocketsInit() {
    standWebSocket.begin();
    standWebSocket.onEvent(webSocketEvent);
    SerialPrint("i", "WS", "WS server initialized");
    for (size_t i = 0; i < WEBSOCKETS_CLIENT_MAX; i++)
    {
        ws_clients[i] = -1;
    }
}

// JSON-экранирование строки в буфер dst (ёмкость cap). Возвращает длину результата без завершающего нуля;
// длина считается полностью даже если места не хватило (dst == nullptr - только подсчёт)
static size_t jsonEscapeInto(char* dst, size_t cap, const char* src) {
    size_t n = 0;
    for (; *src; src++) {
        char c = *src;
        char tmp[8];
        const char* rep = nullptr;
        if (c == '"') rep = "\\\"";
        else if (c == '\\') rep = "\\\\";
        else if (c == '\n') rep = "\\n";
        else if (c == '\r') rep = "\\r";
        else if (c == '\t') rep = "\\t";
        else if ((uint8_t)c < 0x20) {
            snprintf(tmp, sizeof(tmp), "\\u%04x", (unsigned)(uint8_t)c);
            rep = tmp;
        }
        size_t l = rep ? strlen(rep) : 1;
        if (dst && n + l <= cap) {
            if (rep) memcpy(dst + n, rep, l);
            else dst[n] = c;
        }
        n += l;
    }
    return n;
}

// Отправка одной пары {"id":"value"} отдельным сообщением "params".
// Короткие пары собираются в буфере на стеке, длинные - во временном буфере в куче. Большая строка со всеми значениями не создаётся.
static void sendParamPair(const String& id, const String& value, int num) {
    size_t li = jsonEscapeInto(nullptr, 0, id.c_str());
    size_t lv = jsonEscapeInto(nullptr, 0, value.c_str());
    size_t need = 2 + li + 3 + lv + 2;  // {"id":"value"}
    char small[96];
    char* buf = (need < sizeof(small)) ? small : (char*)malloc(need + 1);
    if (!buf) {
        SerialPrint("E", "WS", F("no memory for params"));
        return;
    }
    size_t p = 0;
    buf[p++] = '{';
    buf[p++] = '"';
    p += jsonEscapeInto(buf + p, li, id.c_str());
    buf[p++] = '"';
    buf[p++] = ':';
    buf[p++] = '"';
    p += jsonEscapeInto(buf + p, lv, value.c_str());
    buf[p++] = '"';
    buf[p++] = '}';
    buf[p] = 0;
    sendCharsToWs("params", buf, p, num);
    if (buf != small) free(buf);
}

// Значения всех элементов. Пары собираются в сообщения "params" до WS_PARAMS_SIZE байт:
// отдельный пакет на каждый элемент заметно замедляет открытие страницы
#define WS_PARAMS_SIZE 1000
static void sendAllParams(int num) {
    String buf;
    bool packed = buf.reserve(WS_PARAMS_SIZE + 8);  // если памяти нет, отправляем по одной паре
    for (std::list<IoTItem*>::iterator it = IoTItems.begin(); it != IoTItems.end(); ++it) {
        if (!(*it)->iAmLocal) continue;
        if ((*it)->getSubtype() == "Loging" || (*it)->getSubtype() == "LogingDaily") continue;
        String id = (*it)->getID();
        String value = (*it)->getValue();
        size_t need = jsonEscapeInto(nullptr, 0, id.c_str()) + jsonEscapeInto(nullptr, 0, value.c_str()) + 6;  // ,"id":"value"
        if (!packed || need > WS_PARAMS_SIZE) {
            sendParamPair(id, value, num);
            continue;
        }
        if (buf.length() && buf.length() + need > WS_PARAMS_SIZE) {
            buf += '}';
            sendCharsToWs("params", buf.c_str(), buf.length(), num);
            buf = "";
        }
        buf += buf.length() ? ',' : '{';
        jsonAppendString(buf, id);
        buf += ':';
        jsonAppendString(buf, value);
    }
    if (buf.length()) {
        buf += '}';
        sendCharsToWs("params", buf.c_str(), buf.length(), num);
    }
}

// клиенту разрешены защищённые команды: пароль не задан, либо это соединение прошло /auth|
static bool wsClientAllowed(uint8_t num) {
    if (!webAuthEnabled()) return true;
    return num < WEBSOCKETS_CLIENT_MAX && wsClientAuthenticated[num];
}

void webSocketEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
    switch (type) {
        case WStype_ERROR: {
            Serial.printf("[%u] Error!\n", num);
        } break;

        case WStype_DISCONNECTED: {
            if (num < WEBSOCKETS_CLIENT_MAX) {
                wsClientAuthenticated[num] = false;
                ws_clients[num] = -1;
            }
            Serial.printf("[%u] Disconnected!\n", num);
            standWebSocket.disconnect(num);
        } break;

        case WStype_CONNECTED: {
            if (num < WEBSOCKETS_CLIENT_MAX) wsClientAuthenticated[num] = false;
            wsClientAlive(num);  // иначе новому клиенту достанется счётчик прежнего и его сразу отключит
            // IPAddress ip = standWebSocket.remoteIP(num);
            SerialPrint("i", "WS " + String(num), "WS client connected");
            if (num >= 3) {
                SerialPrint("E", "WS", "Too many clients, connection closed!!!");
                jsonWriteInt(errorsHeapJson, "wse1", 1);
                standWebSocket.close();
                standWebSocketsInit();
            }
            // Serial.printf("[%u] Connected from %d.%d.%d.%d url: %s\n", num, ip[0],
            // ip[1], ip[2], ip[3], payload); standWebSocket.sendTXT(num,
            // "Connected");
        } break;

        case WStype_TEXT: {
            wsClientAlive(num);
            bool endOfHeaderFound = false;
            size_t maxAllowedHeaderSize = 15;  // максимальное количество символов заголовка
            size_t headerLenth = 0;
            String headerStr;
            for (size_t i = 0; i <= maxAllowedHeaderSize && i < length; i++) {  // у пустого сообщения payload == nullptr
                headerLenth++;
                char s = (char)payload[i];
                headerStr += s;
                if (s == '|') {
                    endOfHeaderFound = true;
                    break;
                }
            }
            if (!endOfHeaderFound) {
                SerialPrint("E", "WS " + String(num), "Package without header");
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса dashboard
            //----------------------------------------------------------------------//
            // Команды раздела "Управление" доступны без пароля, все остальные - только после входа
            bool openCmd = headerStr == "/pi|" || headerStr == "/tst|" || headerStr == "/|" ||
                           headerStr == "/params|" || headerStr == "/charts|" || headerStr == "/control|" ||
                           headerStr == "/devlist|" || headerStr == "/auth|";
            if (!openCmd && !wsClientAllowed(num)) {
                standWebSocket.sendTXT(num, "/authreq|");
                SerialPrint("E", "WS " + String(num), "Access denied: " + headerStr);
                break;
            }

            // Вход для WebSocket соединения: /auth|токен (токен выдаёт HTTP /login) или /auth|логин:пароль
            if (headerStr == "/auth|") {
                String credentials;
                writeUint8tToString(payload, length, headerLenth, credentials);
                bool ok = false;
                int colonIndex = credentials.indexOf(':');
                if (colonIndex != -1) {
                    ok = webCredsMatch(credentials.substring(0, colonIndex), credentials.substring(colonIndex + 1));
                } else {
                    ok = authTokenValid(credentials);
                }
                if (ok && num < WEBSOCKETS_CLIENT_MAX) {
                    wsClientAuthenticated[num] = true;
                    standWebSocket.sendTXT(num, "/authok|");
                    SerialPrint("i", "WS " + String(num), "WebSocket client authenticated");
                } else {
                    standWebSocket.sendTXT(num, "/authfail|");
                    SerialPrint("E", "WS " + String(num), "WebSocket authentication failed");
                }
            }

            if (headerStr == "/pi|") {
                standWebSocket.sendTXT(num, "/po|");
                Serial.printf("Ping client: %u\n", num);
            }
            // публикация всех виджетов
            if (headerStr == "/|") {
                sendFileToWsByFrames("/layout.json", "layout", "", num, WEB_SOCKETS_FRAME_SIZE);
            }

            if (headerStr == "/params|") {
                // публикация всех статус сообщений при подключении svelte приложения
                // значения уходят сообщениями примерно по 1 КБ, большая строка со всеми значениями не собирается
                sendAllParams(num);
                // сигнал приложению: все значения отправлены, можно запрашивать графики
                standWebSocket.sendTXT(num, "/parend|");

                // генерация события подключения в модулях
                for (std::list<IoTItem*>::iterator it = IoTItems.begin(); it != IoTItems.end(); ++it) {
                    if ((*it)->iAmLocal) (*it)->onMqttWsAppConnectEvent();
                }
            }

            // отвечаем на запрос графиков
            if (headerStr == "/charts|") {
                // обращение к логированию из ядра
                // отправка данных графиков только в выбранный сокет
                for (std::list<IoTItem*>::iterator it = IoTItems.begin(); it != IoTItems.end(); ++it) {
                    // сбрасываем даты графиков
                    //  if ((*it)->getID().endsWith("-date")) {
                    //     (*it)->setTodayDate();
                    // }
                    if ((*it)->getSubtype() == "Loging" || "LogingDaily") {
                        (*it)->setPublishDestination(TO_WS, num);
                        (*it)->publishValue();
                    }
                }
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса configutation
            //----------------------------------------------------------------------//

            // отвечаем данными на запрос страницы
            if (headerStr == "/config|") {
                sendFileToWsByFrames("/items.json", "itemsj", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames("/widgets.json", "widget", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames("/config.json", "config", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames("/scenario.txt", "scenar", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendStringToWs("settin", settingsFlashJson, num);
            }

            // обработка кнопки сохранить
            if (headerStr == "/gifnoc|") {
                writeFileUint8tByFrames("config.json", payload, length, headerLenth, 256);
            }
            if (headerStr == "/tuoyal|") {
                writeFileUint8tByFrames("layout.json", payload, length, headerLenth, 256);
            }
            if (headerStr == "/oiranecs|") {
                writeFileUint8tByFrames("scenario.txt", payload, length, headerLenth, 256);
                saveValuesNow();    // ниже значения будут заново прочитаны с флешки
                clearConfigure();
                globalVarsSync();   // в том числе подгружаем сохраненные значения элементов с флешки
                configure("/config.json");
                iotScen.loadScenario("/scenario.txt");
                // создаем событие завершения конфигурирования для возможности
                // выполнения блока кода при загрузке
                createItemFromNet("onStart", "1", 1);
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса connection
            //----------------------------------------------------------------------//

            // отвечаем данными на запрос страницы
            if (headerStr == "/connection|") {
                sendFileToWsByFrames("/widgets.json", "widget", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames("/config.json", "config", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendStringToWs("settin", settingsFlashJson, num);
#ifdef WIFI_ASYNC                
                ssidListHeapJson = "{}";
                jsonWriteStr_(ssidListHeapJson, "0", "Scanning...");
#endif
                sendStringToWs("ssidli", ssidListHeapJson, num);
                sendStringToWs("errors", errorsHeapJson, num);
                // запуск асинхронного сканирования wifi сетей при переходе на страницу
                // соединений RouterFind(jsonReadStr(settingsFlashJson,
                // F("routerssid")));
            }

            // обработка кнопки сохранить settings.json
            if (headerStr == "/sgnittes|") {
                writeUint8tToString(payload, length, headerLenth, settingsFlashJson);
                writeFileUint8tByFrames("settings.json", payload, length, headerLenth, 256);
                sendStringToWs("errors", errorsHeapJson, num);
                // если не было создано приема данных по udp - то создадим его
                addThisDeviceToList();
#ifdef WIFI_ASYNC                
                settingsFlashJson = readFile(F("settings.json"), 4096);
                settingsFlashJson.replace("\r\n", "");
                Serial.println(settingsFlashJson);
                WiFiUtilsItit();
#endif                
            }

            // обработка кнопки сохранить настройки mqtt
            if (headerStr == "/mqtt|") {
                sendStringToWs("settin", settingsFlashJson,
                               num);         // отправляем в ответ новые полученные настройки
                handleMqttStatus(false, 8);  // меняем статус на неопределенный
                mqttReconnect();             // начинаем переподключение
                sendStringToWs("errors", errorsHeapJson,
                               num);  // отправляем что статус неопределен
                sendStringToWs("ssidli", ssidListHeapJson, num);
            }

            // запуск асинхронного сканирования wifi сетей при нажатии выпадающего
            // списка
            if (headerStr == "/scan|") {
#ifndef WIFI_ASYNC
                std::vector<String> jArray;
                jsonReadArray(settingsFlashJson, "routerssid", jArray);
                RouterFind(jArray);
                sendStringToWs("ssidli", ssidListHeapJson, num);
#else
                //String ssidScan = "{Scaning...}";
                //ssidListHeapJson = "{}";
                //jsonWriteStr_(ssidListHeapJson, "0", "Scanning...");
                //Serial.println("Async scan:" + String(ssidListHeapJson));
                sendStringToWs("ssidli", ssidListHeapJson, num);
                if (ssidListHeapJson == "{\"0\":\"Scanning...\"}")
                    ScanAsync();
#endif

            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса list
            //----------------------------------------------------------------------//

            // отвечаем данными на запрос страницы list
            if (headerStr == "/list|") {
                sendStringToWs("settin", settingsFlashJson, num);
                // отправим список устройств в зависимости от того что выбрал user
                // sendDeviceList(num);
            }

            // отвечаем на запрос списка устройств (это отдельный запрос который
            // делает приложение при подключении)
            if (headerStr == "/devlist|") {
                // отправим список устройств в зависимости от того что выбрал user
                sendDeviceList(num);
            }

            // сохраняем данные листа
            if (headerStr == "/tsil|") {
                writeFileUint8tByFrames("devlist.json", payload, length, headerLenth, 256);
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса system
            //----------------------------------------------------------------------//

            // отвечаем данными на запрос страницы
            if (headerStr == "/system|") {
                sendStringToWs("errors", errorsHeapJson, num);
                sendStringToWs("settin", settingsFlashJson, num);
            }

            if (headerStr == "/localt|") {
                String timeStr = String((char*)payload + 8);
                //Serial.println("Время с фронта: /localt|" + timeStr);
            
                // Обрезаем дробную часть, если есть
                int dotIndex = timeStr.indexOf('.');
                if (dotIndex != -1) {
                    timeStr = timeStr.substring(0, dotIndex);
                }
            
                // Парсим UNIX-время в секундах
                time_t unixTime = (time_t)timeStr.toInt();
            
                // Создаём структуру timeval
                timeval tv;
                tv.tv_sec = unixTime;  // Секунды эпохи
                tv.tv_usec = 0;        // Микросекунды
            
                // Устанавливаем время
                if (settimeofday(&tv, NULL) == 0) {
                    //Serial.printf("Время установлено: %ld\n", unixTime);
                    #ifdef LIBRETINY
                    SerialPrint("i", F("Time"), "Время установлено из браузера: ");     
                    #else 
                    SerialPrint("i", F("Time"), "Время установлено из браузера: " + String(unixTime));  
                    #endif          
                } else {
                    #ifdef LIBRETINY
                    //Serial.printf("Ошибка установки времени: %ld\n", unixTime);
                    SerialPrint("i", F("=>WS"), "Ошибка установки времени: ");
                    #else
                    SerialPrint("i", F("=>WS"), "Ошибка установки времени: " + String(unixTime));
                    #endif
                }
                // timeval tv2{0, 0};
                // timezone tz = timezone{0, 0};
                // time_t epoch = 0;
                // if (gettimeofday(&tv2, &tz) != -1) {
                //     epoch = tv2.tv_sec;
                // }
                // unixTime = epoch;
                // SerialPrint("I", F("NTP"), "TIME " + String(unixTime));
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса dev
            //----------------------------------------------------------------------//
            if (headerStr == "/dev|") {
                sendStringToWs("errors", errorsHeapJson, num);
                sendStringToWs("settin", settingsFlashJson, num);
                sendFileToWsByFrames("/config.json", "config", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames("/items.json", "itemsj", "", num, WEB_SOCKETS_FRAME_SIZE);
                // sendFileToWsByFrames("/layout.json", "layout", "", num,
                // WEB_SOCKETS_FRAME_SIZE);
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса update
            //----------------------------------------------------------------------//
            if (headerStr == "/profile|") {
                // для версии 451 отдаем myProfile.json
                sendFileToWsByFrames("/ota.json", "otaupd", "", num, WEB_SOCKETS_FRAME_SIZE);
                if (FileFS.exists("/myProfile.json")) {
                    sendFileToWsByFrames("/myProfile.json", "prfile", "", num, WEB_SOCKETS_FRAME_SIZE);
                    // для версии 452 и более отдаем flashProfile.json
                } else if (FileFS.exists("/flashProfile.json")) {
                    sendFileToWsByFrames("/flashProfile.json", "prfile", "", num, WEB_SOCKETS_FRAME_SIZE);
                }
            }

            //----------------------------------------------------------------------//
            // отдельные команды веб интерфейса
            //----------------------------------------------------------------------//

            // переписать любое поле в errors json
            if (headerStr == "/rorre|") {
                writeUint8tValueToJsonString(payload, length, headerLenth, errorsHeapJson);
            }

            // команда перезагрузки esp
            if (headerStr == "/reboot|") {
                saveValuesNow();
                ESP.restart();
            }

            // команда очистки всех логов esp
            if (headerStr == "/clean|") {
                cleanLogs();
            }

            // команда обновления прошивки esp
            if (headerStr == "/update|") {
                String path;
                writeUint8tToString(payload, length, headerLenth, path);
                upgrade_firmware(3, path);
            }

            // Прием команд control c dashboard
            if (headerStr == "/control|") {
                String msg;
                writeUint8tToString(payload, length, headerLenth, msg);
                String key = selectFromMarkerToMarker(msg, "/", 0);
                String value = selectFromMarkerToMarker(msg, "/", 1);
                generateOrder(key, value);
                SerialPrint("i", F("=>WS"), "Msg from svelte web, WS No: " + String(num) + ", msg: " + msg);
            }

            if (headerStr == "/tst|") {
                standWebSocket.sendTXT(num, "/tstr|");
            }

            // получаем команду посланную из модуля
            if (headerStr == "/order|") {
                String json;
                writeUint8tToString(payload, length, headerLenth, json);

                String id, key, value;
                jsonRead(json, "id", id);
                jsonRead(json, "key", key);
                jsonRead(json, "value", value);

                SerialPrint("i", F("=>WS"), "Msg from module, id: " + id);

                for (std::list<IoTItem*>::iterator it = IoTItems.begin(); it != IoTItems.end(); ++it) {
                    if ((*it)->getID() == id) {
                        (*it)->onModuleOrder(key, value);
                    }
                }
            }

        } break;

        case WStype_BIN: {
            Serial.printf("[%u] get binary length: %u\n", num, length);
            // hexdump(payload, length);
            // standWebSocket.sendBIN(num, payload, length);
        } break;

        case WStype_FRAGMENT_TEXT_START: {
            Serial.printf("[%u] fragment test start: %u\n", num, length);
        } break;

        case WStype_FRAGMENT_BIN_START: {
            Serial.printf("[%u] fragment bin start: %u\n", num, length);
        } break;

        case WStype_FRAGMENT: {
            Serial.printf("[%u] fragment: %u\n", num, length);
        } break;

        case WStype_FRAGMENT_FIN: {
            Serial.printf("[%u] fragment finish: %u\n", num, length);
        } break;

        case WStype_PING: {
            Serial.printf("[%u] ping: %u\n", num, length);
        } break;

        case WStype_PONG: {
            wsClientAlive(num);
        } break;

        default: {
            Serial.printf("[%u] not recognized: %u\n", num, length);
        } break;
    }
}

// публикация статус сообщений в ws (недостаток в том что делаем бродкаст всем
// клиентам поднятым в свелте!!!)
void publishStatusWs(const String& topic, const String& data) {
    if (!getNumWSClients()) return;  // страницы не открыты, сообщение собирать незачем
    String json;
    json.reserve(data.length() + mqttRootDevice.length() + topic.length() + 32);
    json += F("{\"status\":");
    jsonAppendString(json, data);
    json += F(",\"topic\":");
    jsonAppendString(json, mqttRootDevice + "/" + topic);
    json += '}';
    sendCharsToWs("status", json.c_str(), json.length(), -1);
}

// публикация дополнительных json сообщений в ws
void publishJsonWs(const String& topic, String& json) {
    String path = mqttRootDevice + "/" + topic;
    jsonWriteStr(json, "topic", path);
    // TO DO отправка полей в веб
    // sendStringToWs("status", json, -1);
}

// данные которые мы отправляем в сокеты переодически
void periodicWsSend() {
    sendStringToWs("ssidli", ssidListHeapJson, -1);
    sendStringToWs("errors", errorsHeapJson, -1);
    // отправляем переодичестки только в авто режиме
    if (jsonReadInt(settingsFlashJson, F("udps")) != 0) {
        sendStringToWs("devlis", devListHeapJson, -1);
    }
}

#ifdef ESP32
void hexdump(const void* mem, uint32_t len, uint8_t cols = 16) {
    const uint8_t* src = (const uint8_t*)mem;
    Serial.printf("\n[HEXDUMP] Address: 0x%08X len: 0x%X (%d)", (ptrdiff_t)src, len, len);
    for (uint32_t i = 0; i < len; i++) {
        if (i % cols == 0) {
            Serial.printf("\n[0x%08X] 0x%08X: ", (ptrdiff_t)src, i);
        }
        Serial.printf("%02X ", *src);
        src++;
    }
    Serial.printf("\n");
}
#endif
#endif

void sendFileToWsByFrames(const String& filename, const String& header, const String& json, int client_id, size_t frameSize) {
    if (header.length() != 6) {
        SerialPrint("E", "FS", F("wrong header size"));
        return;
    }

    auto path = filepath(filename);
    auto file = FileFS.open(path, "r");
    //SerialPrint("I", "sendFileToWsByFrames", ("reed file: ")+ path);
    if (!file) {
        SerialPrint("E", "FS", F("reed file error"));
        return;
    }

    size_t totalSize = file.size();
    // Serial.println("Send file '" + String(filename) + "', file size: " +
    // String(totalSize));

    char buf[32];
    sprintf(buf, "%04d", json.length() + 12);
    String data = header + "|" + String(buf) + "|" + json;

    size_t headerSize = data.length();
    auto frameBuf = new uint8_t[frameSize];
    size_t maxPayloadSize = frameSize - headerSize;
    uint8_t* payloadBuf = nullptr;

    int i = 0;
    while (file.available()) {
        if (i == 0) {
            data.toCharArray((char*)frameBuf, frameSize);
            payloadBuf = &frameBuf[headerSize];
        } else {
            maxPayloadSize = frameSize;
            headerSize = 0;
            payloadBuf = &frameBuf[0];
        }

        size_t payloadSize = file.read(payloadBuf, maxPayloadSize);
        if (payloadSize) {
            size_t size = headerSize + payloadSize;

            // последний кадр определяем по концу файла: размер данных может быть точно кратен frameSize
            bool fin = !file.available();

            bool continuation = false;
            if (i == 0) {
                continuation = false;
            } else {
                continuation = true;
            }

//             Serial.println(String(i) + ") " + "ws: " + String(client_id) + " fr sz: " 
//             + String(size) + " fin: " + String(fin) + " cnt: " +
//             String(continuation));
#ifdef ASYNC_WEB_SOCKETS
            if (client_id == -1) {
                //ws.broadcastBIN(frameBuf, size, fin, continuation);
                ws.binaryAll(frameBuf, size);
            } else {
                //ws.sendBIN(client_id, frameBuf, size, fin, continuation);
                ws.binary(client_id,frameBuf, size);
            }
#elif defined (STANDARD_WEB_SOCKETS)
            if (client_id == -1) {
                standWebSocket.broadcastBIN(frameBuf, size, fin, continuation);

            } else {
                // клиент пропал: остальные кадры файла отправлять некому
                if (!standWebSocket.sendBIN(client_id, frameBuf, size, fin, continuation)) break;
            }
#endif
        }
        i++;
    }
    payloadBuf = &frameBuf[0];
    delete[] payloadBuf;
    file.close();
}

void sendStringToWs(const String& header, String& payload, int client_id) {
#ifdef LIBRETINY    
    if (/* (!getNumAPClients() && !isNetworkActive())  || */ !getNumWSClients()) {
#else
    if ( (!getNumAPClients() && !isNetworkActive())  ||  !getNumWSClients()) {
#endif        
      //  SerialPrint("E", "sendStringToWs", "getNumAPClients: " + String(getNumAPClients()) + "isNetworkActive: " + String(isNetworkActive() + "getNumWSClients: " + String(getNumWSClients())));
        // standWebSocket.disconnect(); // это и ниже надо сделать при -
        // standWebSocket.close();      // - отключении AP И WiFi(STA), надо менять ядро WiFi. Сейчас не закрывается сессия клиента при пропаже AP И WiFi(STA)
        return;
    }

    if (header.length() != 6) {
        SerialPrint("E", "FS", F("wrong header size"));
        return;
    }

    String msg = header + "|0012|" + payload;
    size_t totalSize = msg.length();
   // SerialPrint("E", "sendStringToWs", msg);
    const char* dataArray = msg.c_str();  // без копии и без массива на стеке
#ifdef ASYNC_WEB_SOCKETS
    if (client_id == -1) {
        ws.binaryAll((uint8_t*)dataArray, totalSize);
    } else {
        ws.binary(client_id, (uint8_t*)dataArray, totalSize);
    }
#elif defined (STANDARD_WEB_SOCKETS)
    if (client_id == -1) {
        standWebSocket.broadcastBIN((uint8_t*)dataArray, totalSize);
    } else {
        standWebSocket.sendBIN(client_id, (uint8_t*)dataArray, totalSize);
    }
#endif
}

// Отправка кадра "заголовок|0012|данные" без создания временных String и без больших буферов на стеке.
// Малые сообщения собираются в буфере на стеке, большие - во временном буфере в куче.
void sendCharsToWs(const char* header, const char* payload, size_t plen, int client_id) {
#ifdef LIBRETINY
    if (!getNumWSClients()) {
#else
    if ((!getNumAPClients() && !isNetworkActive()) || !getNumWSClients()) {
#endif
        return;
    }

    if (strlen(header) != 6) {
        SerialPrint("E", "FS", F("wrong header size"));
        return;
    }

    const size_t totalSize = 12 + plen;
    uint8_t smallBuf[128];
    uint8_t* frame = (totalSize <= sizeof(smallBuf)) ? smallBuf : (uint8_t*)malloc(totalSize);
    if (!frame) {
        SerialPrint("E", "WS", F("no memory for frame"));
        return;
    }
    memcpy(frame, header, 6);
    memcpy(frame + 6, "|0012|", 6);
    memcpy(frame + 12, payload, plen);
#ifdef ASYNC_WEB_SOCKETS
    if (client_id == -1) {
        ws.binaryAll(frame, totalSize);
    } else {
        ws.binary(client_id, frame, totalSize);
    }
#elif defined (STANDARD_WEB_SOCKETS)
    if (client_id == -1) {
        standWebSocket.broadcastBIN(frame, totalSize);
    } else {
        standWebSocket.sendBIN(client_id, frame, totalSize);
    }
#endif
    if (frame != smallBuf) free(frame);
}

void disconnectWSClient(uint8_t client_id)
{
    standWebSocket.disconnect(client_id);
    Serial.printf("[WS] Client %u -disconnected\n", client_id);
}

void sendDeviceList(uint8_t num)
{
    if (jsonReadInt(settingsFlashJson, F("udps")) != 0) {
        // если включен автопоиск то отдаем список из оперативной памяти
        SerialPrint("i", "FS", "heap list");
        sendStringToWs("devlis", devListHeapJson, num);
    } else {
        // если выключен автопоиск то отдаем список из флешь памяти
        sendFileToWsByFrames("/devlist.json", "devlis", "", num, WEB_SOCKETS_FRAME_SIZE);
        SerialPrint("i", "FS", "flash list");
    }
}
#ifdef ASYNC_WEB_SOCKETS
int getNumWSClients() { return ws.count(); }
#elif defined (STANDARD_WEB_SOCKETS)
int getNumWSClients() { return standWebSocket.connectedClients(false); }
#endif