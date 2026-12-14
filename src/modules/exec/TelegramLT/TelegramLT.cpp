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

class TelegramLT : public IoTItem {
   public:
    String _prevMsg = "";
    String _token;   // ключ клиента для моста
    String _chatID;  // не используется мостом, оставлен для совместимости
    unsigned long _minInterval = 10000;  // минимальный интервал между отправками, мс
    unsigned long _lastSend = 0;
    bool _sentOnce = false;

    // последнее недоставленное сообщение, повторяется из loop()
    static const uint8_t RETRY_MAX = 3;
    String _retryMsg = "";
    uint8_t _retryLeft = 0;  // сколько попыток осталось, 0 - повторять нечего
    unsigned long _retryStart = 0;
    unsigned long _retryDelay = 0;

    void scheduleRetry(const String &msg, uint8_t attempts, unsigned long delayMs) {
        _retryMsg = attempts ? msg : String("");
        _retryLeft = attempts;
        _retryStart = millis();
        _retryDelay = delayMs;
    }

    TelegramLT(String parameters) : IoTItem(parameters) {
        jsonRead(parameters, "token", _token);
        jsonRead(parameters, "chatID", _chatID);
        int sec = 10;
        jsonRead(parameters, "interval", sec);
        if (sec < 0) sec = 0;
        _minInterval = (unsigned long)sec * 1000UL;
    }

    void sendTelegramMsg(bool often, String msg) {
        if (_sentOnce && (millis() - _lastSend) < _minInterval) return;  // слишком часто: сообщение пропускается
        if (!often && (_prevMsg == msg || (_retryLeft && _retryMsg == msg))) return;  // уже доставлено или ждёт повторной отправки
        if (!isNetworkActive()) {
            scheduleRetry(msg, RETRY_MAX, 0);  // отправим, когда появится сеть
            return;
        }
        _sentOnce = true;
        _lastSend = millis();
        if (!postMsg(msg)) scheduleRetry(msg, RETRY_MAX, 30000UL);
    }

    // отправка с ожиданием ответа, true - сервер подтвердил доставку
    bool postMsg(const String &msg) {
        WiFiClient client;
        HTTPClient http;
        http.setTimeout(8000);
        http.begin(client, TGLT_RELAY_URL);
        http.addHeader(F("Content-Type"), F("application/x-www-form-urlencoded"));
        String httpRequestData = String(F("url=https://api.telegram.org/bot")) + _token + F("/sendmessage?chat_id=") + _chatID + "&text=" + tgltUrlEncode(msg);
        int httpResponseCode = http.POST(httpRequestData);
        String payload = http.getString();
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
        return ok;
    }

    void loop() {
        IoTItem::loop();
        if (!_retryLeft || millis() - _retryStart < _retryDelay) return;
        if (!isNetworkActive() || (_sentOnce && millis() - _lastSend < _minInterval)) return;

        String msg = _retryMsg;
        uint8_t left = _retryLeft - 1;
        unsigned long nextDelay = _retryDelay ? _retryDelay * 2 : 30000UL;
        bool ok = postMsg(msg);
        if (ok) left = 0;
        else if (!left) SerialPrint("E", F("Telegram"), String(F("message not delivered: ")) + msg);
        scheduleRetry(msg, left, nextDelay);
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
