#include "Global.h"
#include "classes/IoTItem.h"

// Адрес собственного моста уведомлений (служба tgrelay на сервере).
// Поле «token» модуля теперь содержит КЛЮЧ клиента, выданный ботом-администратором,
// а не токен Telegram-бота. Настоящий токен хранится только на сервере.
// Впишите сюда адрес своего сервера, без него сообщения не отправляются.
#define TGLT_RELAY_URL "http://your-server.invalid:8085/telegram"

// Кодирует текст для передачи в теле запроса (UTF-8 -> %XX).
static String tgltUrlEncode(const String &s) {
    static const char hex[] = "0123456789ABCDEF";
    String out;
    out.reserve(s.length() * 3);
    for (size_t i = 0; i < s.length(); i++) {
        uint8_t c = (uint8_t)s[i];
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// Имя сервера из TGLT_RELAY_URL проверяем с коротким ожиданием. Если интернета нет, DNS без этого ждал бы
// до 10 с, и всё это время плата ничего бы не делала. Успешный ответ DNS запоминается, и HTTPClient его не ждёт
static bool tgltServerFound() {
#ifdef ESP8266
    String url(TGLT_RELAY_URL);
    int from = url.indexOf(F("://"));
    from = from < 0 ? 0 : from + 3;
    int to = url.indexOf('/', from);
    String host = url.substring(from, to < 0 ? url.length() : to);
    int colon = host.indexOf(':');
    if (colon >= 0) host.remove(colon);
    IPAddress ip;
    return WiFi.hostByName(host.c_str(), ip, 2000) == 1;
#else
    return true;
#endif
}

class TelegramLT : public IoTItem {
   public:
    String _prevMsg = "";
    String _token;   // ключ клиента для моста
    String _chatID;  // не используется мостом, оставлен для совместимости
    unsigned long _minInterval = 10000;  // минимальный интервал между отправками, мс

    // Сообщения ждут отправки в очереди. Раньше второе сообщение за 10 с молча выбрасывалось, и тревога могла пропасть.
    // Одинаковые сообщения в очередь второй раз не попадают, поэтому сценарий, который шлёт одно и то же часто,
    // очередь не забьёт
    static const uint8_t QUEUE_MAX = 5;
    static const uint8_t TRIES_MAX = 4;
    static const unsigned long PAUSE_NO_SERVER = 300000UL;  // сервер недоступен: следующая попытка через 5 минут
    std::vector<String> _queue;
    uint8_t _tries = 0;            // сколько раз пробовали отправить первое сообщение очереди
    unsigned long _lastTry = 0;
    unsigned long _wait = 0;       // сколько ждать после _lastTry до следующей попытки
    bool _fullLogged = false;

    TelegramLT(String parameters) : IoTItem(parameters) {
        jsonRead(parameters, "token", _token);
        jsonRead(parameters, "chatID", _chatID);
        int sec = 10;
        jsonRead(parameters, "interval", sec);
        if (sec < 0) sec = 0;
        _minInterval = (unsigned long)sec * 1000UL;
    }

    void sendTelegramMsg(bool often, String msg) {
        if (!often && _prevMsg == msg) return;  // уже доставлено
        for (auto &m : _queue)
            if (m == msg) return;  // уже ждёт отправки
        if (_queue.size() >= QUEUE_MAX) {
            if (!_fullLogged) SerialPrint("E", F("Telegram"), String(F("очередь заполнена, сообщение не отправлено: ")) + msg);
            _fullLogged = true;
            return;
        }
        _fullLogged = false;
        _queue.push_back(msg);
        trySend();
    }

    // 1 - сервер подтвердил доставку, 0 - сервер ответил ошибкой, -1 - сервер недоступен
    int postMsg(const String &msg) {
        if (!tgltServerFound()) {
            SerialPrint("E", F("Telegram"), F("сервер не найден (нет интернета?)"));
            return -1;
        }
        WiFiClient client;
        HTTPClient http;
        http.setTimeout(3000);  // соединение и ожидание ответа: дольше плата стоять не должна
        http.begin(client, TGLT_RELAY_URL);
        http.addHeader(F("Content-Type"), F("application/x-www-form-urlencoded"));
        String httpRequestData = String(F("url=https://api.telegram.org/bot")) + _token + F("/sendmessage?chat_id=") + _chatID + "&text=" + tgltUrlEncode(msg);
        int httpResponseCode = http.POST(httpRequestData);
        String payload = httpResponseCode > 0 ? http.getString() : String();
        http.end();
        SerialPrint("<-", F("Telegram"), "chat ID: " + _chatID + ", msg: " + msg);
        SerialPrint("->", F("Telegram"), "chat ID: " + _chatID + F(", server: ") + httpResponseCode);

        bool ok = strstr(payload.c_str(), "{\"ok\":true") != nullptr;
        if (ok)
            _prevMsg = msg;  // запоминаем только доставленное, иначе повтор после сбоя блокируется
        else
            Serial.printf_P(PSTR("Telegram error, msg from server: %s\n"), payload.c_str());
        value.valD = ok ? 1 : 0;
        regEvent(value.valD, payload);
        return ok ? 1 : (httpResponseCode > 0 ? 0 : -1);
    }

    void trySend() {
        if (_queue.empty()) return;
        if (_lastTry && millis() - _lastTry < max(_wait, _minInterval)) return;
        if (!isNetworkActive()) return;  // отправим, когда появится сеть
        _lastTry = millis();
        if (!_lastTry) _lastTry = 1;
        int res = postMsg(_queue[0]);
        if (res == 1) {
            _tries = 0;
            _wait = 0;
        } else {
            _tries++;
            _wait = res < 0 ? PAUSE_NO_SERVER : 30000UL * _tries;
            if (_tries < TRIES_MAX) return;
            SerialPrint("E", F("Telegram"), String(F("message not delivered: ")) + _queue[0]);
            _tries = 0;
        }
        _queue.erase(_queue.begin());
    }

    void loop() {
        IoTItem::loop();
        trySend();
    }

    IoTValue execute(String command, std::vector<IoTValue> &param) {
        if (param.size() == 1) {
            String strTmp;
            if (param[0].isDecimal && param[0].valS == "")
                strTmp = String(param[0].valD);
            else
                strTmp = param[0].valS;

            if (command == "sendMsg") {
                if (param.size()) {
                    sendTelegramMsg(false, strTmp);
                }
            } else if (command == "sendOftenMsg") {
                if (param.size()) {
                    sendTelegramMsg(true, strTmp);
                }
            }
        }
        return {};
    }

    IoTItem *getTlgrmDriver()
    {
        return this;
    }

    ~TelegramLT() {
        tlgrmItem = nullptr;
    };
};

void *getAPI_TelegramLT(String subtype, String param) {
    if (subtype == F("TelegramLT")) {
        return new TelegramLT(param);
    } else {
        return nullptr;
    }
}
