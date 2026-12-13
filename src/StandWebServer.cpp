#include "StandWebServer.h"
#ifdef STANDARD_WEB_SERVER

File uploadFile;
String unsupportedFiles = String();

static const char TEXT_PLAIN[] PROGMEM = "text/plain";
static const char FS_INIT_ERROR[] PROGMEM = "FS INIT ERROR";
static const char FILE_NOT_FOUND[] PROGMEM = "FileNotFound";
// static bool fsOK;
// const char* fsName = "LittleFS";
// Типы обновлений
enum UpdateType {
    FIRMWARE,
    FILESYSTEM
  };


// ---------------------------------------------------------------------------
// Авторизация веб-интерфейса.
// Без пароля открыт только раздел "Управление" (dashboard): страница index.html,
// файлы /build и WS-команды панели управления (см. WsServer.cpp).
// Всё остальное (конфигуратор, подключение, системные, устройства, файлы,
// обновление) требует логин/пароль из settings.json (weblogin / webpass).
// Если weblogin или webpass пустые - пароль не требуется нигде.
// ---------------------------------------------------------------------------
#define AUTH_TOKENS_MAX 4
#define AUTH_TOKEN_TTL_MS 3600000UL  // токен действует 1 час

// одноразовый вход: /login (HTTP, браузер сам спрашивает пароль) выдаёт токен,
// страница отправляет его по WebSocket командой /auth|токен, и именно это соединение становится авторизованным
struct AuthToken {
    String token;
    unsigned long ts;
};
AuthToken authTokens[AUTH_TOKENS_MAX];

#if defined(ESP32)
#define HW_RANDOM32() esp_random()
#elif defined(ESP8266)
#define HW_RANDOM32() RANDOM_REG32
#else
#define HW_RANDOM32() ((uint32_t)random(0x7fffffff) ^ ((uint32_t)micros() << 8))
#endif

// авторизация конкретного WS соединения (команда /auth|)
bool wsClientAuthenticated[WEBSOCKETS_CLIENT_MAX] = {false};

// Чтение значения ключа из JSON без выделения памяти под документ ArduinoJson (4 КБ на каждый вызов):
// проверка пароля не должна зависеть от свободной памяти и фрагментации кучи.
// Возвращает false, если ключа нет (out при этом не меняется).
static bool rawJsonValue(const String& json, const char* key, String& out) {
    String pat = String("\"") + key + "\"";
    int len = json.length();
    int k = json.indexOf(pat);
    while (k >= 0) {
        int c = k + pat.length();
        while (c < len && (json[c] == ' ' || json[c] == '\t' || json[c] == '\r' || json[c] == '\n')) c++;
        if (c < len && json[c] == ':') {  // это ключ, а не такое же слово внутри значения
            c++;
            while (c < len && (json[c] == ' ' || json[c] == '\t' || json[c] == '\r' || json[c] == '\n')) c++;
            if (c >= len) return false;
            String v = "";
            if (json[c] == '"') {
                for (c++; c < len; c++) {
                    char ch = json[c];
                    if (ch == '"') {
                        out = v;
                        return true;
                    }
                    if (ch == '\\' && c + 1 < len) {
                        char e = json[++c];
                        if (e == 'n') v += '\n';
                        else if (e == 'r') v += '\r';
                        else if (e == 't') v += '\t';
                        else if (e == 'b') v += '\b';
                        else if (e == 'f') v += '\f';
                        else if (e == 'u' && c + 4 < len) {
                            unsigned cp = strtoul(json.substring(c + 1, c + 5).c_str(), nullptr, 16);
                            c += 4;
                            if (cp < 0x80) {
                                v += (char)cp;
                            } else if (cp < 0x800) {
                                v += (char)(0xC0 | (cp >> 6));
                                v += (char)(0x80 | (cp & 0x3F));
                            } else {
                                v += (char)(0xE0 | (cp >> 12));
                                v += (char)(0x80 | ((cp >> 6) & 0x3F));
                                v += (char)(0x80 | (cp & 0x3F));
                            }
                        } else v += e;  // \" \\ \/
                    } else v += ch;
                }
                return false;  // строка не закрыта
            }
            // не строка (число, true, null): читаем слово до разделителя
            for (; c < len; c++) {
                char ch = json[c];
                if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') break;
                v += ch;
            }
            out = (v == "null") ? "" : v;
            return true;
        }
        k = json.indexOf(pat, k + 1);
    }
    return false;
}

void getWebCreds(String& user, String& pass) {
    user = "admin";
    pass = "admin";
    rawJsonValue(settingsFlashJson, "weblogin", user);
    rawJsonValue(settingsFlashJson, "webpass", pass);
}

bool webAuthEnabled() {
    String u, p;
    getWebCreds(u, p);
    return u != "" && p != "";
}

bool webCredsMatch(const String& user, const String& pass) {
    String u, p;
    getWebCreds(u, p);
    return u != "" && p != "" && user == u && pass == p;
}

// создать токен входа (хранится 1 час, максимум AUTH_TOKENS_MAX штук - самый старый вытесняется)
String newAuthToken() {
    String t = "";
    char buf[9];
    for (int i = 0; i < 4; i++) {
        snprintf(buf, sizeof(buf), "%08x", (unsigned int)HW_RANDOM32());
        t += buf;
    }
    unsigned long now = millis();
    int slot = 0;
    for (int i = 0; i < AUTH_TOKENS_MAX; i++) {
        if (authTokens[i].token == "") {
            slot = i;
            break;
        }
        if ((now - authTokens[i].ts) > (now - authTokens[slot].ts)) slot = i;
    }
    authTokens[slot].token = t;
    authTokens[slot].ts = now;
    return t;
}

// проверка токена, пришедшего по WebSocket
bool authTokenValid(const String& token) {
    if (token.length() < 16) return false;
    unsigned long now = millis();
    for (int i = 0; i < AUTH_TOKENS_MAX; i++) {
        if (authTokens[i].token != "" && authTokens[i].token == token) {
            if (now - authTokens[i].ts < AUTH_TOKEN_TTL_MS) return true;
            authTokens[i].token = "";
            return false;
        }
    }
    return false;
}

String base64Encode(const String& in) {
    static const char* BASE64_CHARS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    String out = "";
    int val = 0, valb = -6;
    for (unsigned int i = 0; i < in.length(); i++) {
        val = (val << 8) + (uint8_t)in[i];
        valb += 8;
        while (valb >= 0) {
            out += BASE64_CHARS[(val >> valb) & 0x3F];
            valb -= 6;
        }
    }
    if (valb > -6) out += BASE64_CHARS[((val << 8) >> (valb + 8)) & 0x3F];
    while (out.length() % 4) out += '=';
    return out;
}

// в запросе есть правильный заголовок Authorization: Basic
bool basicHeaderValid() {
    if (!HTTP.hasHeader("Authorization")) return false;
    String h = HTTP.header("Authorization");
    if (!h.startsWith("Basic ")) return false;
    String u, p;
    getWebCreds(u, p);
    return h.substring(6).equals(base64Encode(u + ":" + p));
}

// для обработчиков загрузки файлов: они вызываются ДО основного обработчика запроса,
// поэтому проверяем доступ сами и ничего не отправляем клиенту
bool uploadAuthorized() {
    return !webAuthEnabled() || basicHeaderValid();
}

// проверка доступа в начале защищённого HTTP обработчика
bool requireAuth() {
    if (!webAuthEnabled()) return true;
    if (basicHeaderValid()) {
        return true;
    }
    HTTP.sendHeader("WWW-Authenticate", "Basic realm=\"IoT Manager Login\"");
    HTTP.send(401, "text/plain", "Unauthorized");
    return false;
}

// Файлы пользовательской панели (dash.html, dash.json, dash_bg.jpg ...) лежат в корне и начинаются с "/dash".
// Как и раздел "Управление", они открыты без пароля. Запись файлов по-прежнему требует пароль
static bool isDashFile(const String& uri) {
    return uri.startsWith("/dash") && uri.indexOf('/', 1) < 0 && uri.indexOf('%') < 0;
}

void standWebServerInit() {
#ifdef ESP8266
    // Файловая система понимает "..", поэтому запрос /build/../settings.json отдавал бы настройки без пароля.
    // Браузеры таких адресов не отправляют, соединение просто закрываем
    HTTP.addHook([](const String& method, const String& url, WiFiClient* client, ESP8266WebServer::ContentTypeFunction contentType) {
        return url.indexOf("/..") >= 0 ? ESP8266WebServer::CLIENT_MUST_STOP : ESP8266WebServer::CLIENT_REQUEST_CAN_CONTINUE;
    });
#endif
    //  Кэшировать файлы для быстрой работы
    // если указана директория то все файлы будут отмечены как Directory Request Handler
    // если указан файл то он будет отмечен как File Request Handler
    HTTP.serveStatic("/build", FileFS, "/build", "max-age=31536000");              // кеширование на 1 год
    HTTP.serveStatic("/favicon.ico", FileFS, "/favicon.ico", "max-age=31536000");  // кеширование на 1 год

    // HTTP.on("/devicelist.json", HTTP_GET, []() {
    //     HTTP.send(200, "application/json", devListHeapJson);
    // });
    // HTTP.on("/settings.h.json", HTTP_GET, []() {
    //    HTTP.send(200, "application/json", settingsFlashJson);
    //});
    // HTTP.on("/settings.f.json", HTTP_GET, []() {
    //     HTTP.send(200, "application/json", readFile(F("settings.json"), 20000));
    // });
    // HTTP.on("/params.json", HTTP_GET, []() {
    //     String json = getParamsJson();
    //     HTTP.send(200, "application/json", json);
    // });
    // HTTP.on("/errors.json", HTTP_GET, []() {
    //     HTTP.send(200, "application/json", errorsHeapJson);
    // });
    // HTTP.on("/config.json", HTTP_GET, []() {
    //     HTTP.send(200, "application/json", readFile(F("config.json"), 20000));
    // });
    // HTTP.on("/layout.json", HTTP_GET, []() {
    //     HTTP.send(200, "application/json", readFile(F("layout.json"), 20000));
    // });
    // HTTP.on("/restart", HTTP_GET, []() {
    //     // ESP.restart();
    //     HTTP.send(200, "text/plain", "ok");
    // });

    HTTP.on("/set", HTTP_GET, []() {
        if (!requireAuth()) return;
        if (HTTP.hasArg(F("routerssid")) && WiFi.getMode() == WIFI_AP) {
            jsonWriteStr(settingsFlashJson, F("routerssid"), HTTP.arg(F("routerssid")));
            syncSettingsFlashJson();
            HTTP.send(200, "text/plain", "ok");
        }

        if (HTTP.hasArg(F("routerpass")) && WiFi.getMode() == WIFI_AP) {
            jsonWriteStr(settingsFlashJson, F("routerpass"), HTTP.arg(F("routerpass")));
            syncSettingsFlashJson();
            HTTP.send(200, "text/plain", "ok");
        }
    });

    //  Добавляем функцию Update для перезаписи прошивки по WiFi при 1М(256K FileFS) и выше
    //  httpUpdater.setup(&HTTP);

    //  Запускаем HTTP сервер
    HTTP.begin();

    // HTTP страницы для работы с FFS

    ////////////////////////////////
    // WEB SERVER INIT

    // Filesystem status
    HTTP.on("/status", HTTP_GET, []() {
        if (!requireAuth()) return;
        handleStatus();
    });

    // List directory
    HTTP.on("/list", HTTP_GET, []() {
        if (!requireAuth()) return;
        handleFileList();
    });

    // Load editor
    HTTP.on("/edit", HTTP_GET, []() {
        if (!requireAuth()) return;
        handleGetEdit();
    });

    // Create file
    HTTP.on("/edit", HTTP_PUT, []() {
        if (!requireAuth()) return;
        handleFileCreate();
    });

    // Delete file
    HTTP.on("/edit", HTTP_DELETE, []() {
        if (!requireAuth()) return;
        handleFileDelete();
    });

    // Upload file
    // - first callback is called after the request has ended with all parsed arguments
    // - second callback handles file upload at that location
    HTTP.on("/edit", HTTP_POST, []() {
        if (!requireAuth()) return;
        replyOK();
    }, handleFileUpload);
    // отображение страницы с полем ввода для сервера обновления
    HTTP.on("/localota", HTTP_GET, []() {
        if (!requireAuth()) return;
        handleLocalOTA();
    });
    // непосредственно ОТА обновление со стороннего сервера 
    HTTP.on("/localota_handler", HTTP_GET, []() {
        if (!requireAuth()) return;
        handleLocalOTA_Handler();
    });

    // Обработка обновления от WS drag&drop
    HTTP.on("/update", HTTP_POST, []() {
        if (!requireAuth()) return;
        HTTP.send(200); // Для CORS
      }, handleUpdateOTA);
    
      HTTP.on("/update", HTTP_OPTIONS, handleCors);

    // Вход: браузер сам спросит логин и пароль, в ответ приходит токен для /auth| по WebSocket.
    // Страница интерфейса вызывает это автоматически, когда открывают защищённый раздел.
    HTTP.on("/login", HTTP_GET, []() {
        if (!requireAuth()) return;
        HTTP.sendHeader("Cache-Control", "no-store");
        HTTP.send(200, "application/json", "{\"token\":\"" + newAuthToken() + "\"}");
    });

    // Открытый (без пароля) флаг интерфейса: скрывать ли разделы меню, кроме "Управление".
    // Значение hidemenu задаётся на странице "Системные" и хранится в settings.json
    HTTP.on("/ui", HTTP_GET, []() {
        bool hide = false;
        int k = settingsFlashJson.indexOf("\"hidemenu\"");
        if (k >= 0) {
            int c = settingsFlashJson.indexOf(':', k);
            if (c >= 0) {
                String v = settingsFlashJson.substring(c + 1, c + 9);
                v.trim();
                hide = v.startsWith("1") || v.startsWith("true");
            }
        }
        HTTP.sendHeader("Cache-Control", "no-store");
        HTTP.send(200, "application/json", hide ? "{\"hide\":1}" : "{\"hide\":0}");
    });

    // Default handler for all URIs not defined above
    // Use it to read files from filesystem
    HTTP.onNotFound([]() {
        // страница интерфейса открыта всем (раздел "Управление"), остальные файлы - только после входа
        String u = HTTP.uri();
        bool open = (u == "/" || u == "/index.html" || isDashFile(u));
        if (!open && !requireAuth()) return;
        handleNotFound();
    });
}

////////////////////////////////
// Utils to return HTTP codes, and determine content-type

void replyOK() {
    HTTP.send(200, FPSTR(TEXT_PLAIN), "");
}

void replyOKWithMsg(String msg) {
    HTTP.send(200, FPSTR(TEXT_PLAIN), msg);
}

void replyNotFound(String msg) {
    HTTP.send(404, FPSTR(TEXT_PLAIN), msg);
}

void replyBadRequest(String msg) {
    //    DBG_OUTPUT_PORT.println(msg);
    HTTP.send(400, FPSTR(TEXT_PLAIN), msg + "\r\n");
}

void replyServerError(String msg) {
    //    DBG_OUTPUT_PORT.println(msg);
    HTTP.send(500, FPSTR(TEXT_PLAIN), msg + "\r\n");
}

/*
   Return the FS type, status and size info
*/
void handleStatus() {
    //    DBG_OUTPUT_PORT.println("handleStatus");
    String json;
    json.reserve(128);

    json = "{\"type\":\"";
    json += FS_NAME;
    json += "\", \"isOk\":";

#ifdef ESP8266
    FSInfo fs_info;

    FileFS.info(fs_info);
    json += F("\"true\", \"totalBytes\":\"");
    json += fs_info.totalBytes;
    json += F("\", \"usedBytes\":\"");
    json += fs_info.usedBytes;
    json += "\"";
#endif
#ifdef ESP32
    json += F("\"true\", \"totalBytes\":\"");
    json += String(FileFS.totalBytes());
    json += F("\", \"usedBytes\":\"");
    json += String(FileFS.usedBytes());
    json += "\"";
#endif

    json += F(",\"unsupportedFiles\":\"");
    json += unsupportedFiles;
    json += "\"}";

    HTTP.send(200, "application/json", json);
}

void handleLocalOTA() {
  String page = "<form action='/localota' method='POST'><label for='server'>Server Address:</label><input type='text' name='server' value='http://192.168.1.2:5500'><input type='submit' value='Update'></form>";
  HTTP.send(200, "text/html", page);}


void handleCors() {
    HTTP.sendHeader("Access-Control-Allow-Origin", "*");
    HTTP.send(200);
  }
  
  void handleUpdateOTA() {
    if (!uploadAuthorized()) return;
    UpdateType typeOTAfile = FIRMWARE;
    HTTPUpload& upload = HTTP.upload();
    if (upload.filename != "firmware.bin"  && upload.filename != "littlefs.bin")
    {
        SerialPrint("E", F("OTA"), "Неверное имя файла: " + upload.filename);
        return;
    }
    if (upload.filename == "firmware.bin")
    {
        typeOTAfile = FIRMWARE;
    } else     if (upload.filename == "littlefs.bin")
    {
        typeOTAfile = FILESYSTEM;
    }
    #ifdef ESP8266
    size_t size = upload.totalSize;
    int updatePartition = (typeOTAfile == FIRMWARE)? U_FLASH : U_FS; //U_FS
    //#endif
    #else //ESP32
    size_t size = UPDATE_SIZE_UNKNOWN;
    int updatePartition = (typeOTAfile == FIRMWARE)? U_FLASH : U_SPIFFS; //U_FS
    #endif
    if (upload.status == UPLOAD_FILE_START) {
      //Serial.print("Начало загрузки: ");
      //Serial.println(upload.filename);
      SerialPrint("i", F("OTA"), "Начало загрузки файла: " + upload.filename);
      if (!Update.begin(size, updatePartition)) { // UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
        Update.end();
        SerialPrint("E", F("OTA"), "Ошибка: Недостаточно памяти");
        HTTP.send(500, "text/plain", "Ошибка: Недостаточно памяти");
        return;
      }
    }
    else if (upload.status == UPLOAD_FILE_WRITE) {
      if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
        Update.end();
        SerialPrint("E", F("OTA"), "Ошибка записи данных");
        HTTP.send(500, "text/plain", "Ошибка записи данных");
        return;
      }
    }
    else if (upload.status == UPLOAD_FILE_END) {
      if (Update.end(true)) { // true - перезагрузка после обновления
        SerialPrint("i", F("OTA"), "Обновление завершено");
        HTTP.send(200, "text/plain", "Обновление успешно");
        // после замены образа FS писать в неё нельзя: она смонтирована по старым данным
        if (typeOTAfile == FIRMWARE) saveValuesNow();
        ESP.restart();
      } else {
        Update.end();
        SerialPrint("E", F("OTA"), "Ошибка завершения обновления");
        HTTP.send(500, "text/plain", "Ошибка завершения обновления");
      }
    }
  }
void handleLocalOTA_Handler() {
    String serverValue = HTTP.arg("server");
    upgrade_firmware(3,serverValue);
}

#ifdef ESP32
String getContentType(String filename) {
    if (HTTP.hasArg("download")) {
        return "application/octet-stream";
    } else if (filename.endsWith(".htm")) {
        return "text/html";
    } else if (filename.endsWith(".html")) {
        return "text/html";
    } else if (filename.endsWith(".css")) {
        return "text/css";
    } else if (filename.endsWith(".js")) {
        return "application/javascript";
    } else if (filename.endsWith(".png")) {
        return "image/png";
    } else if (filename.endsWith(".gif")) {
        return "image/gif";
    } else if (filename.endsWith(".jpg")) {
        return "image/jpeg";
    } else if (filename.endsWith(".ico")) {
        return "image/x-icon";
    } else if (filename.endsWith(".xml")) {
        return "text/xml";
    } else if (filename.endsWith(".pdf")) {
        return "application/x-pdf";
    } else if (filename.endsWith(".zip")) {
        return "application/x-zip";
    } else if (filename.endsWith(".gz")) {
        return "application/x-gzip";
    }
    return "text/plain";
}
#endif

/*
   Read the given file from the filesystem and stream it back to the client
*/
bool handleFileRead(String path) {
    //    DBG_OUTPUT_PORT.println(String("handleFileRead: ") + path);
    if (path.endsWith("/")) {
        path += "index.html";
    }

    String contentType;
    if (HTTP.hasArg("download")) {
        contentType = F("application/octet-stream");
    } else {
#ifdef ESP32
        contentType = getContentType(path);
#endif
#ifdef ESP8266
        contentType = mime::getContentType(path);
#endif
    }

    if (!FileFS.exists(path)) {
        // File not found, try gzip version
        path = path + ".gz";
    }
    if (FileFS.exists(path)) {
        File file = FileFS.open(path, "r");
        if (HTTP.streamFile(file, contentType) != file.size()) {
            //           DBG_OUTPUT_PORT.println("Sent less data than expected!");
        }
        file.close();
        return true;
    }

    return false;
}

/*
   As some FS (e.g. LittleFS) delete the parent folder when the last child has been removed,
   return the path of the closest parent still existing
*/
String lastExistingParent(String path) {
 #ifndef LIBRETINY      
    while (!path.isEmpty() && !FileFS.exists(path)) 
 #else
     while (!path.length()==0 && !FileFS.exists(path)) 
 #endif      
    {
        if (path.lastIndexOf('/') > 0) {
            path = path.substring(0, path.lastIndexOf('/'));
        } else {
            path = String();  // No slash => the top folder does not exist
        }
    }
    //    DBG_OUTPUT_PORT.println(String("Last existing parent: ") + path);
    return path;
}

/*
   Handle a file upload request
*/
void handleFileUpload() {
    if (HTTP.uri() != "/edit") {
        return;
    }
    if (!uploadAuthorized()) return;
    HTTPUpload &upload = HTTP.upload();
    if (upload.status == UPLOAD_FILE_START) {
        String filename = upload.filename;
        // Make sure paths always start with "/"
        if (!filename.startsWith("/")) {
            filename = "/" + filename;
        }
        //        DBG_OUTPUT_PORT.println(String("handleFileUpload Name: ") + filename);
        uploadFile = FileFS.open(filename, "w");
        if (!uploadFile) {
            return replyServerError(F("CREATE FAILED"));
        }
        //        DBG_OUTPUT_PORT.println(String("Upload: START, filename: ") + filename);
    } else if (upload.status == UPLOAD_FILE_WRITE) {
        if (uploadFile) {
            size_t bytesWritten = uploadFile.write(upload.buf, upload.currentSize);
            if (bytesWritten != upload.currentSize) {
                return replyServerError(F("WRITE FAILED"));
            }
        }
        //        DBG_OUTPUT_PORT.println(String("Upload: WRITE, Bytes: ") + upload.currentSize);
    } else if (upload.status == UPLOAD_FILE_END) {
        if (uploadFile) {
            uploadFile.close();
        }
        //        DBG_OUTPUT_PORT.println(String("Upload: END, Size: ") + upload.totalSize);
    }
}

#if defined ESP8266 
void deleteRecursive(String path) {
    File file = FileFS.open(path, "r");
    bool isDir = file.isDirectory();
    file.close();

    // If it's a plain file, delete it
    if (!isDir) {
        FileFS.remove(path);
        return;
    }
    Dir dir = FileFS.openDir(path);
    while (dir.next()) {
        deleteRecursive(path + '/' + dir.fileName());
    }

    // Then delete the folder itself
    FileFS.rmdir(path);
}
#endif

#if defined ESP32 || defined LIBRETINY
struct treename {
    uint8_t type;
    char *name;
};

void deleteRecursive(String path) {
    fs::File dir = FileFS.open(path.c_str());

    if (!dir.isDirectory()) {
        Serial.printf("%s is a file\n", path);
        dir.close();
        Serial.printf("result of removing file %s: %d\n", path, FileFS.remove(path));
        return;
    }

    Serial.printf("%s is a directory\n", path);

    fs::File entry, nextentry;

    while (entry = dir.openNextFile()) {
        if (entry.isDirectory()) {
#if defined ESP32
            deleteRecursive(entry.path());
#elif defined LIBRETINY
            deleteRecursive(entry.fullName());
#endif
        } else {
            String tmpname = path + "/" + strdup(entry.name());  // buffer file name
            entry.close();
            Serial.printf("result of removing file %s: %d\n", tmpname, FileFS.remove(tmpname));
        }
    }

    dir.close();
    Serial.printf("result of removing directory %s: %d\n", path, FileFS.rmdir(path));
}
#endif
/*
   Handle a file deletion request
   Operation      | req.responseText
   ---------------+--------------------------------------------------------------
   Delete file    | parent of deleted file, or remaining ancestor
   Delete folder  | parent of deleted folder, or remaining ancestor
*/
void handleFileDelete() {
    String path = HTTP.arg(0);
    #ifndef LIBRETINY
    if (path.isEmpty() || path == "/") {
        return replyBadRequest("BAD PATH");
    }
    #else
    if (path.length()==0 || path == "/") {
        return replyBadRequest("BAD PATH");
    }
    #endif
    //    DBG_OUTPUT_PORT.println(String("handleFileDelete: ") + path);
    if (!FileFS.exists(path)) {
        return replyNotFound(FPSTR(FILE_NOT_FOUND));
    }
    deleteRecursive(path);

    replyOKWithMsg(lastExistingParent(path));
}

/*
   Handle the creation/rename of a new file
   Operation      | req.responseText
   ---------------+--------------------------------------------------------------
   Create file    | parent of created file
   Create folder  | parent of created folder
   Rename file    | parent of source file
   Move file      | parent of source file, or remaining ancestor
   Rename folder  | parent of source folder
   Move folder    | parent of source folder, or remaining ancestor
*/
void handleFileCreate() {
    String path = HTTP.arg("path");
    #ifndef LIBRETINY
    if (path.isEmpty()) {
        return replyBadRequest(F("PATH ARG MISSING"));
    }
    #else
    if (path.length()==0) {
        return replyBadRequest(F("PATH ARG MISSING"));
    }
    #endif
#ifdef USE_SPIFFS
    if (checkForUnsupportedPath(path).length() > 0) {
        return replyServerError(F("INVALID FILENAME"));
    }
#endif

    if (path == "/") {
        return replyBadRequest("BAD PATH");
    }
    if (FileFS.exists(path)) {
        return replyBadRequest(F("PATH FILE EXISTS"));
    }

    String src = HTTP.arg("src");
    #ifndef LIBRETINY
    if (src.isEmpty()) {
    #else
    if (src.length()==0) {
    #endif    
        // No source specified: creation
        //        DBG_OUTPUT_PORT.println(String("handleFileCreate: ") + path);
        if (path.endsWith("/")) {
            // Create a folder
            path.remove(path.length() - 1);
            if (!FileFS.mkdir(path)) {
                return replyServerError(F("MKDIR FAILED"));
            }
        } else {
            // Create a file
            File file = FileFS.open(path, "w");
            if (file) {
#ifdef ESP8266
                file.write((const char *)0);
#endif
#ifdef ESP32
                file.write(0);
#endif
#ifdef LIBRETINY
                file.write((uint8_t)0);
#endif
                file.close();
            } else {
                return replyServerError(F("CREATE FAILED"));
            }
        }
        if (path.lastIndexOf('/') > -1) {
            path = path.substring(0, path.lastIndexOf('/'));
        }
        replyOKWithMsg(path);
    } else {
        // Source specified: rename
        if (src == "/") {
            return replyBadRequest("BAD SRC");
        }
        if (!FileFS.exists(src)) {
            return replyBadRequest(F("SRC FILE NOT FOUND"));
        }

        //        DBG_OUTPUT_PORT.println(String("handleFileCreate: ") + path + " from " + src);

        if (path.endsWith("/")) {
            path.remove(path.length() - 1);
        }
        if (src.endsWith("/")) {
            src.remove(src.length() - 1);
        }
        if (!FileFS.rename(src, path)) {
            return replyServerError(F("RENAME FAILED"));
        }
        replyOKWithMsg(lastExistingParent(src));
    }
}

/*
   Return the list of files in the directory specified by the "dir" query string parameter.
   Also demonstrates the use of chunked responses.
*/
#ifdef ESP8266
void handleFileList() {
    if (!HTTP.hasArg("dir")) {
        return replyBadRequest(F("DIR ARG MISSING"));
    }

    String path = HTTP.arg("dir");
    if (path != "/" && !FileFS.exists(path)) {
        return replyBadRequest("BAD PATH");
    }

    //    DBG_OUTPUT_PORT.println(String("handleFileList: ") + path);
    Dir dir = FileFS.openDir(path);
    path.clear();

    // use HTTP/1.1 Chunked response to avoid building a huge temporary string
    if (!HTTP.chunkedResponseModeStart(200, "text/json")) {
        HTTP.send(505, F("text/html"), F("HTTP1.1 required"));
        return;
    }

    // use the same string for every line
    String output;
    output.reserve(64);
    while (dir.next()) {
#ifdef USE_SPIFFS
        String error = checkForUnsupportedPath(dir.fileName());
        if (error.length() > 0) {
            //            DBG_OUTPUT_PORT.println(String("Ignoring ") + error + dir.fileName());
            continue;
        }
#endif
        if (output.length()) {
            // send string from previous iteration
            // as an HTTP chunk
            HTTP.sendContent(output);
            output = ',';
        } else {
            output = '[';
        }

        output += "{\"type\":\"";
        if (dir.isDirectory()) {
            output += "dir";
        } else {
            output += F("file\",\"size\":\"");
            output += dir.fileSize();
        }

        output += F("\",\"name\":\"");
        // Always return names without leading "/"
        if (dir.fileName()[0] == '/') {
            output += &(dir.fileName()[1]);
        } else {
            output += dir.fileName();
        }

        output += "\"}";
    }

    // send last string
    output += "]";
    HTTP.sendContent(output);
    HTTP.chunkedResponseFinalize();
}
#endif

#if defined ESP32 
void handleFileList() {
    if (!HTTP.hasArg("dir")) {
        HTTP.send(500, "text/plain", "BAD ARGS");
        return;
    }

    String path = HTTP.arg("dir");
    if (path != "/" && !FileFS.exists(path)) {
        return replyBadRequest("BAD PATH");
    }
    //path = "/build/";
    Serial.println("handleFileList: " + path);
#if defined LIBRETINY
    File root = FileFS.open(path.c_str());
    //Dir root = FileFS.openDir(path);
    Serial.println("handleFileList FIRST OPEN  Name: " + String(root.name()));
#else
    File root = FileFS.open(path);
#endif    
    path = String();

    String output = "[";
    if (root.isDirectory()) {
        Serial.println("handleFileList IS DIR: " + String(root.name()));
       //root.close();
        File file = root.openNextFile();
        Serial.println("handleFileList openNextFile: " + String(file.name()));

        while (file) {
                  
            if (output != "[") {
                output += ',';
            }
            output += "{\"type\":\"";
            //         output += (file.isDirectory()) ? "dir" : "file";
            if (file.isDirectory()) {
                output += "dir";
            } else {
                output += F("file\",\"size\":\"");
                output += file.size();
            }

            output += "\",\"name\":\"";
            output += String(file.name());
            output += "\"}";
            file = root.openNextFile();
        }
    }
    output += "]";
    HTTP.send(200, "text/json", output);
}
#endif

#if defined LIBRETINY
void handleFileList() {
    if (!HTTP.hasArg("dir")) {
        HTTP.send(500, "text/plain", "BAD ARGS");
        return;
    }
    String path = HTTP.arg("dir");
    if (path != "/" && !FileFS.exists(path)) {
        return replyBadRequest("BAD PATH");
    }
FileFS.open(path.c_str());
    lfs_dir_t dir;
    struct lfs_info info;
    int err = lfs_dir_open(FileFS.getFS(), &dir, path.c_str());
    if (err) {
        HTTP.send(500, "text/plain", "FAIL OPEN DIR");
        return;
    }
    String output = "[";
    while (true) {
        int res = lfs_dir_read(FileFS.getFS(), &dir, &info);
        if (res < 0) {
            lfs_dir_close(FileFS.getFS(), &dir);
            return ;
        }
        
        if (!res) {
            break;
        }
        
        Serial.printf("%s %d", info.name, info.type);

        if (output != "[") {
            output += ',';
        }
            output += "{\"type\":\"";
            //         output += (file.isDirectory()) ? "dir" : "file";
        if (info.type == LFS_TYPE_DIR) {
            output += "dir";
        } else {
            output += F("file\",\"size\":\"");
            output += info.size;
        }

        output += "\",\"name\":\"";
        output += String(info.name);
        output += "\"}";
        //file = root.openNextFile();

    }

    err = lfs_dir_close(FileFS.getFS(), &dir);
    if (err) {
        HTTP.send(500, "text/plain", "FAIL CLOSE DIR");
        return;
    }

    output += "]";
    HTTP.send(200, "text/json", output);
}
#endif
/*
   The "Not Found" handler catches all URI not explicitly declared in code
   First try to find and return the requested file from the filesystem,
   and if it fails, return a 404 page with debug information
*/
void handleNotFound() {
#ifdef ESP8266
    String uri = ESP8266WebServer::urlDecode(HTTP.uri());  // required to read paths with blanks
#endif
#ifdef ESP32
    String uri = WebServer::urlDecode(HTTP.uri());  // required to read paths with blanks
#endif
#ifdef LIBRETINY
    String uri = WebServer::urlDecode(HTTP.uri());  // required to read paths with blanks
#endif
    if (handleFileRead(uri)) {
        return;
    }

    // Dump debug data
    String message;
    message.reserve(100);
    message = F("Error: File not found\n\nURI: ");
    message += uri;
    message += F("\nMethod: ");
    message += (HTTP.method() == HTTP_GET) ? "GET" : "POST";
    message += F("\nArguments: ");
    message += HTTP.args();
    message += '\n';
    for (uint8_t i = 0; i < HTTP.args(); i++) {
        message += F(" NAME:");
        message += HTTP.argName(i);
        message += F("\n VALUE:");
        message += HTTP.arg(i);
        message += '\n';
    }
    message += "path=";
    message += HTTP.arg("path");
    message += '\n';
    //    DBG_OUTPUT_PORT.print(message);

    return replyNotFound(message);
}

/*
   This specific handler returns the index.htm (or a gzipped version) from the /edit folder.
   If the file is not present but the flag INCLUDE_FALLBACK_INDEX_HTM has been set, falls back to the version
   embedded in the program code.
   Otherwise, fails with a 404 page with debug information
*/
void handleGetEdit() {
    if (handleFileRead(F("/edit.htm"))) {
        return;
    }

#ifdef INCLUDE_FALLBACK_INDEX_HTM
    server.sendHeader(F("Content-Encoding"), "gzip");
    server.send(200, "text/html", index_htm_gz, index_htm_gz_len);
#else
    replyNotFound(FPSTR(FILE_NOT_FOUND));
#endif
}

#endif
