/******************************************************************
  Used DHT Temperature & Humidity Sensor library for Arduino & ESP32.
  Support for DHT11 and DHT22/AM2302/RHT03
  https://github.com/beegee-tokyo/arduino-DHTesp
 ******************************************************************/

#include "Global.h"
#include "classes/IoTItem.h"

#include "DHTesp.h"
#include <map>

std::map<int, DHTesp*> dhts;
static std::map<int, String> dhtTypes;  // тип, с которым настроен датчик на этом выводе

// DHT часто ошибается по одному разу. Значение «нет показаний» выдаём после трёх ошибок подряд,
// а до этого остаётся прежнее: раньше в значение сразу попадал nan, а на странице висело старое
static bool dhtRead(IoTItem* item, float v, uint8_t& errors, const char* module) {
    if (!isnan(v)) {
        errors = 0;
        return true;
    }
    if (errors < 255) errors++;
    if (errors == 3) SerialPrint("E", module, F("Error: нет ответа от датчика"), item->getID());
    return errors >= 3;
}

class Dht1122t : public IoTItem {
   private:
    DHTesp* _dht;
    uint8_t _errors = 0;

   public:
    Dht1122t(DHTesp* dht, String parameters) : IoTItem(parameters) {
        _dht = dht;
    }

    void doByInterval() {
        float v = _dht->getTemperature();
        if (!dhtRead(this, v, _errors, "Sensor DHTt")) return;
        value.valD = v;
        regEvent(value.valD, "Dht1122t");
    }

    ~Dht1122t(){};
};

class Dht1122h : public IoTItem {
   private:
    DHTesp* _dht;
    uint8_t _errors = 0;

   public:
    Dht1122h(DHTesp* dht, String parameters) : IoTItem(parameters) {
        _dht = dht;
    }

    void doByInterval() {
        float v = _dht->getHumidity();
        if (!dhtRead(this, v, _errors, "Sensor DHTh")) return;
        value.valD = v;
        regEvent(value.valD, "Dht1122h");
    }

    ~Dht1122h(){};
};

void* getAPI_Dht1122(String subtype, String param) {
    if (subtype == F("Dht1122t") || subtype == F("Dht1122h")) {
        int pin;
        String senstype;
        jsonRead(param, "pin", pin);
        jsonRead(param, "senstype", senstype);
    
       if (dhts.find(pin) == dhts.end()) dhts[pin] = new DHTesp();
       // Тип мог смениться в конфигурации: раньше датчик оставался со старым до перезагрузки.
       // При опечатке в типе setup() не вызывался, и опрашивался GPIO0
       if (dhtTypes[pin] != senstype) {
           dhtTypes[pin] = senstype;
           if (senstype == "dht11") {
               dhts[pin]->setup(pin, DHTesp::DHT11);
           } else if (senstype == "dht22") {
               dhts[pin]->setup(pin, DHTesp::DHT22);
           } else {
               SerialPrint("E", F("Sensor DHT"), String(F("неизвестный тип датчика «")) + senstype + F("», нужен dht11 или dht22. Тип определяется сам"));
               dhts[pin]->setup(pin, DHTesp::AUTO_DETECT);
           }
       }
    
       if (subtype == F("Dht1122t")) {
           return new Dht1122t(dhts[pin], param);
       } else if (subtype == F("Dht1122h")) {
           return new Dht1122h(dhts[pin], param);
       }
    }
    
    return nullptr;
}
