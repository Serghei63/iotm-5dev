#include "Global.h"
#include "classes/IoTItem.h"
#include "GyverPID.h"

extern IoTGpio IoTgpio;

// Число из видимого значения элемента. false, если элемента нет, значение пустое, не число или nan
static bool itemNumber(const String &id, float &out)
{
    if (id == "") return false;
    IoTItem *item = findIoTItem(id);
    if (!item) return false;
    String text = item->getValue();
    const char *start = text.c_str();
    char *end;
    float v = strtof(start, &end);
    if (end == start || isnan(v) || isinf(v)) return false;
    out = v;
    return true;
}

// Температура, которую может показать исправный датчик. Отказ Ds18b20 (-127) сюда не попадает
static bool tempOk(float t) { return t >= -55 && t <= 125; }

class ThermostatGIST : public IoTItem
{
private:
    String _set_id;         // заданная температура
    String _term_id;        // термометр
    String _term_rezerv_id; // резервный термометр
    String _rele;           // реле
    float _gist = 1;        // гистерис
    int enable = 1;
    int _direction = 0;
    int _fail = 0;          // реле при отказе датчиков и при выключении термостата: -1 не трогать, 0 выключить, 1 включить
    bool _failed = false;   // об отказе пишем в журнал один раз
    int _releCmd = -1;      // последняя команда реле, -1 - команд ещё не было

    // Реле управляем, только когда его состояние должно измениться.
    // Реле с интервалом само выключается по времени, ему команду повторяем, как продление
    void setRele(int state)
    {
        IoTItem *rele = findIoTItem(_rele);
        if (!rele) return;
        if (_releCmd == state && rele->getInterval() == 0 && rele->getValue().toFloat() == state) return;
        _releCmd = state;
        rele->setValue(state ? "1" : "0", true);
    }

    void safeRele()
    {
        if (_fail >= 0) setRele(_fail);
    }

public:
    ThermostatGIST(String parameters) : IoTItem(parameters)
    {
        jsonRead(parameters, "set_id", _set_id);
        jsonRead(parameters, "term_id", _term_id);
        jsonRead(parameters, F("term_rezerv_id"), _term_rezerv_id);
        jsonRead(parameters, "gist", _gist);
        jsonRead(parameters, "rele", _rele);
        jsonRead(parameters, "direction", _direction);
        // в конфигурациях, сделанных до появления параметра, его нет: тогда реле при отказе выключается
        jsonRead(parameters, F("fail"), _fail, false);
    }

    void doByInterval()
    {
        if (!enable) return;  // при выключении реле переведено в безопасное состояние, дальше им может управлять сценарий
        float sp, t;
        if (_rele == "" || !itemNumber(_set_id, sp))
        {
            setValue(F("ошибка настройки термостата"));
            safeRele();
            return;
        }
        bool ok = itemNumber(_term_id, t) && tempOk(t);
        bool rezerv = false;
        if (!ok && _term_rezerv_id != "")
        {
            ok = itemNumber(_term_rezerv_id, t) && tempOk(t);
            rezerv = true;
        }
        if (!ok)
        {
            setValue(rezerv ? F("ошибка резервного датчика") : F("ошибка датчика температуры"));
            if (!_failed) SerialPrint("E", F("ThermostatGIST"), F("нет показаний датчика, реле переведено в безопасное состояние"), _id);
            _failed = true;
            safeRele();
            return;
        }
        _failed = false;
        setValue(rezerv ? F("резервный датчик") : F("штатный режим"));
        if (t >= sp + _gist) setRele(_direction ? 0 : 1);
        if (t <= sp - _gist) setRele(_direction ? 1 : 0);
    }

    IoTValue execute(String command, std::vector<IoTValue> &param)
    {
        if (command == "enable" && param.size() == 1)
        {
            enable = param[0].valD;
            if (enable)
            {
                setValue(F("включен"));
            }
            else
            {
                setValue(F("выключен"));
                safeRele();
            }
        }
        return {};
    }

    ~ThermostatGIST() {};
};

class ThermostatPID : public IoTItem
{
private:
    String _set_id;  // заданная температура
    String _term_id; // термометр
    String _rele;    // реле
    boolean _setDirection = false;
    float _KP = 0, _KI = 0, _KD = 0;
    int enable = 1;
    int interval = 0, _setLimitsMIN = 0, _setLimitsMAX = 100;
    int releState = -1;        // -1 - реле ещё не управлялось: первая же проверка отдаст ему команду
    bool _inputOk = false;     // уставка и датчик исправны, выход регулятора можно использовать
    bool _failed = false;      // об отказе пишем в журнал один раз
    GyverPID *_reg = nullptr;  // у каждого термостата свой регулятор
    unsigned long prevMillis;

    GyverPID *reg()
    {
        if (!_reg)
        {
            _reg = new GyverPID(_KP, _KI, _KD, interval); // коэф. П, коэф. И, коэф. Д, период дискретизации dt (с)
            _reg->setDirection(_setDirection);             // направление регулирования (NORMAL/REVERSE)
            _reg->setLimits(_setLimitsMIN, _setLimitsMAX); // пределы
            SerialPrint("i", F("ThermostatPID"), " _KP:" + String(_KP) + " _KI:" + String(_KI) + " _KD:" + String(_KD) + F(" interval:") + String(interval) + F(" _setLimitsMIN:") + String(_setLimitsMIN) + F(" _setLimitsMAX:") + String(_setLimitsMAX) + F(" Direction:") + String(_setDirection), _id);
        }
        return _reg;
    }

    void resetReg()
    {
        delete _reg;
        _reg = nullptr;
    }

    void setRele(int state)
    {
        releState = state;
        IoTItem *rele = findIoTItem(_rele);
        if (rele) rele->setValue(state ? "1" : "0", true);
    }

public:
    ThermostatPID(String parameters) : IoTItem(parameters)
    {
        jsonRead(parameters, "set_id", _set_id);
        jsonRead(parameters, "term_id", _term_id);
        jsonRead(parameters, "KP", _KP);
        jsonRead(parameters, "KI", _KI);
        jsonRead(parameters, "KD", _KD);
        jsonRead(parameters, F("int"), interval);
        jsonRead(parameters, "rele", _rele);

        // GyverPID
        jsonRead(parameters, F("setDirection"), _setDirection);
        jsonRead(parameters, F("setLimitsMIN"), _setLimitsMIN);
        jsonRead(parameters, F("setLimitsMAX"), _setLimitsMAX);
        prevMillis = millis();
    }

protected:
    void doByInterval()
    {
        float sp, pv;
        _inputOk = enable && itemNumber(_set_id, sp) && itemNumber(_term_id, pv) && tempOk(pv);
        if (!_inputOk)
        {
            // Отказ датчика: -127 дал бы полную мощность, а nan навсегда испортил бы интегральную сумму
            if (enable && !_failed) SerialPrint("E", F("ThermostatPID"), F("нет показаний датчика или уставки, нагрев выключен"), _id);
            _failed = enable;
            resetReg();
            value.valD = 0;
            regEvent(value.valD, F("ThermostatPID"), false, true);
            return;
        }
        _failed = false;
        GyverPID *r = reg();
        r->setpoint = sp;
        r->input = pv;
        float out = r->getResult();
        if (isnan(out) || isinf(out))
        {
            resetReg();
            out = 0;
        }
        value.valD = out;
        if (serialPrintWanted("i")) SerialPrint("i", F("ThermostatPID"), String(F("setpoint: ")) + String(sp) + " input: " + String(pv) + " output: " + String(out), _id);
        regEvent(value.valD, F("ThermostatPID"), false, true);
    }

    void loop()
    {
        if (enableDoByInt)
        {
            unsigned long difference = millis() - prevMillis;

            if (_rele != "")
            {
                float duty = isnan(value.valD) ? 0 : value.valD;
                bool work = enable && _inputOk;
                if (work && duty * interval / 100 > difference / 1000 && releState != 1)
                    setRele(1);
                else if ((!work || duty * interval / 100 < difference / 1000) && releState != 0)
                    setRele(0);
            }

            // пока нет показаний, проверяем их чаще: реле в это время выключено, и ждать целый период незачем
            unsigned long period = (unsigned long)interval * 1000;
            if (!_inputOk && period > 5000) period = 5000;
            if (difference >= period)
            {
                prevMillis = millis();
                this->doByInterval();
            }
        }
    }

public:
    IoTValue execute(String command, std::vector<IoTValue> &param)
    {
        if (param.size() == 1)
        {
            if (command == "enable")
            {
                enable = param[0].valD;
                if (enable == 0)
                {
                    resetReg();
                    _inputOk = false;  // реле выключится в loop(), дальше им может управлять сценарий
                }
            }
            if (command == "setLimitsMIN")
            {
                _setLimitsMIN = param[0].valD;
                if (_reg) _reg->setLimits(_setLimitsMIN, _setLimitsMAX);
            }
            if (command == "setLimitsMAX")
            {
                _setLimitsMAX = param[0].valD;
                if (_reg) _reg->setLimits(_setLimitsMIN, _setLimitsMAX);
            }
            if (command == "KP")
            {
                _KP = param[0].valD;
                resetReg();
            }
            if (command == "KI")
            {
                _KI = param[0].valD;
                resetReg();
            }
            if (command == "KD")
            {
                _KD = param[0].valD;
                resetReg();
            }
            if (command == "setDirection")
            {
                _setDirection = param[0].valD;
                resetReg();
            }
        }
        return {};
    }
    ~ThermostatPID()
    {
        resetReg();
    };
};

class ThermostatETK : public IoTItem
{
private:
    float pv, sp, outside_temp;
    float _iv_k;        // эквитермические кривые
    String _set_id;     // заданная температура
    String _term_id;    // термометр
    String _outside_id; // уличный термометр
    String interim;
    int enable = 1;

public:
    ThermostatETK(String parameters) : IoTItem(parameters)
    {
        //        jsonRead(parameters, "set_id", _set_id);
        //        jsonRead(parameters, "term_id", _term_id);
        jsonRead(parameters, "iv_k", _iv_k);
        jsonRead(parameters, F("outside_id"), _outside_id);
    }

protected:
    //===================================================================================================================
    //       Вычисляем температуру контура отпления, эквитермические кривые
    //===================================================================================================================
    float curve(float iv_k, float outside_temp)
    {
        float a = (-0.21 * iv_k) - 0.06;          // a = -0,21k — 0,06
        float b = (6.04 * iv_k) + 1.98;           // b = 6,04k + 1,98
        float c = (-5.06 * iv_k) + 18.06;         // с = -5,06k + 18,06
        float x = (-0.2 * outside_temp) + 5;      // x = -0.2*t1 + 5
        float temp_n = (a * x * x) + (b * x) + c; // Tn = ax2 + bx + c
        // Расчетная температура конура отопления
        float op = temp_n; // T = Tn
        // Ограничиваем температуру для ID-1
        op = constrain(op, 0, 100);
        return op;
    }

    void doByInterval()
    {
        if (_iv_k && itemNumber(_outside_id, outside_temp) && tempOk(outside_temp))
        {

            value.valD = curve(_iv_k, outside_temp);
            regEvent(value.valD, F("ThermostatETK"));
        }
    }

    ~ThermostatETK() {};
};

class ThermostatETK2 : public IoTItem
{
private:
    float pv, sp, outside_temp;
    float _iv_k;        // эквитермические кривые
    String _set_id;     // заданная температура
    String _term_id;    // термометр
    String _outside_id; // уличный термометр
    String interim;
    int enable = 1;

public:
    ThermostatETK2(String parameters) : IoTItem(parameters)
    {
        jsonRead(parameters, "set_id", _set_id);
        jsonRead(parameters, "term_id", _term_id);
        jsonRead(parameters, "iv_k", _iv_k);
        jsonRead(parameters, F("outside_id"), _outside_id);
    }

protected:
    //===================================================================================================================
    //       Вычисляем температуру контура отпления, эквитермические кривые с учётом влияния температуры в помещении
    //===================================================================================================================
    float curve2(float sp, float pv, float iv_k, float outside_temp)
    {
        // Расчет поправки (ошибки) термостата
        float error = sp - pv; // Tt = (Tu — T2) × 5
        float temp_t = error * 3.0;
        // Поправка на желаемую комнатную температуру
        // Температура контура отопления в зависимости от наружной температуры
        float a = (-0.21 * iv_k) - 0.06;          // a = -0,21k — 0,06
        float b = (6.04 * iv_k) + 1.98;           // b = 6,04k + 1,98
        float c = (-5.06 * iv_k) + 18.06;         // с = -5,06k + 18,06
        float x = (-0.2 * outside_temp) + 5;      // x = -0.2*t1 + 5
        float temp_n = (a * x * x) + (b * x) + c; // Tn = ax2 + bx + c
        // Расчетная температура конура отопления
        float op = temp_n + temp_t; // T = Tn + Tk + Tt
        // Ограничиваем температуру для ID-1
        op = constrain(op, 0, 100);
        return op;
    }

    void doByInterval()
    {
        // 0 °C на улице или в помещении - обычное значение, отказом считаем только отсутствие показаний
        if (_iv_k && itemNumber(_set_id, sp) && itemNumber(_term_id, pv) && tempOk(pv) && itemNumber(_outside_id, outside_temp) && tempOk(outside_temp))
        {
            value.valD = curve2(sp, pv, _iv_k, outside_temp);
            regEvent(value.valD, F("ThermostatETK2"));
        }
    }

    ~ThermostatETK2() {};
};

void *getAPI_Thermostat(String subtype, String param)
{
    if (subtype == F("ThermostatGIST"))
    {
        return new ThermostatGIST(param);
    }
    else if (subtype == F("ThermostatPID"))
    {
        return new ThermostatPID(param);
    }
    else if (subtype == F("ThermostatETK"))
    {
        return new ThermostatETK(param);
    }
    else if (subtype == F("ThermostatETK2"))
    {
        return new ThermostatETK2(param);
    }
    //}

    return nullptr;
}