#include "Global.h"
#include "classes/IoTItem.h"

#include <OneWire.h>
#include <map>

// Модуль DS18B20 в стиле LuckyBox:
//  - на каждый пин ОДИН объект OneWire и ОДИН поиск датчиков (с проверкой CRC адреса);
//  - список адресов общий для всех элементов на этом пине, элемент берёт свой по index (или по addr);
//  - одна команда конвертации на всю линию (Skip ROM + 0x44), без блокирующего ожидания;
//  - чтение scratchpad с проверкой CRC.
// Порядок индексов = порядок обхода шины (по возрастанию ROM-кода), он стабилен.

#define DS_MAX_DEV 16
#define DS_CONV_MS 800
#define DS_ERR_VALUE -127.0f

struct DsLine {
    OneWire* ow = nullptr;
    uint8_t addr[DS_MAX_DEV][8];
    uint8_t count = 0;
    uint8_t users = 0;
    unsigned long convStart = 0;
        bool dataValid = false;  // в датчиках есть результат хотя бы одной завершённой конвертации

    DsLine(uint8_t pin) { ow = new OneWire(pin); }
    ~DsLine() { delete ow; }

    void startConversion() {
                // предыдущая конвертация успела завершиться - в scratchpad лежит готовый результат
        if (convStart != 0 && (millis() - convStart) >= DS_CONV_MS) dataValid = true;
        ow->reset();
        ow->skip();      // 0xCC - всем датчикам на линии
        ow->write(0x44); // старт конвертации
        convStart = millis();
        if (convStart == 0) convStart = 1;
    }

    void scan() {
        uint8_t a[8];
        count = 0;
        ow->reset_search();
        while (count < DS_MAX_DEV && ow->search(a)) {
            if (OneWire::crc8(a, 7) != a[7]) break;                    // как в LuckyBox: битый адрес - стоп
            if (a[0] != 0x28 && a[0] != 0x10 && a[0] != 0x22) continue;  // DS18B20 / DS18S20 / DS1822
            memcpy(addr[count++], a, 8);
        }
        ow->reset_search();

        // 12 бит, только в scratchpad (EEPROM датчика не трогаем)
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

// ключ - номер пина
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

        // до первого чтения значения нет: 0 выглядит как настоящая температура, а термостат и сценарий приняли бы его
        if (value.valS == "") value.isDecimal = false;
    }

    void doByInterval() {
        if (!_hasAddr && !resolveAddr(true)) {
            sensorFailed("Sensor Ds18b20", "index " + String(_index) + F(" не найден, на шине датчиков: ") + String(_line->count));
            return;
        }

        unsigned long now = millis();
        bool convReady = (now - _line->convStart) >= DS_CONV_MS;

        // первый раз читаем только после завершения конвертации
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

        // запускаем конвертацию для следующего опроса (одна на линию)
        if ((millis() - _line->convStart) >= DS_CONV_MS) _line->startConversion();
    }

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

void* getAPI_Ds18b20(String subtype, String param) {
    if (subtype == F("Ds18b20")) {
        return new Ds18b20(param);
    } else {
        return nullptr;
    }
}