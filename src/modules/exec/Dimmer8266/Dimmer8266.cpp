#include "Global.h"
#include "classes/IoTItem.h"
#include "Arduino.h"

// Фазовый диммер (симистор) для ESP8266 с детектором нуля на PC817.
// Значение 0..100 (%). 0 = выкл. Только один экземпляр на устройство.
//
// mode = 1: оптрон видит только одну полуволну (один светодиод + диод) —
//           импульс раз за ПЕРИОД, вторая полуволна открывается ровно через полпериода.
// mode = 0: импульс на каждую полуволну (диодный мост / встречные светодиоды).

namespace {
volatile uint32_t g_pm = 0;          // мощность в промилле 0..1000 (с учётом минимума)
volatile uint32_t g_halfUs = 10000;  // длина полупериода сети, мкс (измеряется)
volatile uint32_t g_lastZc = 0;
volatile int32_t g_shift = 0;        // поправка на смещение импульса детектора, мкс (может быть < 0)
volatile uint32_t g_zcCount = 0;
volatile uint8_t g_phase = 0;        // 0 - ждём первое открытие, 1 - второе (только mode 1)
volatile uint32_t g_minDt = 12000;   // защита от дребезга, мкс
volatile uint32_t g_dtLo = 14000, g_dtHi = 26000;  // допустимый интервал между импульсами, мкс
volatile uint8_t g_div = 2;          // 2 - интервал это период, 1 - интервал это полупериод
volatile bool g_perPeriod = true;
volatile uint32_t g_pulseUs = 200;   // длительность импульса на управляющий электрод, мкс
volatile uint8_t g_zcLevel = HIGH;   // ожидаемый уровень на входе в момент прерывания
volatile uint8_t g_triacOn = HIGH;   // уровень, открывающий симистор (inv = 1 - LOW)
uint8_t g_triacPin = 12;
uint8_t g_zcPin = 14;

const uint32_t T_MIN = 300;   // мин. задержка (макс. мощность), мкс
const uint32_t T_END = 600;   // запас до конца полупериода, мкс
}  // namespace

// Сработал таймер: импульс на управляющий электрод симистора
void IRAM_ATTR dimFireISR() {
    if (g_perPeriod && g_phase == 0) {
        g_phase = 1;
        timer1_write(g_halfUs * 5);  // второе открытие ровно через полпериода
    }
    digitalWrite(g_triacPin, g_triacOn);
    delayMicroseconds(g_pulseUs);
    digitalWrite(g_triacPin, !g_triacOn);
}

// Импульс детектора нуля: взводим таймер на угол открытия
void IRAM_ATTR dimZcISR() {
    uint32_t now = micros();
    uint32_t dt = now - g_lastZc;
    if (dt < g_minDt) return;                    // дребезг / помеха
    if (digitalRead(g_zcPin) != g_zcLevel) return;  // фронт не тот (ложное срабатывание)
    g_lastZc = now;
    if (dt >= g_dtLo && dt <= g_dtHi) g_halfUs = (g_halfUs * 7 + dt / g_div) / 8;
    g_zcCount++;
    g_phase = 0;

    uint32_t pm = g_pm;
    if (pm == 0) return;
    int32_t span = (int32_t)g_halfUs - (int32_t)T_MIN - (int32_t)T_END;
    int32_t d = (int32_t)T_MIN + (int32_t)(((1000 - pm) * (uint32_t)span) / 1000) + g_shift;
    if (d < 100) d = 100;
    if (d > (int32_t)g_halfUs - 200) d = (int32_t)g_halfUs - 200;
    timer1_write((uint32_t)d * 5);  // DIV16: 5 тиков на мкс
}

class Dimmer8266 : public IoTItem {
   private:
    int _zc = 0, _triac = 12, _edge = 1, _minPwr = 40, _shift = 500, _mains = 50, _mode = 1, _pulse = 200;
    int _inv = 0;
    float _failPwr = 100;    // мощность, если пришло не число (nan): например, обрыв датчика в формуле сценария
    int _zcHold = 0;         // 1 - без импульсов детектора нуля держать симистор открытым (полная мощность)
    uint32_t _lastCount = 0;
    uint32_t _seenCount = 0;
    unsigned long _zcAt = 0, _checkAt = 0;
    bool _zcLost = false;

    void triacOff() { digitalWrite(_triac, _inv ? HIGH : LOW); }

    void applyPower(float v) {
        if (isnan(v)) v = _failPwr;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        if (v < 1) {
            g_pm = 0;  // выключено
            triacOff();
        } else {
            float eff = _minPwr + v * (100 - _minPwr) / 100.0f;  // 1..100% -> minPwr..100%
            g_pm = (uint32_t)(eff * 10);
        }
    }

   public:
    Dimmer8266(String parameters) : IoTItem(parameters) {
        _interval = _interval / 1000;

        jsonRead(parameters, "zc", _zc);
        jsonRead(parameters, "triac", _triac);
        jsonRead(parameters, "edge", _edge);
        jsonRead(parameters, "minPwr", _minPwr);
        jsonRead(parameters, "shift", _shift);
        jsonRead(parameters, "mains", _mains);
        jsonRead(parameters, "mode", _mode);
        jsonRead(parameters, "pulse", _pulse);
        jsonRead(parameters, "inv", _inv, false);
        jsonRead(parameters, "failPwr", _failPwr, false);
        jsonRead(parameters, "zcHold", _zcHold, false);
        if (_pulse < 20 || _pulse > 1000) _pulse = 200;
        g_pulseUs = _pulse;
        if (_mains < 40 || _mains > 70) _mains = 50;
        if (_minPwr < 0 || _minPwr > 90) _minPwr = 40;

        g_triacPin = _triac;
        g_zcPin = _zc;
        g_shift = _shift;
        g_halfUs = 1000000UL / (2 * _mains);
        g_perPeriod = (_mode != 0);
        g_div = g_perPeriod ? 2 : 1;
        g_minDt = g_perPeriod ? 12000 : 6000;
        g_dtLo = g_perPeriod ? 14000 : 7000;
        g_dtHi = g_perPeriod ? 26000 : 13000;
        g_zcLevel = _edge ? HIGH : LOW;
        g_triacOn = _inv ? LOW : HIGH;

        triacOff();  // уровень задаём до включения выхода, чтобы симистор не открылся на мгновение
        pinMode(_triac, OUTPUT);
        triacOff();
        _zcAt = millis();
        pinMode(_zc, _zc == 0 ? INPUT : INPUT_PULLUP);

        applyPower(value.valD);

        timer1_isr_init();
        timer1_attachInterrupt(dimFireISR);
        timer1_enable(TIM_DIV16, TIM_EDGE, TIM_SINGLE);
        attachInterrupt(digitalPinToInterrupt(_zc), dimZcISR, _edge ? RISING : FALLING);
    }

    // Если int > 0 (мс) — пишет в лог диагностику детектора
    void doByInterval() {
        uint32_t c = g_zcCount;
        uint32_t cnt = c - _lastCount;
        _lastCount = c;
        SerialPrint("i", F("Dimmer8266"), String(F("ZC импульсов: ")) + String(cnt) + F(", полупериод, мкс: ") + String(g_halfUs));
    }

    // Детектор нуля: без его импульсов симистор не открывается, а значение показывает, что вентилятор крутится
    void loop() {
        IoTItem::loop();
        unsigned long now = millis();
        if (now - _checkAt < 250) return;
        _checkAt = now;
        uint32_t c = g_zcCount;
        if (c != _seenCount) {
            _seenCount = c;
            _zcAt = now;
            if (_zcLost) {
                _zcLost = false;
                SerialPrint("I", F("Dimmer8266"), F("импульсы детектора нуля появились"), _id);
                if (_zcHold && g_pm) triacOff();  // дальше открывает прерывание
            }
            return;
        }
        if (g_pm == 0) {
            _zcAt = now;  // при нулевой мощности импульсы не нужны
            return;
        }
        if (now - _zcAt < 1000) return;
        if (!_zcLost) {
            _zcLost = true;
            SerialPrint("E", F("Dimmer8266"), _zcHold ? F("нет импульсов детектора нуля, симистор открыт постоянно") : F("нет импульсов детектора нуля, симистор не открывается"), _id);
        }
        if (_zcHold) digitalWrite(_triac, g_triacOn);
    }

    void setValue(const IoTValue& Value, bool genEvent = true) {
        value = Value;
        applyPower(value.valD);
        regEvent(value.valD, F("Dimmer8266"), false, genEvent);
    }

    ~Dimmer8266() {
        detachInterrupt(digitalPinToInterrupt(_zc));
        timer1_disable();
        g_pm = 0;
        triacOff();
    }
};

void* getAPI_Dimmer8266(String subtype, String param) {
    if (subtype == F("Dimmer8266")) {
        return new Dimmer8266(param);
    } else {
        return nullptr;
    }
}
