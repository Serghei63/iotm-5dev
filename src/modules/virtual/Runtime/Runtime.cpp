#include "Global.h"
#include "classes/IoTItem.h"

// Счётчик времени работы: сколько времени был включён другой элемент (кнопка, реле, насос, котёл).
// Идея и первая версия модуля - Serghei Crasnicov. Здесь добавлены обнуление каждые сутки, неделю или месяц,
// показ числом часов (для графиков и сценариев) и хранение вместе с остальными сохраняемыми значениями.

#define RUNTIME_POLL_MS 500UL          // как часто проверяем, включён ли элемент
#define RUNTIME_SAVE_MS 600000UL       // пока элемент включён, сохраняем раз в 10 минут: бережём flash
#define RUNTIME_SAVE_STOP_MS 60000UL   // при выключении сохраняем сразу, но не чаще раза в минуту

class Runtime : public IoTItem {
   private:
    enum Period : uint8_t { TOTAL, DAY, WEEK, MONTH };

    uint32_t _targetHash = 0;
    float _level = 0;         // элемент считается включённым, если его значение больше этого
    Period _period = TOTAL;
    bool _asNumber = false;   // показывать число часов, а не "ч:мм"

    uint32_t _seconds = 0;    // наработка за текущий период
    uint32_t _prev = 0;       // за прошлый период, а без периода - до последнего сброса
    uint32_t _key = 0;        // номер текущего периода, 0 - ещё неизвестен

    bool _timeKnown = false;  // после включения платы время уже было известно
    uint32_t _early = 0;      // сколько из _seconds накопилось после включения, пока время было неизвестно

    bool _active = false;
    unsigned long _lastMs = 0;
    unsigned long _restMs = 0;  // ещё не набравшиеся до секунды миллисекунды
    bool _dirty = false;        // есть несохранённая наработка
    unsigned long _savedAt = 0;
    uint32_t _shown = UINT32_MAX;  // какая наработка показана последней, в секундах

    bool isTargetOn() {
        IoTItem* item = findIoTItem(_targetHash);
        if (!item) return false;
        float val = item->value.isDecimal ? item->value.valD : item->value.valS.toFloat();
        return val > _level;
    }

    uint32_t periodKey() {
        switch (_period) {
            case DAY:
                return _time_local.days;
            case WEEK:
                return (_time_local.days + 3) / 7;  // неделя начинается с понедельника
            case MONTH:
                return _time_local.year * 12 + _time_local.month;
            default:
                return 0;
        }
    }

    // Ключ в values.json. Не сам id: по нему ядро при needSave ищет готовое значение и показало бы служебную строку
    String storeKey() { return String(F("rt_")) + _id; }

    // состояние хранится одной строкой: секунды;номер периода;секунды прошлого периода
    void save() {
        char buf[40];
        snprintf(buf, sizeof(buf), "%lu;%lu;%lu", (unsigned long)_seconds, (unsigned long)_key, (unsigned long)_prev);
        jsonWriteStr_(valuesFlashJson, storeKey(), buf);
        needSaveValues = true;
        _dirty = false;
        _savedAt = millis();
    }

    void restore() {
        String saved;
        if (!jsonRead(valuesFlashJson, storeKey(), saved, false)) return;
        int first = saved.indexOf(';');
        int second = first < 0 ? -1 : saved.indexOf(';', first + 1);
        if (second < 0) return;
        _seconds = strtoul(saved.c_str(), nullptr, 10);
        _key = strtoul(saved.c_str() + first + 1, nullptr, 10);
        _prev = strtoul(saved.c_str() + second + 1, nullptr, 10);
    }

    static String clock(uint32_t seconds) {
        char buf[20];
        snprintf(buf, sizeof(buf), "%lu:%02lu", (unsigned long)(seconds / 3600), (unsigned long)(seconds / 60 % 60));
        return buf;
    }

    // наименьшее заметное изменение показания: минута или 0,01 часа
    uint32_t unit() { return _asNumber ? 36 : 60; }

    // Показываем, только если наработка перешла через очередной шаг (в секундах), 0 - показать в любом случае
    void show(uint32_t step, bool genEvent = true) {
        if (step && _seconds / step == _shown / step) return;
        _shown = _seconds;
        if (_asNumber) {
            value.isDecimal = true;
            regEvent(_seconds / 3600.0f, F("Runtime"), false, genEvent);
        } else {
            value.isDecimal = false;
            value.valS = clock(_seconds);
            regEvent(value.valS, F("Runtime"), false, genEvent);
        }
    }

    // прибавить время, прошедшее с прошлой проверки, и узнать, включён ли элемент сейчас
    void track() {
        unsigned long now = millis();
        if (_active) {
            _restMs += now - _lastMs;
            if (_restMs >= 1000) {
                uint32_t add = _restMs / 1000;
                _restMs %= 1000;
                _seconds += add;
                if (!_timeKnown) _early += add;
                _dirty = true;
            }
        }
        _lastMs = now;

        bool active = isTargetOn();
        if (active == _active) return;
        _active = active;
        if (active) return;
        show(unit());
        if (_dirty && now - _savedAt >= RUNTIME_SAVE_STOP_MS) save();
    }

    void checkPeriod() {
        if (_period == TOTAL || !_time_isTrust) return;
        uint32_t early = _timeKnown ? 0 : _early;
        _timeKnown = true;
        uint32_t key = periodKey();
        if (key == _key) return;
        if (_key && key + 1 == _key) return;  // часы подвели немного назад, период прежний
        if (_key) {
            // Плата могла быть выключена в полночь. То, что накопилось после включения, относится уже к новому
            // периоду. Если пропущен целый период, за прошлый наработки нет
            _prev = key == _key + 1 ? _seconds - early : 0;
            _seconds = early;
        }
        _key = key;
        save();
        show(0);
    }

    void setSeconds(uint32_t seconds, bool genEvent) {
        track();
        _restMs = 0;
        _early = 0;
        _seconds = seconds;
        save();
        show(0, genEvent);
    }

   public:
    Runtime(const String& parameters) : IoTItem(parameters) {
        _needSave = false;  // сохраняем сами: в values.json нужна не строка для показа, а точные секунды

        String text;
        jsonRead(parameters, F("target"), text);
        _targetHash = hashFNV1a(text);
        jsonRead(parameters, F("level"), _level, false);
        int number = 0;  // читаем как число: строку "0" из веб-интерфейса логический тип понял бы как true
        jsonRead(parameters, F("asNumber"), number, false);
        _asNumber = number != 0;
        text = "";
        jsonRead(parameters, F("period"), text, false);
        if (text == F("day") || text == F("сутки") || text == F("день"))
            _period = DAY;
        else if (text == F("week") || text == F("неделя"))
            _period = WEEK;
        else if (text == F("month") || text == F("месяц"))
            _period = MONTH;

        restore();
        value.isDecimal = _asNumber;
        if (_asNumber)
            value.valD = _seconds / 3600.0f;
        else
            value.valS = clock(_seconds);
        _lastMs = _savedAt = millis();
    }

    void loop() {
        if (millis() - _lastMs >= RUNTIME_POLL_MS) {
            track();
            checkPeriod();
            // Шаг считаем по самой наработке, а не по таймеру, иначе показание отставало бы почти на минуту
            uint32_t step = _interval / 1000;
            show(step > unit() ? step : unit());
            if (_dirty && millis() - _savedAt >= RUNTIME_SAVE_MS) save();
        }
    }

    void doByInterval() { show(0); }  // вызывается только из сценария

    // включение и выключение по событию замечаем сразу, не дожидаясь проверки
    void onRegEvent(IoTItem* item) {
        if (item->getIDHash() == _targetHash) track();
    }

    // вызывается перед перезагрузкой и сохранением конфигурации
    void onSaveValues() {
        track();
        if (_dirty) save();
    }

    // Присваивание из сценария или веб-интерфейса задаёт наработку: число часов или "ч:мм"
    void setValue(const IoTValue& Value, bool genEvent = true) {
        float hours = Value.valD;
        if (!Value.isDecimal) {
            hours = Value.valS.toFloat();
            int colon = Value.valS.indexOf(':');
            if (colon >= 0) hours += Value.valS.substring(colon + 1).toFloat() / 60;
        }
        setSeconds(hours > 0 ? (uint32_t)(hours * 3600 + 0.5f) : 0, genEvent);
    }

    IoTValue execute(String command, std::vector<IoTValue>& param) {
        IoTValue result;
        track();
        if (command == F("reset")) {
            if (_period == TOTAL) _prev = _seconds;
            setSeconds(0, true);
        } else if (command == F("hours")) {
            result.valD = _seconds / 3600.0f;
        } else if (command == F("minutes")) {
            result.valD = _seconds / 60;
        } else if (command == F("prev")) {
            result.valD = _prev / 3600.0f;
        }
        return result;
    }
};

void* getAPI_Runtime(String subtype, String param) {
    if (subtype == F("Runtime")) {
        return new Runtime(param);
    } else {
        return nullptr;
    }
}
