#pragma once
#include <Arduino.h>

class IoTGpio {
    public:
        IoTGpio(int pins);
        ~IoTGpio();

        virtual void pinMode(int pin, uint8_t mode);
        virtual void digitalWrite(int pin, uint8_t val);
        virtual int digitalRead(int pin);
        virtual int analogRead(int pin);
        virtual void analogWrite(int pin, int val);
        virtual void digitalInvert(int pin);
        void pinOutput(int pin, uint8_t val);  // включить выход сразу с нужным уровнем

        int index;
        void regDriver(IoTGpio* newDriver);
        void clearDrivers();

    private:
        IoTGpio* driver(int pin);
        bool forbidden(int pin);
        IoTGpio* _drivers[5] = {nullptr};  //ссылки на объекты доступа к портам более 100, 200, 300, 400. Нулевой элемент не используется

};