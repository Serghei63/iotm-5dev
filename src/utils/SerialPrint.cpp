
#include "utils/SerialPrint.h"

// Нужна, чтобы не собирать текст частого сообщения, когда журнал выключен
bool serialPrintWanted(const char* errorLevel) {
    return sysConfig.serialLog == 0 || (sysConfig.serialLog == 1 && errorLevel[0] == 'E') || (sysConfig.log != 0 && getNumWSClients());
}

void SerialPrint(const String& errorLevel, const String& module, const String& msg, const String& itemId) {
    const bool toSerial = sysConfig.serialLog == 0 || (sysConfig.serialLog == 1 && errorLevel.startsWith("E"));
    const bool toWs = sysConfig.log != 0 && getNumWSClients();
    const bool toScenario = errorLevel == "E" && itemId != "";
    if (!toSerial && !toWs && !toScenario) return;

    String tosend = prettyMillis(millis());
    tosend += " [";
    tosend += errorLevel;
    tosend += "] [";
    tosend += module;
    tosend += "] ";
    tosend += msg;
    if (toSerial) Serial.println(tosend);

    if (toWs) sendStringToWs(F("corelg"), tosend, -1);

    // создаем событие об ошибке для возможной реакции в сценарии
    if (toScenario) {
        cleanString(tosend);
        createItemFromNet(itemId + F("_onError"), tosend, 1);
    }
}