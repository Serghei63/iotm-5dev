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

void IRAM_ATTR zc_isr() {
    _accumulator += _targetPercent;
    if (_accumulator >= 100) {
        digitalWrite(_ssrPin, HIGH);
        _accumulator -= 100;
    } else {
        digitalWrite(_ssrPin, LOW);
    }
}

class BurstFireSSR : public IoTItem {
  private:
    int _gatePin;
    int _zcPin;

  public:
    BurstFireSSR(String parameters): IoTItem(parameters) {
        jsonRead(parameters, "gatePin", _gatePin);
        jsonRead(parameters, "zcPin", _zcPin);

        _ssrPin = _gatePin;
        IoTgpio.pinMode(_gatePin, OUTPUT);
        pinMode(_zcPin, INPUT);
        // RISING — если опопара даёт один импульс за переход; если у вас
        // пульс на оба перехода (и +, и -), тоже подойдёт RISING, просто
        // интервал между срабатываниями будет ~10мс вместо ~20мс —
        // проверьте осциллографом/логическим анализатором, если есть
        attachInterrupt(digitalPinToInterrupt(_zcPin), zc_isr, RISING);

        _targetPercent = value.valD;
    }

    void setValue(const IoTValue& Value, bool genEvent = true) {
        value = Value;
        if (value.valD < 0) value.valD = 0;
        if (value.valD > 100) value.valD = 100;
        _targetPercent = value.valD;
        regEvent(value.valD, "BurstFireSSR", false, genEvent);
    }

    ~BurstFireSSR() { detachInterrupt(digitalPinToInterrupt(_zcPin)); }
};

void* getAPI_BurstFireSSR(String subtype, String param) {
    if (subtype == F("BurstFireSSR")) {
        return new BurstFireSSR(param);
    } else {
        return nullptr;
    }
}