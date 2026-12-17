#pragma once
#include <Arduino.h>

class IoTItem;

// Замер самой долгой остановки основного цикла и наименьшего остатка памяти

void loopStatBegin();                               // начало loop()
void loopStatPart(const __FlashStringHelper* name);  // закончился участок цикла с этим названием
void loopStatPart(IoTItem* item);
void loopStatEnd();                                 // конец loop()
void heapStat();                                    // запомнить остаток памяти, если он наименьший
void heapStat(const __FlashStringHelper* group, const String& name);  // то же и записать, чем плата была занята

String loopStatMinute();  // наибольшая задержка с прошлого вызова
String loopStatMax();     // наибольшая задержка за время работы, без первой минуты
String heapStatMin();     // наименьший остаток памяти, чем плата была занята и когда
uint32_t heapStatMinValue();  // то же числом, байт
