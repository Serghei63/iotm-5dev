#include "WsServer.h"
#include "classes/IoTScenario.h"
extern IoTScenario iotScen;

// авторизация веб-интерфейса, см. StandWebServer.cpp
extern String settingsFlashJson;
extern bool wsClientAuthenticated[WEBSOCKETS_CLIENT_MAX];
// Место занято страницей интерфейса (прислала /page|). Страница у платы одна: новая отключает прежнюю
static bool wsIsPage[WEBSOCKETS_CLIENT_MAX] = {false};
extern bool webAuthEnabled();
extern bool webCredsMatch(const String& user, const String& pass);
extern bool authTokenValid(const String& token);

#ifdef STANDARD_WEB_SOCKETS
// сколько проверок подряд (раз в 3 секунды) клиент может не отвечать, прежде чем соединение будет закрыто
#define WS_ALIVE_CHECKS 3

void wsClientAlive(uint8_t num) {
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
            wsSendPing(i);
        }
    }
}

void standWebSocketsInit() {
    standWebSocket.begin();
    standWebSocket.onEvent(webSocketEvent);
    SerialPrint("i", "WS", F("WS server initialized"));
    for (size_t i = 0; i < WEBSOCKETS_CLIENT_MAX; i++)
    {
        ws_clients[i] = -1;
    }
}

// клиенту разрешены защищённые команды: пароль не задан, либо это соединение прошло /auth|
static bool wsClientAllowed(uint8_t num) {
    if (!webAuthEnabled()) return true;
    return num < WEBSOCKETS_CLIENT_MAX && wsClientAuthenticated[num];
}

// Новая конфигурация применяется не в обработчике сообщения, а после него: там в памяти ещё лежит само сообщение
// (весь текст сценария), и вместе с новыми элементами оно занимало бы место, которого может не хватить
static bool reconfigureAsked = false;
static int reconfigureClient = -1;  // кому потом показать, нет ли ошибок в сценарии
// Обновление с сервера тоже запускается после обработчика
static bool upgradeAsked = false;
static String upgradePath;

// Сообщаем странице, записан ли файл: раньше она считала сохранённым всё, что отправила
static void replySaved(uint8_t num, const __FlashStringHelper* what, bool ok) {
    String data = String(F("{\"what\":\"")) + what + (ok ? F("\",\"ok\":1}") : F("\",\"ok\":0}"));
    sendCharsToWs("issave", data.c_str(), data.length(), num);
}

// Настройки - это объект json, который поместится в память при включении
static bool settingsValid(const char* text, size_t length) {
    if (length < 2 || length >= SETTINGS_MAX_SIZE) return false;
    StaticJsonDocument<16> filter;
    filter["-"] = true;  // содержимое не нужно, только проверяем запись
    StaticJsonDocument<64> doc;
    return !deserializeJson(doc, text, length, DeserializationOption::Filter(filter)) && doc.is<JsonObject>();
}

void reconfigureIfAsked() {
    if (upgradeAsked) {
        upgradeAsked = false;
        String path = upgradePath;
        upgradePath = String();
        upgrade_firmware(3, path);
        return;
    }
    if (!reconfigureAsked) return;
    reconfigureAsked = false;
    saveValuesNow();    // ниже значения будут заново прочитаны с флешки
    iotScen.clear();    // прежний сценарий вместе с новыми элементами может не поместиться в память
    clearConfigure();
    globalVarsSync();   // в том числе подгружаем сохраненные значения элементов с флешки
    configure("/config.json");
    iotScen.loadScenario("/scenario.txt");
    safeStartConfigured();
    // создаем событие завершения конфигурирования для возможности
    // выполнения блока кода при загрузке
    createItemFromNet("onStart", "1", 1);
    if (reconfigureClient >= 0) sendStringToWs("errors", errorsHeapJson, reconfigureClient);
    reconfigureClient = -1;
}

void webSocketEvent(uint8_t num, WStype_t type, uint8_t* payload, size_t length) {
    switch (type) {
        case WStype_ERROR: {
            Serial.printf_P(PSTR("[%u] Error!\n"), num);
        } break;

        case WStype_DISCONNECTED: {
            if (num < WEBSOCKETS_CLIENT_MAX) {
                wsClientAuthenticated[num] = false;
                wsIsPage[num] = false;
                ws_clients[num] = -1;
                wsSenderReset(num);
            }
            Serial.printf_P(PSTR("[%u] Disconnected!\n"), num);
            standWebSocket.disconnect(num);
        } break;

        case WStype_CONNECTED: {
            if (num < WEBSOCKETS_CLIENT_MAX) {
                wsClientAuthenticated[num] = false;
                wsIsPage[num] = false;
            }
            wsSenderReset(num);
            wsClientAlive(num);  // иначе новому клиенту достанется счётчик прежнего и его сразу отключит
            // IPAddress ip = standWebSocket.remoteIP(num);
            SerialPrint("i", "WS " + String(num), F("WS client connected"));
            // Считаем страницы, а не номер места: место с меньшим номером могло быть занято рукопожатием
            // другой вкладки, и тогда третья настоящая страница получала отказ
            uint8_t pages = 0;
            for (uint8_t i = 0; i < WEBSOCKETS_CLIENT_MAX; i++)
                if (i != num && standWebSocket.clientIsReady(i)) pages++;
            if (pages >= WS_PAGES_MAX) {
                // Каждая страница занимает память платы. Лишней отвечаем, что мест нет, остальные продолжают работать.
                // Место освободится, как только одну из страниц закроют или свернут
                SerialPrint("E", "WS", F("Too many clients, new one rejected"));
                jsonWriteInt(errorsHeapJson, "wse1", 1);
                standWebSocket.sendTXT(num, "/full|");
                disconnectWSClient(num);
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
            heapStat();  // в памяти лежит всё сообщение целиком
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
                SerialPrint("E", "WS " + String(num), F("Package without header"));
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса dashboard
            //----------------------------------------------------------------------//
            // Команды раздела "Управление" доступны без пароля, все остальные - только после входа
            bool openCmd = headerStr == "/pi|" || headerStr == "/tst|" || headerStr == "/|" ||
                           headerStr == "/params|" || headerStr == "/charts|" || headerStr == "/control|" ||
                           headerStr == "/devlist|" || headerStr == "/auth|" || headerStr == "/page|";
            if (!openCmd && !wsClientAllowed(num)) {
                sendTextToWs(num, F("/authreq|"));
                SerialPrint("E", "WS " + String(num), String(F("Access denied: ")) + headerStr);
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
                    sendTextToWs(num, F("/authok|"));
                    SerialPrint("i", "WS " + String(num), F("WebSocket client authenticated"));
                } else {
                    sendTextToWs(num, F("/authfail|"));
                    SerialPrint("E", "WS " + String(num), F("WebSocket authentication failed"));
                }
            }

            // Страница интерфейса. Открыта может быть только одна: прежней сообщаем /away| и отключаем её,
            // чтобы две вкладки не делили память платы. Прежняя сама не переподключается, иначе вкладки выбивали бы
            // друг друга по кругу. UpdateDevices и другие платы /page| не шлют и страницу не трогают
            if (headerStr == "/page|" && num < WEBSOCKETS_CLIENT_MAX) {
                for (uint8_t i = 0; i < WEBSOCKETS_CLIENT_MAX; i++) {
                    if (i == num || !wsIsPage[i]) continue;
                    wsIsPage[i] = false;
                    if (standWebSocket.clientIsReady(i)) standWebSocket.sendTXT(i, "/away|");
                    SerialPrint("i", "WS " + String(i), F("page closed: opened in another window"));
                    disconnectWSClient(i);
                }
                wsIsPage[num] = true;
                sendTextToWs(num, F("/pageok|"));
            }
            if (headerStr == "/pi|") {
                sendTextToWs(num, F("/po|"));
                Serial.printf_P(PSTR("Ping client: %u\n"), num);
            }
            // публикация всех виджетов
            if (headerStr == "/|") {
                sendFileToWsByFrames(F("/layout.json"), "layout", "", num, WEB_SOCKETS_FRAME_SIZE);
            }

            if (headerStr == "/params|") {
                // публикация всех статус сообщений при подключении svelte приложения
                // значения уходят сообщениями примерно по 1 КБ, большая строка со всеми значениями не собирается
                sendAllParams(num);
                // сигнал приложению: все значения отправлены, можно запрашивать графики
                sendTextToWs(num, F("/parend|"));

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
                sendFileToWsByFrames(F("/items.json"), "itemsj", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames(F("/widgets.json"), "widget", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames(F("/config.json"), "config", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames(F("/scenario.txt"), "scenar", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendStringToWs("errors", errorsHeapJson, num);
                sendStringToWs("settin", settingsFlashJson, num);
            }

            // обработка кнопки сохранить
            if (headerStr == "/gifnoc|") {
                replySaved(num, F("config"), writeFileUint8tByFrames(F("config.json"), payload, length, headerLenth, 256));
            }
            if (headerStr == "/tuoyal|") {
                replySaved(num, F("layout"), writeFileUint8tByFrames(F("layout.json"), payload, length, headerLenth, 256));
            }
            if (headerStr == "/oiranecs|") {
                replySaved(num, F("scenario"), writeFileUint8tByFrames(F("scenario.txt"), payload, length, headerLenth, 256));
            }
            // /apply| - применить config.json и scenario.txt, уже загруженные через /edit: большой файл в сообщение WebSocket не помещается
            if (headerStr == "/oiranecs|" || headerStr == "/apply|") {
                reconfigureAsked = true;
                reconfigureClient = num;
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса connection
            //----------------------------------------------------------------------//

            // отвечаем данными на запрос страницы
            if (headerStr == "/connection|") {
                sendFileToWsByFrames(F("/widgets.json"), "widget", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames(F("/config.json"), "config", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames(F("/scenario.txt"), "scenar", "", num, WEB_SOCKETS_FRAME_SIZE);  // для резервной копии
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
                // испорченные или слишком большие настройки плата после перезагрузки не прочитает и останется без сети
                if (!settingsValid((const char*)payload + headerLenth, length - headerLenth)) {
                    SerialPrint("E", "WS", F("wrong settings, not saved"));
                    replySaved(num, F("settings"), false);
                    break;
                }
#ifdef WIFI_ASYNC
                String oldNets = jsonReadStr(settingsFlashJson, F("routerssid")) + "\n" + jsonReadStr(settingsFlashJson, F("routerpass"));
#endif
                writeUint8tToString(payload, length, headerLenth, settingsFlashJson);
                settingsAccepted();
                sysConfigRefresh();
                replySaved(num, F("settings"), writeFileUint8tByFrames(F("settings.json"), payload, length, headerLenth, 256));
                sendStringToWs("errors", errorsHeapJson, num);
                // если не было создано приема данных по udp - то создадим его
                addThisDeviceToList();
#ifdef WIFI_BACKGROUND
                wifiSettingsChanged();
#endif
#ifdef WIFI_ASYNC
                // настройки в памяти уже новые. Перечитывать файл незачем: при нехватке памяти вместо них было бы "failed".
                // Подключение переделываем, только если изменились сети, иначе любое сохранение рвало бы связь
                if (oldNets != jsonReadStr(settingsFlashJson, F("routerssid")) + "\n" + jsonReadStr(settingsFlashJson, F("routerpass"))) WiFiUtilsItit();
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
#if defined(WIFI_BACKGROUND)
                sendStringToWs("ssidli", ssidListHeapJson, num);
                wifiRequestScan();
#elif !defined(WIFI_ASYNC)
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
                writeFileUint8tByFrames(F("devlist.json"), payload, length, headerLenth, 256);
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
                    SerialPrint("i", F("Time"), String(F("Время установлено из браузера: ")) + String(unixTime));  
                    #endif          
                } else {
                    #ifdef LIBRETINY
                    //Serial.printf("Ошибка установки времени: %ld\n", unixTime);
                    SerialPrint("i", F("=>WS"), "Ошибка установки времени: ");
                    #else
                    SerialPrint("i", F("=>WS"), String(F("Ошибка установки времени: ")) + String(unixTime));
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
                sendFileToWsByFrames(F("/config.json"), "config", "", num, WEB_SOCKETS_FRAME_SIZE);
                sendFileToWsByFrames(F("/items.json"), "itemsj", "", num, WEB_SOCKETS_FRAME_SIZE);
                // sendFileToWsByFrames("/layout.json", "layout", "", num,
                // WEB_SOCKETS_FRAME_SIZE);
            }

            //----------------------------------------------------------------------//
            // Страница веб интерфейса update
            //----------------------------------------------------------------------//
            if (headerStr == "/profile|") {
                // для версии 451 отдаем myProfile.json
                sendFileToWsByFrames("/ota.json", "otaupd", "", num, WEB_SOCKETS_FRAME_SIZE);
                if (FileFS.exists(F("/myProfile.json"))) {
                    sendFileToWsByFrames(F("/myProfile.json"), "prfile", "", num, WEB_SOCKETS_FRAME_SIZE);
                    // для версии 452 и более отдаем flashProfile.json
                } else if (FileFS.exists(F("/flashProfile.json"))) {
                    sendFileToWsByFrames(F("/flashProfile.json"), "prfile", "", num, WEB_SOCKETS_FRAME_SIZE);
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
                restartEsp();
            }

            // команда очистки всех логов esp
            if (headerStr == "/clean|") {
                cleanLogs();
            }

            // команда обновления прошивки esp
            if (headerStr == "/update|") {
                writeUint8tToString(payload, length, headerLenth, upgradePath);
                upgradeAsked = true;
            }

            // Прием команд control c dashboard
            if (headerStr == "/control|") {
                String msg;
                writeUint8tToString(payload, length, headerLenth, msg);
                // в самом значении тоже может быть "/"
                int slash = msg.indexOf('/');
                if (slash > 0) generateOrder(msg.substring(0, slash), msg.substring(slash + 1));
                SerialPrint("i", F("=>WS"), String(F("Msg from svelte web, WS No: ")) + String(num) + ", msg: " + msg);
            }

            if (headerStr == "/tst|") {
                sendTextToWs(num, F("/tstr|"));
            }

            // получаем команду посланную из модуля
            if (headerStr == "/order|") {
                String json;
                writeUint8tToString(payload, length, headerLenth, json);

                String id, key, value;
                jsonRead(json, "id", id);
                jsonRead(json, "key", key);
                jsonRead(json, "value", value);

                SerialPrint("i", F("=>WS"), String(F("Msg from module, id: ")) + id);

                for (std::list<IoTItem*>::iterator it = IoTItems.begin(); it != IoTItems.end(); ++it) {
                    if ((*it)->getID() == id) {
                        (*it)->onModuleOrder(key, value);
                    }
                }
            }

            heapStat(F("веб-сокет "), headerStr);
        } break;

        case WStype_BIN: {
            Serial.printf_P(PSTR("[%u] get binary length: %u\n"), num, length);
            // hexdump(payload, length);
            // standWebSocket.sendBIN(num, payload, length);
        } break;

        case WStype_FRAGMENT_TEXT_START: {
            Serial.printf_P(PSTR("[%u] fragment test start: %u\n"), num, length);
        } break;

        case WStype_FRAGMENT_BIN_START: {
            Serial.printf_P(PSTR("[%u] fragment bin start: %u\n"), num, length);
        } break;

        case WStype_FRAGMENT: {
            Serial.printf_P(PSTR("[%u] fragment: %u\n"), num, length);
        } break;

        case WStype_FRAGMENT_FIN: {
            Serial.printf_P(PSTR("[%u] fragment finish: %u\n"), num, length);
        } break;

        case WStype_PING: {
            Serial.printf_P(PSTR("[%u] ping: %u\n"), num, length);
        } break;

        case WStype_PONG: {
            wsClientAlive(num);
        } break;

        default: {
            Serial.printf_P(PSTR("[%u] not recognized: %u\n"), num, length);
        } break;
    }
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
    if (sysConfig.udps != 0) {
        sendStringToWs("devlis", devListHeapJson, -1);
    }
}

#ifdef ESP32
void hexdump(const void* mem, uint32_t len, uint8_t cols = 16) {
    const uint8_t* src = (const uint8_t*)mem;
    Serial.printf_P(PSTR("\n[HEXDUMP] Address: 0x%08X len: 0x%X (%d)"), (ptrdiff_t)src, len, len);
    for (uint32_t i = 0; i < len; i++) {
        if (i % cols == 0) {
            Serial.printf_P(PSTR("\n[0x%08X] 0x%08X: "), (ptrdiff_t)src, i);
        }
        Serial.printf("%02X ", *src);
        src++;
    }
    Serial.printf("\n");
}
#endif
#endif

void sendDeviceList(uint8_t num)
{
    if (sysConfig.udps != 0) {
        // если включен автопоиск то отдаем список из оперативной памяти
        SerialPrint("i", "FS", "heap list");
        sendStringToWs("devlis", devListHeapJson, num);
    } else {
        // если выключен автопоиск то отдаем список из флешь памяти
        sendFileToWsByFrames(F("/devlist.json"), "devlis", "", num, WEB_SOCKETS_FRAME_SIZE);
        SerialPrint("i", "FS", F("flash list"));
    }
}
#ifdef ASYNC_WEB_SOCKETS
int getNumWSClients() { return ws.count(); }
#elif defined (STANDARD_WEB_SOCKETS)
int getNumWSClients() { return standWebSocket.connectedClients(false); }
#endif