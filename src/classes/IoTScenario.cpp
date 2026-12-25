#include "Global.h"
#include "classes/IoTItem.h"
#include "classes/IoTScenario.h"
#include "utils/FileUtils.h"
#include "utils/WiFiUtils.h"
#include "NTP.h"
#include <new>
#ifdef ESP8266
extern "C" {
#include <cont.h>
extern cont_t *g_pcont;
}
#endif


// вызываем все нужное пока зависаем в сценариях
// HTTP.handleClient() здесь больше не вызываем: дерево сценария живет постоянно и обработчик
// запроса, перезагрузивший сценарий во время выполнения, освободил бы выполняемые узлы
void scenario_yield() {
    yield();
}

bool isIotScenException = false;  // признак исключения и попытки прекратить выполнение сценария заранее

// Сколько байт стека ещё свободно. Разбор и выполнение сценария вызывают сами себя, и если стек закончится,
// плата перезагрузится. Свободное место проверяем по-настоящему, а не по числу уровней: размер кадров разный
static size_t scenarioStackLeft() {
    char here;
#ifdef ESP8266
    char *start = (char *)g_pcont->stack;
    if (&here < start || &here > start + sizeof(g_pcont->stack)) return 100000;  // не в стеке loop()
    return &here - start;
#elif defined(ESP32)
    static TaskHandle_t task = nullptr;
    static char *start = nullptr;
    TaskHandle_t current = xTaskGetCurrentTaskHandle();
    if (current != task) {
        task = current;
        start = (char *)pxTaskGetStackStart(current);
    }
    return start && &here > start ? &here - start : 100000;
#else
    return 100000;
#endif
}

// Цепочка a+b+c+... и цепочка else if выполняются вложенными вызовами, по одному на оператор. При разборе такая
// цепочка не углубляется, поэтому проверка разбора её не ловит, а выполнение идёт ещё и глубже по стеку
#ifdef ESP8266
#define SCENARIO_EXEC_STACK_RESERVE 1024
#else
#define SCENARIO_EXEC_STACK_RESERVE 3000
#endif
static bool execTooDeep() {
    if (scenarioStackLeft() >= SCENARIO_EXEC_STACK_RESERVE) return false;
    static unsigned long loggedAt = 0;
    if (!loggedAt || millis() - loggedAt > 60000UL) {
        loggedAt = millis() | 1;
        SerialPrint("E", F("Scenario"), F("выражение или цепочка else if слишком длинные: выполнение остановлено, чтобы не закончился стек"));
    }
    return true;
}

// Лексический анализатор возвращает токены [0-255], если это неизвестны,
// иначе одну из известных единиц кода
enum Token {
    tok_eof = -1,

    // операнды (первичные выражения: идентификаторы, числа)
    tok_identifier = -4,
    tok_number = -5,
    tok_string = -3,

    // двухсимвольные операторы бинарных операций
    tok_equal = -2,
    tok_notequal = -9,
    tok_lesseq = -10,
    tok_greateq = -11,
    tok_silentset = -12,

    // управление
    tok_if = -6,
    tok_then = -7,
    tok_else = -8,

    // инкременты, декременты и составные присваивания
    tok_inc = -13,        // ++
    tok_dec = -14,        // --
    tok_addassign = -15,  // +=
    tok_subassign = -16,  // -=
    tok_mulassign = -17,  // *=
    tok_divassign = -18   // /=
};

// Таблица приоритетов бинарных операторов. 1 - наименьший приоритет.
struct BinOpEntry {
    signed char op;
    int8_t prec;
};

static const BinOpEntry BinopPrecedence[] = {
    {tok_silentset, 1},
    {'=', 2},
    {tok_addassign, 2},
    {tok_subassign, 2},
    {tok_mulassign, 2},
    {tok_divassign, 2},
    {'|', 5},
    {'&', 6},
    {tok_equal, 10},     // ==
    {tok_notequal, 11},  // !=
    {tok_lesseq, 15},    // <=
    {tok_greateq, 16},   // >=
    {'<', 20},
    {'>', 21},
    {'+', 25},
    {'-', 26},
    {'/', 28},  // одинаковый приоритет с '*': a / b * c вычисляется слева направо
    {'*', 28}  // highest.
};

//===----------------------------------------------------------------------===//
// Abstract Syntax Tree (Абстрактное Синтаксическое Дерево или Дерево Парсинга)
//===----------------------------------------------------------------------===//

/// ExprAST - Базовый класс для всех узлов выражений.
ExprAST::~ExprAST() {}
IoTValue *ExprAST::exec() { return nullptr; }
int ExprAST::setValue(IoTValue *val, bool generateEvent) { return 0; }  // 0 - установка значения не поддерживается наследником
bool ExprAST::hasEventIdName(uint32_t eventHash) { return false; }      // по умолчанию все узлы не связаны с ИД события, для которого выполняется сценарий

static bool isTruthy(IoTValue *val) {
    // если число не равно нулю или строка не равна пустой, то считаем значение истинным
    return val->isDecimal ? val->valD != 0 : val->valS != "";
}

// Общие узлы (переменные и числа) удаляет сам сценарий, остальные - тот узел, в который они входят
static void drop(ExprAST *node) {
    if (node && !node->isShared()) delete node;
}

static void deleteAll(std::vector<ExprAST *> &list) {
    for (unsigned int i = 0; i < list.size(); i++) drop(list[i]);
    list.clear();
}

// Результат сравнений и логических операций. Он один на все узлы: отдельное значение в каждом занимало бы память
static IoTValue *boolValue(bool val) {
    static IoTValue values[2];
    values[1].valD = 1;
    return &values[val];
}

// Слова, которыми элементы и функции сообщают, что значения нет
static bool isNoValue(const IoTValue *val) {
    return !val->isDecimal && (val->valS == "none" || val->valS == "nan" || val->valS == "NaN" || val->valS == "null");
}

/// NumberExprAST - Класс узла выражения для числовых литералов (Например, "1.0").
class NumberExprAST : public ExprAST {
    IoTValue Val;

   public:
    NumberExprAST(const String &val) {
        Val.valD = strtod(val.c_str(), 0);
        Val.valS = val;  // сохраняем исходный вид числа для строковых сравнений и сложения со строками
    }

    bool isShared() { return true; }

    IoTValue *exec() {
        if (isIotScenException) return nullptr;
        return &Val;
    }
};

/// StringExprAST - Класс узла выражения для строковых литералов (Например, "Example with spaces and quotes").
class StringExprAST : public ExprAST {
    IoTValue Val;

   public:
    StringExprAST(const String &val) {
        Val.isDecimal = false;
        Val.valS = val;
    }

    IoTValue *exec() {
        if (isIotScenException) return nullptr;
        return &Val;
    }
};

/// VariableExprAST - Класс узла выражения для переменных (например, "a").
/// Элемент ищется по хэшу при каждом обращении, т.к. дерево живет долго,
/// а элементы могут появляться из сети и удаляться в процессе работы
class VariableExprAST : public ExprAST {
    uint32_t NameHash;

   public:
    VariableExprAST(uint32_t nameHash) : NameHash(nameHash) {}

    bool isShared() { return true; }

    int setValue(IoTValue *val, bool generateEvent) {
        IoTItem *Item = findIoTItem(NameHash);
        if (!Item) return 0;

        Item->setValue(*val, generateEvent);
        return 1;
    }

    IoTValue *exec() {
        if (isIotScenException) return nullptr;
        IoTItem *Item = findIoTItem(NameHash);
        if (!Item) return nullptr;  // элемент не найден, возможно еще не пришел из сети

        Item->getRoundValue();
        return &(Item->value);
    }
};

/// UnaryNotExprAST - Класс узла выражения для логического отрицания "!x".
class UnaryNotExprAST : public ExprAST {
    ExprAST *Operand;

   public:
    UnaryNotExprAST(ExprAST *operand) : Operand(operand) {}

    ~UnaryNotExprAST() {
        drop(Operand);
    }

    IoTValue *exec() {
        if (isIotScenException) return nullptr;
        if (Operand == nullptr) return nullptr;

        IoTValue *opVal = Operand->exec();
        if (opVal == nullptr) return nullptr;

        return boolValue(!isTruthy(opVal));
    }
};

/// BinaryExprAST - Класс узла выражения для бинарных операторов.
class BinaryExprAST : public ExprAST {
    signed char Op;
    ExprAST *LHS, *RHS;
    IoTValue *val = nullptr;  // создается при первом вычислении, т.к. для простых присваиваний не нужен

    IoTValue *getVal() {
        if (!val) {
            val = new (std::nothrow) IoTValue();
            if (!val) SerialPrint("E", F("Scenario"), F("Out of memory"));
        }
        return val;
    }

   public:
    BinaryExprAST(signed char op, ExprAST *lhs, ExprAST *rhs)
        : Op(op), LHS(lhs), RHS(rhs) {}

    ~BinaryExprAST() {
        drop(LHS);
        drop(RHS);
        if (val) delete val;
    }

    IoTValue *exec() {
        if (isIotScenException) return nullptr;
        if (RHS == nullptr || LHS == nullptr) return nullptr;
        if (execTooDeep()) return nullptr;

        IoTValue *rhs = RHS->exec();  // получаем значение правого операнда для возможного использования в операции присваивания
        if (rhs == nullptr) return nullptr;

        if (Op == '=' && LHS->setValue(rhs, true)) {  // если установка значения не поддерживается, т.е. слева не переменная, то работаем по другим комбинациям далее
            return rhs;                               // иначе возвращаем присвоенное значение справа
        }

        if (Op == tok_silentset && LHS->setValue(rhs, false)) {  // если установка значения не поддерживается, т.е. слева не переменная, то работаем по другим комбинациям далее
            return rhs;                                          // иначе возвращаем присвоенное значение справа
        }

        IoTValue *lhs = LHS->exec();  // если присваивания не произошло, значит операция иная и необходимо значение левого операнда
        if (lhs == nullptr) return nullptr;

        // составные присваивания += -= *= /= вычисляются как обычная операция с последующей записью результата
        signed char calcOp = Op;
        switch (Op) {
            case tok_addassign: calcOp = '+'; break;
            case tok_subassign: calcOp = '-'; break;
            case tok_mulassign: calcOp = '*'; break;
            case tok_divassign: calcOp = '/'; break;
        }

        IoTValue *res = calc(calcOp, lhs, rhs);
        if (res && calcOp != Op) LHS->setValue(res, true);
        return res;
    }

    IoTValue *calc(signed char op, IoTValue *lhs, IoTValue *rhs) {
        switch (op) {
            case '|':
                return boolValue(isTruthy(lhs) || isTruthy(rhs));
            case '&':
                return boolValue(isTruthy(lhs) && isTruthy(rhs));
            case '>':
            case '<':
            case tok_lesseq:
            case tok_greateq:
                return boolValue(compare(op, lhs, rhs));
            case tok_equal:
                return boolValue(isEqual(lhs, rhs));
            case tok_notequal:
                return boolValue(!isEqual(lhs, rhs));
        }

        IoTValue *val = getVal();
        if (val == nullptr) return nullptr;
        val->isDecimal = true;
        switch (op) {
            case '*':
                val->valD = numberOf(lhs) * numberOf(rhs);
                break;
            case '/':
                if (numberOf(rhs) != 0)
                    val->valD = numberOf(lhs) / numberOf(rhs);
                else
                    val->valD = 3.4E+38;
                break;

            case '+':
                if (lhs->isDecimal && rhs->isDecimal)
                    val->valD = lhs->valD + rhs->valD;
                else {
                    fillText(lhs);
                    fillText(rhs);
                    val->valS = lhs->valS + rhs->valS;
                    val->valD = 1;
                    val->isDecimal = false;
                }
                break;

            case '-':
                if (lhs->isDecimal && rhs->isDecimal)
                    val->valD = lhs->valD - rhs->valD;
                else {
                    fillText(lhs);
                    fillText(rhs);
                    val->valS = lhs->valS;
                    val->valS.replace(rhs->valS, "");
                    val->valD = 1;
                    val->isDecimal = false;
                }
                break;

            default:
                break;
        }
        if (val->isDecimal) val->valS = "";  // числовой результат не должен нести строковое представление предыдущих вычислений
        return val;
    }

    // умножение, деление и сравнение работают с числами: непустая строка считается единицей, пустая - нулём
    static float numberOf(const IoTValue *val) {
        return val->isDecimal ? val->valD : val->valS != "";
    }

    // небольшой костыль пока не переделаем работу со значениями, планируется добавить long, работу со временем, перенести округление и модификаторы в IoTValue
    // пока для сохранения округления в IoTItem применяется хитрость с сохранением внешнего вида числа в строку valS,
    // но некоторые модули и системные не делают этого, поэтому отлавливаем эту ситуацию тут и учитываем.
    static void fillText(IoTValue *val) {
        if (val->isDecimal && val->valS == "") val->valS = (String)val->valD;
    }

    bool isEqual(IoTValue *lhs, IoTValue *rhs) {
        if (lhs->isDecimal && rhs->isDecimal) return lhs->valD == rhs->valD;
        fillText(lhs);
        fillText(rhs);
        return compStr(lhs->valS, rhs->valS);
    }

    static bool compare(signed char op, const IoTValue *lhs, const IoTValue *rhs) {
        // значения нет: времени ещё не известно, датчик не ответил. Такое сравнение всегда ложно
        if (isNoValue(lhs) || isNoValue(rhs)) return false;
        // две строки сравниваются по алфавиту, так можно сравнивать время "07:30" и даты вида "2026-12-14"
        if (!lhs->isDecimal && !rhs->isDecimal && lhs->valS != "" && rhs->valS != "") {
            int diff = strcmp(lhs->valS.c_str(), rhs->valS.c_str());
            if (op == '>') return diff > 0;
            if (op == '<') return diff < 0;
            return op == tok_lesseq ? diff <= 0 : diff >= 0;
        }
        float a = numberOf(lhs), b = numberOf(rhs);
        if (op == '>') return a > b;
        if (op == '<') return a < b;
        return op == tok_lesseq ? a <= b : a >= b;
    }

    bool compStr(const String &str1, const String &str2) {
        if (str1.length() != str2.length()) return false;
        for (unsigned int i = 0; i < str1.length(); i++) {
            if (str1[i] == '*' || str2[i] == '*') continue;  //считаем, что если есть подстановочная звезда, то символы равны
            if (str1[i] != str2[i]) return false;
        }

        return true;  // str1 == str2;
    }
};

/// CallExprAST - Класс узла выражения для вызова команды модуля.
class CallExprAST : public ExprAST {
    enum CallOp : uint8_t {
        callop_module = 0,
        callop_exit,
        callop_getIntFromNet,
        callop_doByInterval,
        callop_setInterval,
        callop_age
    };

    uint32_t CalleeHash;
    String Cmd;
    CallOp operation;
    std::vector<ExprAST *> Args;
    IoTValue ret;  // хранение возвращаемого значения, т.к. возврат по ссылке осуществляется

   public:
    CallExprAST(uint32_t calleeHash, const String &callee, const String &cmd, std::vector<ExprAST *> &args)
        : CalleeHash(calleeHash), Cmd(cmd), Args(args) {
        if (Cmd == F("exit") || callee == F("exit"))
            operation = callop_exit;
        else if (Cmd == F("getIntFromNet"))
            operation = callop_getIntFromNet;
        else if (Cmd == F("doByInterval"))
            operation = callop_doByInterval;
        else if (Cmd == F("setInterval"))
            operation = callop_setInterval;
        else if (Cmd == F("age"))
            operation = callop_age;
        else
            operation = callop_module;
    }

    IoTValue *exec() {
        if (isIotScenException) return nullptr;  // если прерывание, то сразу выходим

        if (operation == callop_exit) {  // если системная команда, то выполняем и выходим
            IoTValue *tmp = nullptr;
            if (Args.size() > 0 && Args[0]) tmp = Args[0]->exec();
            if (tmp)
                SerialPrint("i", "SysExt", "Exit = '" + tmp->valS + "'");
            else
                SerialPrint("i", "SysExt", "Exit");

            isIotScenException = true;
            return nullptr;
        }

        IoTItem *Item = findIoTItem(CalleeHash);  // элемент мог появиться из сети или удалиться в процессе работы
        if (!Item) return nullptr;

        if (operation == callop_getIntFromNet) {
            ret.clear();
            ret.valD = Item->getIntFromNet();
            return &ret;

        } else if (operation == callop_age) {  // сколько секунд назад элемент получил последнее значение
            ret.clear();
            ret.valD = Item->getAge();
            return &ret;

        } else if (operation == callop_doByInterval) {  // вызываем системную функцию периодического выполнения вне таймера
            Item->doByInterval();
            ret = Item->value;
            return &ret;
        }

        // если все же все ок, то готовим параметры для передачи в модуль
        std::vector<IoTValue> ArgsAsIoTValue;
        ArgsAsIoTValue.reserve(Args.size());
        for (unsigned int i = 0; i < Args.size(); i++) {
            if (Args[i] == nullptr) return nullptr;
            IoTValue *tmp = Args[i]->exec();
            if (tmp != nullptr)
                ArgsAsIoTValue.push_back(*tmp);
            else
                return nullptr;
        }

        if (operation == callop_setInterval) {  // меняем интервал выполнения задач модуля налету
            if (ArgsAsIoTValue.size() == 1) {
                // Дробная секунда раньше округлялась до 0 и выключала опрос: теперь это миллисекунды.
                // Огромное число при переводе в long дало бы что угодно, поэтому ограничиваем до перевода
                float s = ArgsAsIoTValue[0].valD;
                if (!isnan(s)) {
                    if (s > 2000000.0f) s = 2000000.0f;
                    if (s < -2000000000.0f) s = -2000000000.0f;
                    long interval = (long)s;
                    if (s > 0 && s < 1) interval = s * 1000 >= 1 ? -(long)(s * 1000) : -1;  // отрицательное - миллисекунды
                    Item->setInterval(interval);
                }
                ret.clear();
                ret.valD = Item->getInterval();
                return &ret;
            }
        }

        ret = Item->execute(Cmd, ArgsAsIoTValue);  // вызываем команду из модуля напрямую с передачей всех аргументов
        return &ret;
    }

    ~CallExprAST() {
        deleteAll(Args);
    }
};

// Для сокращения количества преобразований используем числовые коды для фиксации названия системной функции,
// которые поддерживает прошивка
enum SysOp {
    sysop_notfound = 0,
    sysop_reboot = 1,
    sysop_digitalRead,
    sysop_analogRead,     //
    sysop_digitalWrite,   //
    sysop_digitalInvert,  //
    sysop_deepSleep,      //
    sysop_getHours,       //
    sysop_getMinutes,     //
    sysop_getSeconds,     //
    sysop_getMonth,       //
    sysop_getMonthText,   //=
    sysop_getDay,         //=
    sysop_getWeekday,     //=
    sysop_getWeekdayText, //=
    sysop_gethhmm,
    sysop_gethhmmss,
    sysop_getTime,
    sysop_getUnixTime,     //=
    sysop_dateToUnix,      //=
    sysop_unixToDate,      //=
    sysop_getRSSI,
    sysop_getIP,
    sysop_mqttPub,
    sysop_getUptime,
    sysop_mqttIsConnect,
    sysop_wifiIsConnect,
    sysop_setInterval,
    sysop_addPortMap
};

static SysOp getSysOp(uint32_t calleeHash) {
    switch (calleeHash) {
        case hashLit("reboot"): return sysop_reboot;
        case hashLit("digitalRead"): return sysop_digitalRead;
        case hashLit("analogRead"): return sysop_analogRead;
        case hashLit("digitalWrite"): return sysop_digitalWrite;
        case hashLit("digitalInvert"): return sysop_digitalInvert;
        case hashLit("deepSleep"): return sysop_deepSleep;
        case hashLit("getHours"): return sysop_getHours;
        case hashLit("getMinutes"): return sysop_getMinutes;
        case hashLit("getSeconds"): return sysop_getSeconds;
        case hashLit("getMonth"): return sysop_getMonth;
        case hashLit("getMonthText"): return sysop_getMonthText;
        case hashLit("getDay"): return sysop_getDay;
        case hashLit("getWeekday"): return sysop_getWeekday;
        case hashLit("getWeekdayText"): return sysop_getWeekdayText;
        case hashLit("gethhmm"): return sysop_gethhmm;
        case hashLit("gethhmmss"): return sysop_gethhmmss;
        case hashLit("getTime"): return sysop_getTime;
        case hashLit("getUnixTime"): return sysop_getUnixTime;   //=
        case hashLit("dateToUnix"): return sysop_dateToUnix;     //=
        case hashLit("unixToDate"): return sysop_unixToDate;     //=
        case hashLit("getRSSI"): return sysop_getRSSI;
        case hashLit("getIP"): return sysop_getIP;
        case hashLit("mqttPub"): return sysop_mqttPub;
        case hashLit("getUptime"): return sysop_getUptime;
        case hashLit("mqttIsConnect"): return sysop_mqttIsConnect;
        case hashLit("wifiIsConnect"): return sysop_wifiIsConnect;
        case hashLit("setInterval"): return sysop_setInterval;
        case hashLit("addPortMap"): return sysop_addPortMap;
        default: return sysop_notfound;
    }
}

IoTValue sysExecute(SysOp command, std::vector<IoTValue> &param) {
    IoTValue value = {};

    if (_time_isTrust)
        switch (command) {
            case sysop_getHours:
                value.valD = _time_local.hour;
                break;
            case sysop_getMinutes:
                value.valD = _time_local.minute;
                break;
            case sysop_getSeconds:
                value.valD = _time_local.second;
                break;
            case sysop_getMonth:
                value.valD = _time_local.month;
                break;
            case sysop_getDay:
                value.valD = _time_local.day_of_month;
                break;
            case sysop_gethhmm:
                value.isDecimal = false;
                value.valS = getTimeLocal_hhmm();
                break;
            case sysop_gethhmmss:
                value.isDecimal = false;
                value.valS = getTimeLocal_hhmmss();
                break;
            case sysop_getTime:
                value.isDecimal = false;
                value.valS = getDateTimeDotFormated();
                break;
            case sysop_getUnixTime:
                value.isDecimal = true;
                value.valD = (double)(time(nullptr) - 1700000000); // Остается ~97 000 000 — точность до 1 сек сохраняется!
                break;
            case sysop_dateToUnix:
                value.isDecimal = true;
                value.valD = 0;
                    if (param.size() >= 1 && !param[0].isDecimal) {
                        int d = 0, m = 0, y = 0, hh = 0, mm = 0, ss = 0;
                // Поддерживает форматы "ДД.ММ.ГГГГ ЧЧ:ММ:СС", "ДД.ММ.ГГГГ ЧЧ:ММ" и "ДД.ММ.ГГГГ"
                        int parsed = sscanf(param[0].valS.c_str(), "%d.%d.%d %d:%d:%d", &d, &m, &y, &hh, &mm, &ss);
                    if (parsed >= 3) {
                        struct tm t = {0};
                        t.tm_mday = d;
                        t.tm_mon = m - 1;
                        t.tm_year = y - 1900;
                        t.tm_hour = hh;
                        t.tm_min = mm;
                        t.tm_sec = ss;
                        t.tm_isdst = -1; // Автоопределение летнего/зимнего времени
                        time_t ts = mktime(&t);
                    if (ts != -1) {
                        value.valD = (double)(ts - 1700000000);
                    }
                }
            }
    
                break;
            case sysop_unixToDate:
            value.isDecimal = false;
            value.valS = "";
            if (param.size() >= 1 && param[0].isDecimal) {
                time_t ts = (time_t)param[0].valD + 1700000000;
                struct tm timeinfo;
                localtime_r(&ts, &timeinfo);
                char buf[24];
                // Если передан второй аргумент 1 -> короткий формат "ДД.ММ.ГГГГ", иначе полный "ДД.ММ.ГГГГ ЧЧ:ММ:СС"
                if (param.size() >= 2 && param[1].valD == 1) {
                    strftime(buf, sizeof(buf), "%d.%m.%Y", &timeinfo);
                } else {
                    strftime(buf, sizeof(buf), "%d.%m.%Y %H:%M:%S", &timeinfo);
                }
                value.valS = String(buf);
            }
            break;       
            case sysop_getMonthText:
                value.isDecimal = false;
                value.valS = getTimeLocal_Month(true);
                break;
            case sysop_getWeekday:
                value.valD = _time_local.day_of_week;
                break;
            case sysop_getWeekdayText:
                value.isDecimal = false; // <-- Снимаем флаг числа, переводим в строку!
                value.valS = getTimeLocal_Weekday(true); 
                break;      
            default:
                break;
        }
    else
        switch (command) {
            // без точного времени "none" возвращают только функции времени
            case sysop_getHours:
            case sysop_getMinutes:
            case sysop_getSeconds:
            case sysop_getMonth:
            case sysop_getMonthText:
            case sysop_getWeekday:
            case sysop_getWeekdayText:
            case sysop_getDay:
            case sysop_gethhmm:
            case sysop_gethhmmss:
            case sysop_getTime:
                value.isDecimal = false;
                value.valS = "none";
                break;
            default:
                break;
        }

    switch (command) {
        case sysop_reboot:
            saveValuesNow();
            ESP.restart();  // если сценарий перезагружает плату сразу после каждого включения, сработает безопасный запуск
            break;
        case sysop_digitalRead:
            if (param.size()) {
                IoTgpio.pinMode(param[0].valD, INPUT);
                value.valD = IoTgpio.digitalRead(param[0].valD);
            }
            break;
        case sysop_analogRead:
            if (param.size()) {
                IoTgpio.pinMode(param[0].valD, INPUT);
                value.valD = IoTgpio.analogRead(param[0].valD);
            }
            break;
        case sysop_digitalWrite:
            if (param.size() == 2) {
                IoTgpio.pinOutput(param[0].valD, param[1].valD);
            }
            break;
        case sysop_digitalInvert:
            if (param.size()) {
                IoTgpio.pinMode(param[0].valD, OUTPUT);
                IoTgpio.digitalInvert(param[0].valD);
            }
            break;
        case sysop_deepSleep:
            if (param.size()) {
                // Отрицательное или огромное время превратилось бы в число, с которым плата не проснётся,
                // а в поле её спасёт только отключение питания
                float sec = param[0].valD;
#if defined(ESP8266)
                float maxSec = ESP.deepSleepMax() / 1000000.0f;
#else
                float maxSec = 30 * 24 * 3600.0f;
#endif
                if (isnan(sec) || sec < 1 || sec > maxSec) {
                    SerialPrint("E", F("Scenario"), String(F("deepSleep: время должно быть от 1 до ")) + String((uint32_t)maxSec) + F(" с, команда пропущена"));
                    break;
                }
                uint64_t us = (uint64_t)sec * 1000000ULL;
                Serial.printf_P(PSTR("Ушел спать на %d сек..."), (int)sec);
#if defined(ESP32)
                esp_sleep_enable_timer_wakeup(us);
                delay(1000);
                saveValuesNow();
                safeStartSleep(sec);
                esp_deep_sleep_start();
#elif defined(ESP8266)
                saveValuesNow();
                safeStartSleep(sec);
                ESP.deepSleep(us);
#endif
            }
            break;
        case sysop_getRSSI:
            value.valD = WiFi.RSSI();
            value.isDecimal = true;
            break;
        case sysop_getIP:
            value.valS = jsonReadStr(settingsFlashJson, F("ip"));
            value.isDecimal = false;
            break;
        case sysop_mqttPub:
            if (param.size() == 2) {
                String tmpStr = param[1].valS;
                if (param[1].isDecimal) tmpStr = String(param[1].valD);
                value.valD = publish(param[0].valS, tmpStr);
            }
            break;
        case sysop_getUptime:
            value.valS = jsonReadStr(errorsHeapJson, F("upt"));
            value.isDecimal = false;
            break;
        case sysop_mqttIsConnect:
            value.valD = mqttIsConnect();
            break;
        case sysop_wifiIsConnect:
            value.valD = isNetworkActive();
            break;
        case sysop_setInterval:
            if (param.size() == 1) {

            }
            break;
        case sysop_addPortMap:
            if (param.size() == 5) {
                addPortMap(param[0].valS,  param[1].valS, param[2].valD, param[3].valS, param[4].valD);
            }
            break;
        default:
            break;
    }

    return value;
}

/// SysCallExprAST - Класс узла выражения для вызова системных команд.
class SysCallExprAST : public ExprAST {
    std::vector<ExprAST *> Args;
    IoTValue ret;  // хранение возвращаемого значения, т.к. возврат по ссылке осуществляется
    SysOp operation;

   public:
    SysCallExprAST(uint32_t calleeHash, std::vector<ExprAST *> &args)
        : Args(args), operation(getSysOp(calleeHash)) {}

    IoTValue *exec() {
        if (isIotScenException) return nullptr;  // если прерывание, то сразу выходим

        // готовим параметры для передачи в в функцию интерпретатор действий
        std::vector<IoTValue> ArgsAsIoTValue;
        ArgsAsIoTValue.reserve(Args.size());
        for (unsigned int i = 0; i < Args.size(); i++) {
            if (Args[i] == nullptr) return nullptr;
            IoTValue *tmp = Args[i]->exec();
            if (tmp != nullptr)
                ArgsAsIoTValue.push_back(*tmp);
            else
                return nullptr;
        }

        ret = sysExecute(operation, ArgsAsIoTValue);  // вызываем функцию интерпретатор с передачей всех аргументов

        return &ret;
    }

    ~SysCallExprAST() {
        deleteAll(Args);
    }
};

/// IfExprAST - Класс узла выражения для if/then/else.
class IfExprAST : public ExprAST {
    ExprAST *Cond, *Then, *Else;
    uint32_t *IDHashes = nullptr;  // хэши ИД, встречающихся в условиях (только у if верхнего уровня, включая вложенные условия)
    uint16_t IDCount = 0;

   public:
    IfExprAST(ExprAST *cond, ExprAST *then, ExprAST *_else, const std::vector<uint32_t> *hashes)
        : Cond(cond), Then(then), Else(_else) {
        if (hashes && hashes->size()) {
            IDHashes = new (std::nothrow) uint32_t[hashes->size()];
            if (IDHashes) {
                IDCount = hashes->size();
                for (uint16_t i = 0; i < IDCount; i++) IDHashes[i] = (*hashes)[i];
            } else
                SerialPrint("E", F("Scenario"), F("Out of memory"));
        }
    }

    bool hasEventIdName(uint32_t eventHash) {
        for (uint16_t i = 0; i < IDCount; i++) {  // определяем встречался ли ИД, для которого исполняем сценарий в выражении IF
            if (IDHashes[i] == eventHash) return true;
        }
        return false;
    }

    IoTValue *exec() {
        if (isIotScenException) return nullptr;
        if (execTooDeep()) return nullptr;
        IoTValue *cond_ret = nullptr;

        if (Cond) cond_ret = Cond->exec();

        if (!cond_ret) return nullptr;

        if (isTruthy(cond_ret)) {
            if (Then == nullptr) return nullptr;
            Then->exec();
        } else {
            if (Else == nullptr) return nullptr;
            Else->exec();
        }

        scenario_yield();

        return cond_ret;
    }

    ~IfExprAST() {
        drop(Cond);
        drop(Then);
        drop(Else);
        if (IDHashes) delete[] IDHashes;
    }
};

/// BracketsExprAST - Класс узла блока кода {}.
class BracketsExprAST : public ExprAST {
    std::vector<ExprAST *> BracketsList;

   public:
    BracketsExprAST(std::vector<ExprAST *> &bracketsList)
        : BracketsList(bracketsList) {}

    IoTValue *exec() {
        if (isIotScenException) return nullptr;

        IoTValue *lastExecValue = nullptr;
        for (unsigned int i = 0; i < BracketsList.size(); i++) {
            if (BracketsList[i] == nullptr) return nullptr;
            lastExecValue = BracketsList[i]->exec();
            if (isIotScenException) break;
        }

        return lastExecValue;
    }

    ~BracketsExprAST() {
        deleteAll(BracketsList);
    }
};

//===----------------------------------------------------------------------===//
// Lexer (Лексический анализатор)
//===----------------------------------------------------------------------===//

int IoTScenario::getLastChar() {
    if (file && file.available()) {
        LastChar = file.read();
        if (LastChar == 10) curLine++;
        return LastChar;
    }
    return EOF;
}

/// gettok - Возвращает следующий токен из файла сценария.
int IoTScenario::gettok() {
    // Пропускаем пробелы и комментарии до конца строки
    while (1) {
        while (isspace(LastChar) || LastChar == ';')
            LastChar = getLastChar();
        if (LastChar != '#') break;
        do LastChar = getLastChar();
        while (LastChar != EOF && LastChar != '\n' && LastChar != '\r');
    }

    if (isalpha(LastChar) || LastChar == '_') {  // идентификатор: [a-zA-Z][a-zA-Z0-9]*
        IdentifierStr = String((char)LastChar);
        while (isalnum((LastChar = getLastChar())) || LastChar == '_') {
            IdentifierStr += (char)LastChar;
        }

        if (IdentifierStr == "if") return tok_if;
        if (IdentifierStr == "then") return tok_then;
        if (IdentifierStr == "else") return tok_else;
        IdentifierHash = hashFNV1a(IdentifierStr);
        return tok_identifier;
    }

    if (isdigit(LastChar)) {  // Число: [0-9.]+   знак минус разбирается парсером
        NumStr = "";
        do {
            NumStr += (char)LastChar;
            LastChar = getLastChar();
        } while (isdigit(LastChar) || LastChar == '.');

        return tok_number;
    }

    if (LastChar == '"') {  // "строка"
        int startLine = curLine;
        IdentifierStr = "";
        LastChar = getLastChar();
        while (LastChar != '"' && LastChar != EOF) {
            if (LastChar == '\\') {     // обработка экранированных символов в строке
                LastChar = getLastChar();
                if (LastChar == '"') {
                    IdentifierStr += '"';
                } else if (LastChar == 'n') {
                    IdentifierStr += '\n';
                } else if (LastChar == '\\') {
                    IdentifierStr += '\\';
                }
            } else {
                IdentifierStr += (char)LastChar;
            }
            LastChar = getLastChar();
        }
        if (LastChar == EOF) {
            curLine = startLine;
            Error(F("у кавычки нет пары"));
        }
        LastChar = getLastChar();

        return tok_string;
    }

    // Проверка конца файла.
    if (LastChar == EOF)
        return tok_eof;

    // двухсимвольные операторы: первый символ, второй символ, токен
    static const struct {
        char first, second;
        signed char tok;
    } twoCharOps[] = {
        {'=', '=', tok_equal},
        {':', '=', tok_silentset},
        {'!', '=', tok_notequal},
        {'<', '=', tok_lesseq},
        {'>', '=', tok_greateq},
        {'+', '+', tok_inc},
        {'+', '=', tok_addassign},
        {'-', '-', tok_dec},
        {'-', '=', tok_subassign},
        {'*', '=', tok_mulassign},
        {'/', '=', tok_divassign}};

    int ThisChar = LastChar;
    LastChar = getLastChar();
    for (unsigned int i = 0; i < sizeof(twoCharOps) / sizeof(twoCharOps[0]); i++) {
        if (twoCharOps[i].first == ThisChar && twoCharOps[i].second == LastChar) {
            LastChar = getLastChar();
            return twoCharOps[i].tok;
        }
    }

    // В противном случае просто возвращаем символ как значение ASCII
    return ThisChar;
}

//===----------------------------------------------------------------------===//
// Parser (Парсер или Синтаксический Анализатор)
//===----------------------------------------------------------------------===//

int IoTScenario::getNextToken() {
    return CurTok = gettok();
}

/// GetTokPrecedence - Возвращает приоритет текущего бинарного оператора.
int IoTScenario::GetTokPrecedence() {
    for (unsigned int i = 0; i < sizeof(BinopPrecedence) / sizeof(BinopPrecedence[0]); i++) {
        if (BinopPrecedence[i].op == CurTok) return BinopPrecedence[i].prec;
    }
    return -1;
}

/// Error* - Это небольшие вспомогательные функции для обработки ошибок.
ExprAST *IoTScenario::Error(const String &Str) {
    Serial.printf_P(PSTR("Scenario error in line %d: %s\n"), curLine, Str.c_str());
    if (!_parseError) _errorText = String(F("около строки ")) + String(curLine) + ": " + Str;
    _parseError = true;
    return nullptr;
}

// Отдельные функции, а не строки по месту: временные строки занимали бы стек на каждом уровне вложенности
ExprAST *IoTScenario::Error(const __FlashStringHelper *text) { return Error(String(text)); }

ExprAST *IoTScenario::unexpectedToken() {
    if (CurTok == tok_eof) return Error(F("сценарий неожиданно закончился"));
    if (CurTok == tok_then || CurTok == tok_else) return Error(F("лишнее слово then или else"));
    if (CurTok <= ' ' || CurTok >= 127) return Error(F("непонятная запись"));
    String text = F("лишний символ ");
    text += (char)CurTok;
    return Error(text);
}

ExprAST *IoTScenario::negative(ExprAST *operand) { return new BinaryExprAST('-', addNumber("0"), operand); }

// Запоминаем, какие элементы участвуют в условии
void IoTScenario::addCondHash() {
    for (unsigned int i = 0; i < _condHashes.size(); i++) {
        if (_condHashes[i] == IdentifierHash) return;
    }
    _condHashes.push_back(IdentifierHash);
}

// Одинаковые переменные и числа в сценарии - это один и тот же узел, так дерево занимает заметно меньше памяти
ExprAST *IoTScenario::addLeaf(uint32_t key, ExprAST *(*create)(uint32_t key, const String &text), const String &text) {
    for (unsigned int i = 0; i < _leaves.size(); i++) {
        if (_leaves[i].key == key) return _leaves[i].node;
    }
    ExprAST *node = create(key, text);
    _leaves.push_back({key, node});
    return node;
}

static ExprAST *createVariable(uint32_t key, const String &text) { return new VariableExprAST(key); }
static ExprAST *createNumber(uint32_t key, const String &text) { return new NumberExprAST(text); }

ExprAST *IoTScenario::addVariable(uint32_t nameHash) { return addLeaf(nameHash, createVariable, ""); }
// имя переменной не может начинаться с решётки, поэтому число и переменная не совпадут
ExprAST *IoTScenario::addNumber(const String &text) { return addLeaf(hashFNV1a("#" + text), createNumber, text); }

// Разбор вложенных скобок и условий вызывает сам себя. Если стек закончится, плата перезагрузится, и так при каждом включении
// Цепочка else if вызывает ParseIfExpr напрямую, мимо счётчика _depth, поэтому и на ESP32 меряем сам стек
#ifdef ESP8266
#define SCENARIO_STACK_RESERVE 1400
#else
#define SCENARIO_STACK_RESERVE 3000
#endif
#define SCENARIO_MAX_DEPTH 60
bool IoTScenario::tooDeep() {
    return scenarioStackLeft() < SCENARIO_STACK_RESERVE || _depth > SCENARIO_MAX_DEPTH;
}

ExprAST *IoTScenario::ParseIdentifierExpr(bool callFromCondition) {
    if (_parseError) return nullptr;

    String IdName = IdentifierStr;
    uint32_t IdHash = IdentifierHash;
    String Cmd = "";

    getNextToken();  // получаем идентификатор.

    if (CurTok == '.') {
        getNextToken();
        Cmd = IdentifierStr;
        getNextToken();
    }

    if (CurTok != '(') {  // Обычная переменная.
        // создаем экземпляр переменной в любом случае, даж если элемента нет, т.к. переменная может придти из сети позже
        ExprAST *Var = addVariable(IdHash);

        if (CurTok == tok_inc || CurTok == tok_dec) {  // постфиксные a++ и a--
            signed char op = CurTok == tok_inc ? tok_addassign : tok_subassign;
            getNextToken();
            return new BinaryExprAST(op, Var, addNumber("1"));
        }
        return Var;
    }

    // Вызов функции.
    getNextToken();  // получаем (
    std::vector<ExprAST *> Args;
    if (CurTok != ')') {
        while (1) {
            ExprAST *Arg = ParseExpression(callFromCondition);
            if (!Arg) {
                deleteAll(Args);
                return nullptr;
            }
            Args.push_back(Arg);

            if (CurTok == ')') break;

            if (CurTok != ',') {
                deleteAll(Args);
                return Error(F("в списке аргументов нет запятой или закрывающей скобки )"));
            }
            getNextToken();
        }
    }

    getNextToken();  // получаем )

    if (Cmd == "" && IdName == F("exit"))  // exit() без ИД элемента прерывает сценарий так же, как ID.exit()
        return new CallExprAST(IdHash, IdName, IdName, Args);
    else if (Cmd == "") {
        // Опечатка (getHour вместо getHours) раньше проходила молча, и условие просто никогда не выполнялось.
        // Разбор не останавливаем: из-за одной опечатки не должен перестать работать весь сценарий
        if (getSysOp(IdHash) == sysop_notfound)
            SerialPrint("E", F("Scenario"), String(F("около строки ")) + String(curLine) + F(": нет такой функции ") + IdName + F("(), вызов не сработает"));
        return new SysCallExprAST(IdHash, Args);  // создаем объект запуска системной функции
    }
    else
        return new CallExprAST(IdHash, IdName, Cmd, Args);  // создаем объект запуска функции в любом случае даж если элемента пока нет
}

ExprAST *IoTScenario::ParseNumberExpr(bool negative) {
    if (_parseError) return nullptr;

    String numText = NumStr;
    if (negative) numText = "-" + NumStr;
    ExprAST *Result = addNumber(numText);
    getNextToken();  // получаем число
    return Result;
}

ExprAST *IoTScenario::ParseParenExpr(bool callFromCondition) {
    getNextToken();  // получаем (.
    ExprAST *V = ParseExpression(callFromCondition);
    if (!V) return nullptr;

    if (CurTok != ')') {
        drop(V);
        return Error(F("нет закрывающей скобки )"));
    }
    getNextToken();  // получаем ).
    return V;
}

static __attribute__((noinline)) ExprAST *createBrackets(std::vector<ExprAST *> &list) { return new BracketsExprAST(list); }
static __attribute__((noinline)) ExprAST *createIf(ExprAST *cond, ExprAST *then, ExprAST *other, std::vector<uint32_t> *hashes) { return new IfExprAST(cond, then, other, hashes); }

ExprAST *IoTScenario::ParseBracketsExpr(bool callFromCondition) {
    if (_parseError) return nullptr;

    int startLine = curLine;
    getNextToken();  // получаем {.
    std::vector<ExprAST *> bracketsList;

    while (CurTok != '}') {
        ExprAST *Expr = ParseExpression(callFromCondition);
        if (!Expr) {
            deleteAll(bracketsList);
            return nullptr;
        }
        bracketsList.push_back(Expr);

        if (CurTok == tok_eof) {
            deleteAll(bracketsList);
            curLine = startLine;
            return Error(F("у скобки { нет закрывающей }"));
        }
    }

    getNextToken();  // получаем }.
    return createBrackets(bracketsList);
}

ExprAST *IoTScenario::ParseQuotesExpr() {
    if (_parseError) return nullptr;

    ExprAST *Result = new StringExprAST(IdentifierStr);
    getNextToken();  // получаем строку
    return Result;
}

ExprAST *IoTScenario::ParseIfExpr() {
    if (_parseError) return nullptr;
    if (tooDeep()) return Error(F("слишком много вложенных условий или скобок"));

    bool topLevel = _ifDepth++ == 0;
    getNextToken();  // Получаем if.

    // условие.
    ExprAST *Cond = ParseExpression(true);
    if (!Cond) return nullptr;

    if (CurTok != tok_then) {
        drop(Cond);
        return Error(F("после условия нет слова then"));
    }
    getNextToken();  // Получаем then

    ExprAST *Then = ParseExpression(false);
    if (!Then) {
        drop(Cond);
        return nullptr;
    }

    ExprAST *Else = nullptr;
    if (CurTok == tok_else) {
        getNextToken();
        Else = CurTok == tok_if ? ParseIfExpr() : ParseExpression(false);  // else if - без лишних вызовов, их бывает много
        if (!Else) {
            drop(Cond);
            drop(Then);
            return nullptr;
        }
    }

    _ifDepth--;
    // ИД из условий вложенных if тоже относятся к if верхнего уровня, т.к. только он проверяется при событии
    return createIf(Cond, Then, Else, topLevel ? &_condHashes : nullptr);
}

ExprAST *IoTScenario::ParsePrimary(bool callFromCondition) {
    if (tooDeep()) return Error(F("слишком много вложенных условий или скобок"));
    _depth++;
    ExprAST *node = ParsePrimaryToken(callFromCondition);
    _depth--;
    return node;
}

ExprAST *IoTScenario::ParsePrimaryToken(bool callFromCondition) {
    switch (CurTok) {
        default:
            return unexpectedToken();
        case tok_identifier:
            if (callFromCondition) addCondHash();
            return ParseIdentifierExpr(callFromCondition);
        case tok_number:
            return ParseNumberExpr();
        case '-': {  // унарный минус
            getNextToken();
            if (CurTok == tok_number) return ParseNumberExpr(true);
            ExprAST *Operand = ParsePrimary(callFromCondition);
            return Operand ? negative(Operand) : nullptr;
        }
        case '!': {  // логическое отрицание
            getNextToken();
            ExprAST *Operand = ParsePrimary(callFromCondition);
            if (!Operand) return nullptr;
            return new UnaryNotExprAST(Operand);
        }
        case '(':
            return ParseParenExpr(callFromCondition);
        case '{':
            return ParseBracketsExpr(callFromCondition);
        case tok_string:
            return ParseQuotesExpr();
        case tok_if:
            return ParseIfExpr();
    }
}

ExprAST *IoTScenario::ParseBinOpRHS(int ExprPrec, ExprAST *LHS, bool callFromCondition) {
    // Если это бинарный оператор, получаем его приоритет
    while (1) {
        if (_parseError) {
            drop(LHS);
            return nullptr;
        }

        int TokPrec = GetTokPrecedence();

        // Если этот бинарный оператор связывает выражения по крайней мере так же,
        // как текущий, то используем его
        if (TokPrec < ExprPrec)
            return LHS;

        // Отлично, мы знаем, что это бинарный оператор.
        int BinOp = CurTok;
        getNextToken();  // eat binop

        // Разобрать первичное выражение после бинарного оператора
        ExprAST *RHS = ParsePrimary(callFromCondition);
        if (!RHS) {
            drop(LHS);
            return nullptr;
        }

        // Если BinOp связан с RHS меньшим приоритетом, чем оператор после RHS,
        // то берём часть вместе с RHS как LHS.
        int NextPrec = GetTokPrecedence();
        if (TokPrec < NextPrec) {
            RHS = ParseBinOpRHS(TokPrec + 1, RHS, callFromCondition);
            if (RHS == nullptr) {
                drop(LHS);
                return nullptr;
            }
        }

        // Собираем LHS/RHS.
        LHS = new BinaryExprAST(BinOp, LHS, RHS);
    }
}

ExprAST *IoTScenario::ParseExpression(bool callFromCondition) {
    ExprAST *LHS = ParsePrimary(callFromCondition);
    if (!LHS) return nullptr;
    return ParseBinOpRHS(0, LHS, callFromCondition);
}

void IoTScenario::clear() {
    if (_execDepth > 0) return;  // сейчас выполняется
    deleteAll(_ifs);
    std::vector<ExprAST *>().swap(_ifs);
    for (unsigned int i = 0; i < _leaves.size(); i++) delete _leaves[i].node;
    std::vector<Leaf>().swap(_leaves);
}

// Ошибка видна на странице "Системные": блоки сценария после неё не работают, и без сообщения этого не заметить
void IoTScenario::reportError() {
    static bool reported = false;
    if (!_parseError && !reported) return;
    reported = _parseError;
    String text;
    if (_parseError) text = _errorText + F(". Дальше этого места сценарий не работает");
    jsonWriteStr(errorsHeapJson, F("scn"), text);
    _errorText = String();
}

// разбираем файл сценария в дерево AST один раз, далее при событиях работаем только с деревом в памяти
void IoTScenario::loadScenario(const String &fileName) {
    if (_execDepth > 0) {  // нельзя удалять дерево, которое сейчас выполняется
        _pendingFileName = fileName;
        return;
    }

    clear();
    isIotScenException = false;
    _parseError = false;
    _depth = 0;

    if (file) file.close();
    file = FileFS.open(fileName.c_str(), "r");
    if (!file) {
        SerialPrint("E", F("Scenario"), F("open file error"));
        return;
    }

    LastChar = ' ';
    curLine = 1;
    getNextToken();

    while (CurTok != tok_eof && !_parseError) {
        if (CurTok == tok_if) {
            _ifDepth = 0;
            _condHashes.clear();
            ExprAST *tmpAST = ParseIfExpr();
            if (tmpAST)
                _ifs.push_back(tmpAST);
            else if (!_parseError)
                getNextToken();
        } else
            getNextToken();
    }

    file.close();
    std::vector<uint32_t>().swap(_condHashes);
    _ifs.shrink_to_fit();
    _leaves.shrink_to_fit();
    reportError();

    if (_parseError)
        SerialPrint("E", F("Scenario"), String(F("parsing stopped at line ")) + String(curLine) + F(", loaded blocks: ") + String(_ifs.size()));
    else
        SerialPrint("i", F("Scenario"), String(F("loaded blocks: ")) + String(_ifs.size()) + F(", free heap: ") + String(ESP.getFreeHeap()));
}

void IoTScenario::exec(const String &eventIdName) {
    if (eventIdName == "") return;
    exec(hashFNV1a(eventIdName));
}

// выполняем только те блоки if, в условиях которых встречается ИД события
void IoTScenario::exec(uint32_t eventHash) {
    if (_ifs.empty() || eventHash == FNV1A_EMPTY_HASH) return;

    _execDepth++;
    isIotScenException = false;
    for (unsigned int i = 0; i < _ifs.size(); i++) {
        if (_ifs[i]->hasEventIdName(eventHash)) {
            _ifs[i]->exec();
            if (isIotScenException) break;  // exit() прекращает выполнение сценария для текущего события
        }
    }
    isIotScenException = false;
    _execDepth--;

    if (_execDepth == 0 && _pendingFileName != "") {
        String fileName = _pendingFileName;
        _pendingFileName = "";
        loadScenario(fileName);
    }
}

IoTScenario::IoTScenario() {}

IoTScenario::~IoTScenario() {
    clear();
    if (file) file.close();
}
