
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
    // Повторная ошибка обновляет уже созданный элемент и продлевает ему жизнь. Раньше каждая создавала новый,
    // около 300 байт на 7 с: несколько датчиков на оборванной линии съедали четверть памяти
    if (toScenario) {
        cleanString(tosend);
        String errId = itemId + F("_onError");
        IoTItem* old = findIoTItem(errId);
        if (old && !old->iAmLocal) {
            old->setIntFromNet(6);  // как у нового: интервал 1 с и запас 5 с
            old->setValue(tosend, false);
            generateEvent(old->getIDHash(), tosend);
        } else {
            createItemFromNet(errId, tosend, 1);
        }
    }
}