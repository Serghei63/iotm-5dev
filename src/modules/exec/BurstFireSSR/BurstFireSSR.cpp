#include "Global.h"
#include "classes/IoTItem.h"
#include "Arduino.h"

extern IoTGpio IoTgpio;

// Общие для ISR переменные — по тем же причинам, что и в инструкции про
// работу с внешними библиотеками: ISR должен быть свободной функцией,
// член класса сюда не воткнуть напрямую
static volatile int _targetPercent = 0;
static volatile int _accumulator = 0;
static int _ssrPin = -1;
static volatile uint8_t _ssrOn = HIGH;  // уровень, включающий SSR (inv = 1 - LOW)
static volatile uint32_t _lastZcUs = 0;

void IRAM_ATTR zc_isr() {
    // Импульсы чаще полупериода 60 Гц (8,3 мс) - помеха: иначе мощность получится больше заданной
    uint32_t now = micros();
    if (now - _lastZcUs < 7000) return;
    _lastZcUs = now;
    _accumulator += _targetPercent;
    if (_accumulator >= 100) {
        digitalWrite(_ssrPin, _ssrOn);
        _accumulator -= 100;
    } else {
        digitalWrite(_ssrPin, !_ssrOn);
    }
}

class BurstFireSSR : public IoTItem {
  private:
    int _gatePin;
    int _zcPin;
    int _inv = 0;
    float _failPwr = 0;  // мощность, если пришло не число (nan)

    int percent(float v) {
        if (isnan(v)) v = _failPwr;
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        return (int)v;
    }

  public:
    BurstFireSSR(String parameters): IoTItem(parameters) {
        jsonRead(parameters, "gatePin", _gatePin);
        jsonRead(parameters, "zcPin", _zcPin);
        jsonRead(parameters, "inv", _inv, false);
        jsonRead(parameters, "failPwr", _failPwr, false);

        _ssrPin = _gatePin;
        _ssrOn = _inv ? LOW : HIGH;
        digitalWrite(_gatePin, !_ssrOn);  // уровень задаём до включения выхода, чтобы SSR не включился на мгновение
        IoTgpio.pinMode(_gatePin, OUTPUT);
        digitalWrite(_gatePin, !_ssrOn);
        pinMode(_zcPin, INPUT);
        // RISING — если опопара даёт один импульс за переход; если у вас
        // пульс на оба перехода (и +, и -), тоже подойдёт RISING, просто
        // интервал между срабатываниями будет ~10мс вместо ~20мс —
        // проверьте осциллографом/логическим анализатором, если есть
        attachInterrupt(digitalPinToInterrupt(_zcPin), zc_isr, RISING);

        _targetPercent = percent(value.valD);
    }

    void setValue(const IoTValue& Value, bool genEvent = true) {
        value = Value;
        _targetPercent = percent(value.valD);
        value.valD = _targetPercent;
        regEvent(value.valD, "BurstFireSSR", false, genEvent);
    }

    // Элемент удалили из конфигурации: прерывание больше не придёт, поэтому выход выключаем сами,
    // иначе нагрузка, включённая в этот момент, осталась бы включённой навсегда
    ~BurstFireSSR() {
        detachInterrupt(digitalPinToInterrupt(_zcPin));
        _targetPercent = 0;
        _accumulator = 0;
        digitalWrite(_gatePin, !_ssrOn);
    }
};

void* getAPI_BurstFireSSR(String subtype, String param) {
    if (subtype == F("BurstFireSSR")) {
        return new BurstFireSSR(param);
    } else {
        return nullptr;
    }
}