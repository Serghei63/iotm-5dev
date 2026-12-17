#include "utils/JsonUtils.h"
#include "utils/FileUtils.h"

// new================================================================================
String jsonReadStrDoc(DynamicJsonDocument &doc, String name) { return doc[name].as<String>(); }

void jsonWriteStrDoc(DynamicJsonDocument &doc, String name, String value) { doc[name] = value; }

// Сколько памяти займёт разобранный json: по 16 байт на каждое значение и копии всех строк. Считаем с запасом,
// по числу двоеточий, запятых и открывающих скобок. Настройки и ошибки занимают меньше половины JSON_BUFFER_SIZE,
// и выделять каждый раз весь буфер незачем
static size_t jsonDocSize(const String &json, size_t extra) {
    size_t slots = 2;
    for (const char *c = json.c_str(); *c; c++) {
        if (*c == ':' || *c == ',' || *c == '[' || *c == '{') slots++;
    }
    size_t size = slots * JSON_OBJECT_SIZE(1) + json.length() + extra + 32;
    return size < JSON_BUFFER_SIZE ? size : JSON_BUFFER_SIZE;
}

// new==============================================================================
// Чтение одного ключа без выделения памяти в куче: в маленький документ на стеке попадает только нужный ключ,
// остальные пропускаются фильтром. Возвращает false, если ключ со значением в него не поместился
#define JSON_KEY_DOC_SIZE 192

template <typename TReader>
static bool __attribute__((noinline)) jsonWithKeyOnStack(const String &json, const String &key, TReader &reader) {
    StaticJsonDocument<64> filter;
    filter[key] = true;
    if (filter.overflowed()) return false;
    StaticJsonDocument<JSON_KEY_DOC_SIZE> doc;
    DeserializationError error = deserializeJson(doc, json, DeserializationOption::Filter(filter));
    if (error == DeserializationError::NoMemory) return false;
    reader(doc, error);
    return true;
}

// reader(doc, error) вызывается один раз. Для длинных ключей и значений используется документ в куче
template <typename TReader>
static void jsonWithKey(const String &json, const String &key, TReader reader) {
    if (jsonWithKeyOnStack(json, key, reader)) return;
    DynamicJsonDocument doc(jsonDocSize(json, 0));
    DeserializationError error = deserializeJson(doc, json);
    reader(doc, error);
}

static void jsonReadError(const DeserializationError &error) {
    SerialPrint("E", F("jsonRead"), error.f_str());
    jsonErrorDetected();
}

template <typename T>
static bool jsonReadValue(const String &json, const String &key, T &value, bool e) {
    bool ret = false;
    jsonWithKey(json, key, [&](JsonDocument &doc, DeserializationError error) {
        if (error) {
            if (e) jsonReadError(error);
        } else if (!doc.containsKey(key)) {
            if (e) {
                SerialPrint("E", F("jsonRead"), key + F(" missing in ") + json);
                jsonErrorDetected();
            }
        } else {
            value = doc[key].as<T>();
            ret = true;
        }
    });
    return ret;
}

bool jsonRead(const String &json, String key, long &value, bool e) { return jsonReadValue(json, key, value, e); }

bool jsonRead(const String &json, String key, float &value, bool e) { return jsonReadValue(json, key, value, e); }

bool jsonRead(const String &json, String key, String &value, bool e) { return jsonReadValue(json, key, value, e); }

bool jsonRead(const String &json, String key, int &value, bool e) { return jsonReadValue(json, key, value, e); }

bool jsonRead(const String &json, String key, bool &value, bool e) {
    int lvalue = value;
    bool ret = jsonRead(json, key, lvalue, e);
    value = lvalue;
    return ret;
}

bool jsonReadArray(const String &json, String key, std::vector<String> &jArray, bool e) {
    // в документ попадает только нужный ключ
    StaticJsonDocument<64> filter;
    filter[key] = true;
    DynamicJsonDocument doc(512);
    DeserializationError error = deserializeJson(doc, json, DeserializationOption::Filter(filter));
    if (error == DeserializationError::NoMemory || filter.overflowed()) {
        doc = DynamicJsonDocument(jsonDocSize(json, 0));
        error = deserializeJson(doc, json);
    }
    if (error) {
        if (e) {
            SerialPrint("E", F("jsonReadArray"), error.f_str());
            jsonErrorDetected();
        }
        return false;
    } else if (!doc.containsKey(key)) {
        if (e) {
            SerialPrint("E", F("jsonReadArray"), key + F(" missing in ") + json);
            jsonErrorDetected();
        }
        return false;
    }

    if (doc[key].is<JsonArray>()) {
        for (size_t i = 0; i < doc[key].size(); i++) jArray.push_back(doc[key][i].as<String>());  // int8_t ломался на 128 элементах

    } else {
        jArray.push_back(doc[key].as<String>());
    }

    return true;
}

// new==============================================================================
// Запись готового документа в строку json. Если памяти не хватило, строка json остаётся прежней:
// терять все настройки или сохранённые значения из-за одной неудачной записи нельзя
static bool jsonStore(String &json, const DynamicJsonDocument &doc) {
    size_t len = measureJson(doc);
    String out;
    heapStat();
    if (!doc.overflowed() && out.reserve(len)) {
        serializeJson(doc, out);
        if (out.length() == len) {
            json = std::move(out);
            return true;
        }
    }
    SerialPrint("E", F("jsonWrite"), F("not enough memory, json not changed"));
    return false;
}

static size_t jsonTextLength(const String &value) { return value.length(); }
template <typename T>
static size_t jsonTextLength(const T &value) { return 0; }

// Общая реализация записи значения по ключу
template <typename T>
static bool jsonSetValue(String &json, const String &key, const T &value, bool e) {
    DynamicJsonDocument doc(jsonDocSize(json, key.length() + jsonTextLength(value)));
    // const - чтобы документ хранил копии строк, а не ссылки на json
    DeserializationError error = deserializeJson(doc, (const String &)json);
    if (error) {
        if (e) {
            SerialPrint("E", F("jsonWrite"), error.f_str());
            jsonErrorDetected();
        }
        // документ разобран не полностью, записывать его поверх исходного нельзя
        if (error == DeserializationError::NoMemory) return false;
    }
    // Если файла нет, вместо json приходит слово failed. Оно разбирается как false, и ключ молча пропал бы
    if (doc.is<bool>()) doc.clear();
    doc[key] = value;
    return jsonStore(json, doc) && !error;
}

bool jsonUpdate(String &json, const std::function<void(JsonDocument &doc)> &fill, size_t extra) {
    DynamicJsonDocument doc(jsonDocSize(json, extra));  // с запасом на новые ключи
    DeserializationError error = deserializeJson(doc, (const String &)json);
    if (error == DeserializationError::NoMemory) return false;
    fill(doc);
    return jsonStore(json, doc);
}

bool jsonWriteStr_(String &json, const String &key, const String &value, bool e) {
    return jsonSetValue(json, key, value, e);
}

bool jsonWriteBool_(String &json, const String &key, bool value, bool e) {
    return jsonSetValue(json, key, value, e);
}

bool jsonWriteInt_(String &json, const String &key, int value, bool e) {
    return jsonSetValue(json, key, value, e);
}

bool jsonWriteFloat_(String &json, const String &key, float value, bool e) {
    return jsonSetValue(json, key, value, e);
}

void writeUint8tValueToJsonString(uint8_t *payload, size_t length, size_t headerLenth, String &json) {
    String payloadStr;
    payloadStr.reserve(length + 1);
    for (size_t i = headerLenth; i < length; i++) {
        payloadStr += (char)payload[i];
    }
    jsonMergeObjects(json, payloadStr);
}

bool jsonMergeObjects(String &json1, String &json2, bool e) {
    bool ret = true;
    DynamicJsonDocument doc2(jsonDocSize(json2, 0));
    DeserializationError error2 = deserializeJson(doc2, (const String &)json2);
    DynamicJsonDocument doc1(jsonDocSize(json1, doc2.memoryUsage()));
    DeserializationError error1 = deserializeJson(doc1, (const String &)json1);
    jsonMergeDocs(doc1.as<JsonObject>(), doc2.as<JsonObject>());
    if (error1 || error2) {
        if (e) {
            SerialPrint("E", F("json"), F("jsonMergeObjects error"));
            jsonErrorDetected();
        }
        ret = false;
    }
    if (error1 == DeserializationError::NoMemory || error2 == DeserializationError::NoMemory) return false;
    return jsonStore(json1, doc1) && ret;
}

void jsonMergeDocs(JsonObject dest, JsonObjectConst src) {
    for (auto kvp : src) {
        dest[kvp.key()] = kvp.value();
    }
}

// depricated======================================================================
template <typename T>
static T jsonGetValue(const String &json, const String &name, bool e) {
    T value = T();
    jsonWithKey(json, name, [&](JsonDocument &doc, DeserializationError error) {
        if (error && e) jsonReadError(error);
        value = doc[name].as<T>();
    });
    return value;
}

String jsonReadStr(const String &json, String name, bool e) { return jsonGetValue<String>(json, name, e); }

boolean jsonReadBool(const String &json, String name, bool e) { return jsonGetValue<bool>(json, name, e); }

int jsonReadInt(const String &json, String name, bool e) { return jsonGetValue<int>(json, name, e); }

long int jsonReadLInt(const String &json, String name, bool e) { return jsonGetValue<long int>(json, name, e); }

// depricated========================================================================
void jsonWriteStr(String &json, String name, String value, bool e) {
    jsonSetValue(json, name, value, e);
}

void jsonWriteBool(String &json, String name, boolean value, bool e) {
    jsonSetValue(json, name, value, e);
}

void jsonWriteInt(String &json, String name, int value, bool e) {
    jsonSetValue(json, name, value, e);
}

void jsonWriteFloat(String &json, String name, float value, bool e) {
    jsonSetValue(json, name, value, e);
}

void jsonAppendString(String &out, const String &str) {
    out += '"';
    for (size_t i = 0; i < str.length(); i++) {
        char c = str[i];
        switch (c) {
            case '"': out += F("\\\""); break;
            case '\\': out += F("\\\\"); break;
            case '\n': out += F("\\n"); break;
            case '\r': out += F("\\r"); break;
            case '\t': out += F("\\t"); break;
            default:
                if ((uint8_t)c < 0x20) {
                    char tmp[8];
                    snprintf(tmp, sizeof(tmp), "\\u%04x", (unsigned)(uint8_t)c);
                    out += tmp;
                } else
                    out += c;
        }
    }
    out += '"';
}

void jsonErrorDetected() {
    // пример как отправить ошибку с количеством
    // jsonWriteInt(errorsHeapJson, F("jse2"), 1);
    // int number = jsonReadInt(errorsHeapJson, F("jse2n"));
    // number++;
    // jsonWriteInt(errorsHeapJson, F("jse2n"), number);
}