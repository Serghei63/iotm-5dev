#include "classes/IoTGpio.h"


IoTGpio::IoTGpio(int Index) {    // указываем за какой интервал пинов будет отвечать данный экземпляр 0 - сис, 1 - 100, 2 - 200, 3 - 300, 4 -400
    index = Index;
}

IoTGpio::~IoTGpio(){

}

#define DRIVERS_COUNT (int)(sizeof(_drivers) / sizeof(_drivers[0]))

// Расширитель портов, которому принадлежит пин: 100...199 - первый, 200...299 - второй и т.д.
IoTGpio* IoTGpio::driver(int pin) {
    int pinH = pin / 100;
    return pinH > 0 && pinH < DRIVERS_COUNT ? _drivers[pinH] : nullptr;
}

// К пинам 6, 7, 8 и 11 у ESP8266 подключена микросхема памяти с программой. Стоит сделать такой пин выходом или входом,
// и плата сразу зависнет, а после перезагрузки зависнет снова
bool IoTGpio::forbidden(int pin) {
    if (driver(pin)) return false;
#ifdef ESP8266
    if (pin == 6 || pin == 7 || pin == 8 || pin == 11) {
        static uint16_t reported = 0;
        if (!(reported & (1 << pin))) {
            reported |= 1 << pin;
            Serial.printf_P(PSTR("[E] [GPIO] pin %d is used by flash memory, ignored\n"), pin);
        }
        return true;
    }
#elif defined(CONFIG_IDF_TARGET_ESP32)
    // у обычного ESP32 к выводам 6-11 подключена flash: обращение к ним вешает плату
    if (pin >= 6 && pin <= 11) {
        static uint16_t reported = 0;
        if (!(reported & (1 << pin))) {
            reported |= 1 << pin;
            Serial.printf_P(PSTR("[E] [GPIO] pin %d is used by flash memory, ignored\n"), pin);
        }
        return true;
    }
#endif
    return pin < 0 || pin > 99;  // расширителя с таким номером нет
}

#ifndef LIBRETINY
void IoTGpio::pinMode(int pin, uint8_t mode) {
    if (forbidden(pin)) return;
    int pinH = pin/100;
    if (driver(pin)) driver(pin)->pinMode(pin - pinH*100, mode);
    else ::pinMode(pin, mode);
}

void IoTGpio::digitalWrite(int pin, uint8_t val) {
    if (forbidden(pin)) return;
    int pinH = pin/100;
    if (driver(pin)) driver(pin)->digitalWrite(pin - pinH*100, val);
    else ::digitalWrite(pin, val);
}
#else
void IoTGpio::pinMode(int pin, uint8_t mode) {
    if (forbidden(pin)) return;
    int pinH = pin/100;
    if (driver(pin)) driver(pin)->pinMode(pin - pinH*100, mode);
    else ::pinMode(pin, (PinMode)mode);
}

void IoTGpio::digitalWrite(int pin, uint8_t val) {
    if (forbidden(pin)) return;
    int pinH = pin/100;
    if (driver(pin)) driver(pin)->digitalWrite(pin - pinH*100, val);
    else ::digitalWrite(pin, (PinStatus)val);
}
#endif
int IoTGpio::digitalRead(int pin) {
    if (forbidden(pin)) return 0;
    int pinH = pin/100;
    if (driver(pin)) return driver(pin)->digitalRead(pin - pinH*100);
    else return ::digitalRead(pin);
}


int IoTGpio::analogRead(int pin) {
    if (forbidden(pin)) return 0;
    int pinH = pin/100;
    if (driver(pin)) return driver(pin)->analogRead(pin - pinH*100);
    else return ::analogRead(pin);
}

void IoTGpio::analogWrite(int pin, int val) {
    if (forbidden(pin)) return;
    int pinH = pin/100;
    if (driver(pin)) driver(pin)->analogWrite(pin - pinH*100, val);
    else {
        #ifdef ESP32
            // TODO: написать для esp32 аналог функции analogWrite
        #endif
        #ifdef ESP8266
            ::analogWrite(pin, val);
        #endif
    }
}

void IoTGpio::digitalInvert(int pin) {
    if (forbidden(pin)) return;
    int pinH = pin/100;
    if (driver(pin)) driver(pin)->digitalInvert(pin - pinH*100);
#ifdef LIBRETINY    
    else ::digitalWrite(pin, (PinStatus)(1 - ::digitalRead(pin)));
#else
    else ::digitalWrite(pin, (1 - ::digitalRead(pin)));
#endif
}

// Уровень задаём до включения выхода. Если сначала вызвать pinMode(), на пине успеет появиться другой уровень,
// и нагрузка, которая включается низким уровнем, дёрнется при запуске. На расширителе портов это сотни микросекунд
void IoTGpio::pinOutput(int pin, uint8_t val) {
    digitalWrite(pin, val);
    pinMode(pin, OUTPUT);
    digitalWrite(pin, val);  // не каждое ядро принимает уровень до pinMode()
}

void IoTGpio::regDriver(IoTGpio* newDriver) {
    if (newDriver->index > 0 && newDriver->index < DRIVERS_COUNT) _drivers[newDriver->index] = newDriver;
    else Serial.printf_P(PSTR("[E] [GPIO] wrong expander number %d, must be 1...%d\n"), newDriver->index, DRIVERS_COUNT - 1);
}

void IoTGpio::clearDrivers() {
    for (int i=0; i<DRIVERS_COUNT; i++) {
        _drivers[i] = nullptr;
    }
}