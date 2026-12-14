#include "Global.h"
#include "classes/IoTItem.h"

extern IoTGpio IoTgpio;

// Значение элемента - это состояние нагрузки: 1 - включена, 0 - выключена.
// Каким уровнем на пине она включается, задаёт inv: 0 - высоким, 1 - низким
class ButtonOut : public IoTItem {
   private:
    int _pin = -1;
    bool _inv = false;

    bool isOn() { return (int)value.valD != 0; }
    uint8_t pinLevel() { return isOn() != _inv ? HIGH : LOW; }

    // Состояние изменилось: сначала переключаем пин, потом отправляем события и данные в сеть
    void apply(bool genEvent = true) {
        value.valD = (int)value.valD;  // чтобы на дробных значениях пин и показания не расходились
        if (value.isDecimal) value.valS = getValue();
        IoTgpio.digitalWrite(_pin, pinLevel());
        regEvent(getValue(), "ButtonOut", false, genEvent);
        // Нагрузка скоро выключится сама, поэтому на flash записываем "выключено". Иначе, если во время импульса
        // пропадёт питание, после включения платы она осталась бы включённой
        if (_needSave && enableDoByInt && isOn()) jsonWriteStr_(valuesFlashJson, _id, "0");
    }

    void startPulse(unsigned long ms) {
        enableDoByInt = true;
        suspendNextDoByInt(ms);
    }

   public:
    ButtonOut(String parameters): IoTItem(parameters) {
        jsonRead(parameters, F("pin"), _pin);
        jsonRead(parameters, F("inv"), _inv, false);
        _round = 0;
        enableDoByInt = false;
        IoTgpio.pinOutput(_pin, pinLevel());
    }

    void doByInterval() {  // конец импульса
        enableDoByInt = false;
        value.valD = 0;
        apply();
    }

    IoTValue execute(String command, std::vector<IoTValue> &param) {
        // реакция на вызов команды модуля из сценария
        // String command - имя команды после ID. (ID.Команда())
        // param - вектор ("массив") значений параметров переданных вместе с командой: ID.Команда("пар1", 22, 33) -> param[0].ValS = "пар1", param[1].ValD = 22
    
        if (command == "change") { 
            value.isDecimal = true;
            value.valD = isOn() ? 0 : 1;
            apply();
        }
        else if (command == "pulse") {
            if (param.size() && param[0].isDecimal && (param[0].valD != 0)) {
                value.isDecimal = true;
                value.valD = 1;
                startPulse(param[0].valD);
                apply();
            }
        }
        return {};  // команда поддерживает возвращаемое значения. Т.е. по итогу выполнения команды или общения с внешней системой, можно вернуть значение в сценарий для дальнейшей обработки
    }

    void setValue(const IoTValue& Value, bool genEvent = true) {
        value = Value;
        if (isOn() && _interval != 0) startPulse(_interval);
        else enableDoByInt = false;
        apply(genEvent);
    }

    String getValue() {
        return (String)(int)value.valD;
    }

    ~ButtonOut() {};
};

void* getAPI_ButtonOut(String subtype, String param) {
    if (subtype == F("ButtonOut")) {
        return new ButtonOut(param);
    } else {
        return nullptr;
    }
}

