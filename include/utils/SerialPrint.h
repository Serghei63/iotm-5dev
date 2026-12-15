#pragma once
#include "Global.h"
#include "utils/TimeUtils.h"
#include "classes/IoTItem.h"

bool serialPrintWanted(const char* errorLevel);  // будет ли сообщение такого уровня кому-то показано
void SerialPrint(const String& errorLevel, const String& module, const String& msg, const String& itemId = "");