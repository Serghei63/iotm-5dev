#include "Global.h"
#include "classes/IoTItem.h"

#include <OneWire.h>
#include <map>

// Each 1-wire pin has one bus scan and one non-blocking conversion shared by its sensors.
#define DS_MAX_DEV 16
#define DS_CONV_MS 800
#define DS_ERR_VALUE -127.0f

struct DsLine {
    OneWire* ow = nullptr;
    uint8_t addr[DS_MAX_DEV][8];
    uint8_t count = 0;
    uint8_t users = 0;
    unsigned long convStart = 0;
    bool dataValid = false;

    explicit DsLine(uint8_t pin) : ow(new OneWire(pin)) {}
    ~DsLine() { delete ow; }

    void startConversion() {
        if (convStart != 0 && millis() - convStart >= DS_CONV_MS) dataValid = true;
        ow->reset();
        ow->skip();
        ow->write(0x44);
        convStart = millis();
        if (convStart == 0) convStart = 1;
    }

    void scan() {
        uint8_t address[8];
        count = 0;
        ow->reset_search();
        while (count < DS_MAX_DEV && ow->search(address)) {
            if (OneWire::crc8(address, 7) != address[7]) break;
            if (address[0] != 0x28 && address[0] != 0x10 && address[0] != 0x22) continue;
            memcpy(addr[count++], address, 8);
        }
        ow->reset_search();

        for (uint8_t i = 0; i < count; i++) {
            ow->reset();
            ow->select(addr[i]);
            ow->write(0x4E);
            ow->write(0x00);
            ow->write(0x00);
            ow->write(0x7F);
        }
        ow->reset();
        convStart = 0;
        startConversion();
        dataValid = false;
    }
};

static std::map<int, DsLine*> dsLines;

class Ds18b20 : public IoTItem {
   private:
    DsLine* _line = nullptr;
    int _pin = 0;
    int _index = 0;
    String _addrStr = "";
    uint8_t _addr[8];
    bool _hasAddr = false;
    bool _gotFirst = false;
    uint8_t _errCnt = 0;
    float _errVal = DS_ERR_VALUE;  // что выдавать при отказе датчика
    bool _keepLast = false;        // при отказе оставлять последнее значение (errVal = last)
    bool _saw85 = false;           // прошлое чтение дало 85.0: принимаем его, только если оно повторится

    // отказ датчика: в сценарии это событие <id>_onError
    void sensorFailed(const String& module, const String& msg) {
        SerialPrint("E", module, msg, _id);
        if (_keepLast) return;
        value.valD = _errVal;
        regEvent(value.valD, "");
    }

    bool resolveAddr(bool rescan) {
        if (_addrStr != "") {
            string2hex(_addrStr.c_str(), _addr);
            _hasAddr = true;
            return true;
        }
        if (_index >= _line->count && rescan) _line->scan();
        if (_index < _line->count) {
            memcpy(_addr, _line->addr[_index], 8);
            char addrStr[20] = "";
            hex2string(_addr, 8, addrStr);
            SerialPrint("I", "Sensor " + (String)_id, "index: " + String(_index) + " addr: " + String(addrStr));
            _hasAddr = true;
            return true;
        }
        return false;
    }

    // 1 - есть температура, 0 - ошибка, -1 - чтение отложено (ждём подтверждения 85.0)
    int readTemp(float& t) {
        uint8_t d[9];
        OneWire* ow = _line->ow;
        if (!ow->reset()) return 0;
        ow->select(_addr);
        ow->write(0xBE);
        for (uint8_t i = 0; i < 9; i++) d[i] = ow->read();
        if (OneWire::crc8(d, 8) != d[8]) return 0;

        int16_t raw = (int16_t)((d[1] << 8) | d[0]);
        if (_addr[0] == 0x10) {  // DS18S20
            raw = raw << 3;
            if (d[7] == 0x10) raw = (raw & 0xFFF0) + 12 - d[6];
        } else {
            uint8_t cfg = d[4] & 0x60;
            if (cfg == 0x00) raw &= ~7;
            else if (cfg == 0x20) raw &= ~3;
            else if (cfg == 0x40) raw &= ~1;
        }
        // 85.0 лежит в датчике после включения, пока конвертация не завершилась. Датчик на длинной линии может
        // перезапуститься от просадки питания и в любой момент. Конвертация идёт каждый опрос, поэтому настоящие 85
        // повторятся, а случайные нет
        if (raw == 0x0550 && !_saw85) {
            _saw85 = true;
            return -1;
        }
        _saw85 = raw == 0x0550;

        t = (float)raw / 16.0f;
        return 1;
    }

   public:
    //=======================================================================================================
    // setup()
    // это аналог setup из arduino. Здесь вы можете выполнять методы инициализации сенсора.
    // Такие как ...begin и подставлять в них параметры полученные из web интерфейса.
    // Все параметры хранятся в перемененной parameters, вы можете прочитать любой параметр используя jsonRead функции:
    // jsonReadStr, jsonReadBool, jsonReadInt
    Ds18b20(String parameters) : IoTItem(parameters) {
        jsonRead(parameters, "pin", _pin);
        jsonRead(parameters, "index", _index, false);
        jsonRead(parameters, "addr", _addrStr, false);
        _addrStr.trim();

        String errVal;
        jsonRead(parameters, "errVal", errVal, false);
        errVal.trim();
        if (errVal.equalsIgnoreCase("last")) _keepLast = true;
        else if (errVal.equalsIgnoreCase("nan")) _errVal = NAN;
        else if (errVal != "" && isDigitDotCommaStr(errVal)) _errVal = errVal.toFloat();

        auto it = dsLines.find(_pin);
        if (it == dsLines.end()) {
            _line = new DsLine((uint8_t)_pin);
            dsLines[_pin] = _line;
            _line->scan();
            SerialPrint("I", "Ds18b20", "pin " + String(_pin) + F(": найдено датчиков ") + String(_line->count));
        } else {
            _line = it->second;
        }
        _line->users++;

        resolveAddr(false);

        if (value.valS == "") value.isDecimal = false;
    }
    //=======================================================================================================
    // doByInterval()
    // это аналог loop из arduino, но вызываемый каждые int секунд, заданные в настройках. Здесь вы должны выполнить чтение вашего сенсора
    // а затем выполнить regEvent - это регистрация произошедшего события чтения
    // здесь так же доступны все переменные из секции переменных, и полученные в setup
    // если у сенсора несколько величин то делайте несколько regEvent
    // не используйте delay - помните, что данный loop общий для всех модулей. Если у вас планируется длительная операция, постарайтесь разбить ее на порции
    // и выполнить за несколько тактов
    void doByInterval() {
        if (!_hasAddr && !resolveAddr(true)) {
            sensorFailed("Sensor Ds18b20", "index " + String(_index) + F(" не найден, на шине датчиков: ") + String(_line->count));
            return;
        }

        bool convReady = millis() - _line->convStart >= DS_CONV_MS;
        if (_gotFirst || convReady || _line->dataValid) {
            float t;
            int res = readTemp(t);
            if (res == 1) {
                _gotFirst = true;
                _errCnt = 0;
                value.valD = t;
                regEvent(value.valD, "");
            } else if (res == 0) {
                if (_errCnt < 255) _errCnt++;
                if (_errCnt >= 3) {
                    sensorFailed("Sensor Ds18b20", "Error (CRC/нет ответа)");
                }
            }
        }

        if ((millis() - _line->convStart) >= DS_CONV_MS) _line->startConversion();
    }
    //=======================================================================================================

    ~Ds18b20() {
        if (_line) {
            if (_line->users > 0) _line->users--;
            if (_line->users == 0) {
                dsLines.erase(_pin);
                delete _line;
            }
        }
    };
};

// после замены названия сенсора, на функцию можно не обращать внимания
// если сенсор предполагает использование общего объекта библиотеки для нескольких экземпляров сенсора, то в данной функции необходимо предусмотреть
// создание и контроль соответствующих глобальных переменных
void* getAPI_Ds18b20(String subtype, String param) {
    if (subtype == F("Ds18b20")) {
        return new Ds18b20(param);
    } else {
        return nullptr;
    }
}
