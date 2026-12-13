# IoTManager: доработанная версия

Прошивка умного дома для ESP8266 и ESP32 на основе [IoTManager](https://github.com/IoTManagerProject/IoTManager) версии 5 (ветка разработки). Здесь исправлены ошибки и добавлены панель управления, редактор сценариев и сортировка в конфигураторе.

[Оригинальное описание проекта на английском](#iotmanager) – ниже.

## Что добавлено в веб-интерфейс

- **Панель `dash.html`.** Своя страница управления: несколько экранов, перетаскивание и размеры виджетов, группы, термостат, графики, схемы SVG и собственные виджеты на HTML. Открывается из меню «Панель» или по адресу `http://IP-платы/dash.html`.
- **Редактор сценариев** в «Конфигураторе»: подсветка, подсказки при вводе, справка по функциям, проверка ошибок до сохранения и кнопка «Форматировать».
- **Порядок элементов** в «Конфигураторе»: строки можно перетаскивать за ⠿ или сортировать нажатием на заголовок столбца.

Как делать свои виджеты и схемы, описано в [web_dash/README.md](web_dash/README.md).

## Что исправлено в прошивке

- **Wi-Fi (ESP8266).** Один отказ роутера больше не считается неверным паролем. Раньше плата после него оставалась в режиме точки доступа до перезагрузки.
- **`*` и `/` в сценариях** имеют одинаковый приоритет и считаются слева направо: `100 / 10 * 2` равно 20, а не 5.
- **`exit()`** прерывает сценарий и без имени элемента. Раньше работала только запись вида `t1.exit()`.
- **Одинаковые ID на разных платах** не конфликтуют, если элемент не отмечен как глобальный.
- **MQTT.** Если брокер недоступен, паузы между попытками растут от 20 секунд до 5 минут, и плата реже подвисает.

## Переход с прежней версии

Проверьте свои сценарии, эти места теперь работают иначе:

1. Формулы, где после `/` идёт `*`. Если нужно сначала умножить, поставьте скобки: `100 / (10 * 2)`.
2. Вызовы `exit()` без имени элемента: они начнут прерывать сценарий.

До прошивки сохраните с платы `config.json`, `scenario.txt` и `settings.json`: откройте `http://IP-платы/edit`.

## Установка

Нужны [PlatformIO](https://platformio.org/) и Python 3. Проект настроен на ESP8266 с памятью 16 МБ (например, WeMos D1 mini Pro).

1. Для другой платы или другого набора модулей измените `myProfile.json` и выполните `python PrepareProject.py -b esp8266_4mb`, указав свою плату. Список плат есть в начале файла `PrepareProject.py`.
2. Соберите и загрузите прошивку: `pio run -e esp8266_16mb -t upload`. Для другой платы здесь и ниже подставьте её имя.
3. На новую плату загрузите файлы интерфейса: `pio run -e esp8266_16mb -t uploadfs`.

> Команда `uploadfs` стирает с платы настройки, конфигурацию и сценарии. На работающей плате обновляйте файлы интерфейса через `/edit`: сначала `bundle.js.gz` и `scenario.js.gz` из `data_svelte/build` в папку `/build`, затем `dash.html.gz` и последним `index.html` из `data_svelte` в корень.

После первого запуска плата создаст точку доступа `IoTmanager` без пароля. Подключитесь к ней, откройте `http://192.168.4.1` и укажите свою сеть Wi-Fi в разделе «Подключение».

**Задайте логин и пароль веб-интерфейса** в разделе «Системные»: по умолчанию они пустые, и интерфейс открыт всем в вашей сети.

## Что нужно знать

- Доработки проверялись сборкой для `esp8266_16mb`. Другие платы с ними не собирались.
- Исправление Wi-Fi не относится к ESP32, там подключение устроено иначе.
- Модулю TelegramLT нужен собственный сервер пересылки. Впишите его адрес в `src/modules/exec/TelegramLT/TelegramLT.cpp` вместо `your-server.invalid`.
- Не публикуйте свои `myProfile.json` и `data_svelte/settings.json`: пароль Wi-Fi хранится в них открытым текстом.

---

# IoTManager

This is a smart home based on esp8266 and esp32 microcontrollers. These microcontrollers gained their popularity due to their low cost. Each such microcontroller is able to connect to your home wifi router. They can be purchased at any robotics store or on aliexpress, there are also ready-made devices based on them. This microcontroller has a certain number of pins on which digital signals are generated. Various peripheral devices can be connected to it: sensors, relays, stepper motors, servo drives, etc.

Our firmware allows you to receive data from all these devices and manage them. The iot manager app available for ios and android is used to display the data. In order to connect devices and the application, a special mqtt server is needed, in other words, an mqtt broker. All devices are first connected to a wifi router, and then to this mqtt broker, the application is also connected to it. As a result, through the application you can manage devices from anywhere in the world, monitor sensor readings, build graphs and much more. Broker mqtt can be used in the cloud, such as wqtt.ru, or your own, raised, for example, on a single-board computer raspberry pi. There is also a second way to manage devices, it works even when you do not have the Internet - control through a web browser. All your devices will be available on one page. Both methods, through the application or through the web, work simultaneously with full mutual synchronization.

To achieve your goal, you only need three things:

1. Buy an esp microcontroller
2. Download the app
3. Get a cloud broker

If remote control and the application are not needed, then the last step can be omitted.

The logic of each device is configured using scripts. They are needed in order to teach the device to carry out your invented algorithms. You can assign any reaction to any action. The temperature has risen - the device will turn off the heater. Humidity has fallen and the level in the tank is more than 10% - the device will start watering, if not, it will send you a telegram notification that there is not enough water. These are just a few examples. Scenarios are created by you, and their flexibility will allow you to fulfill your every desire.

## Acknowledgements

- **Artret** ([Telegram: Stari4ok8](https://t.me/Stari4ok8)) - ideas and code for the scenario engine optimization in version 5: scenarios are parsed into an AST once instead of on every event, element IDs are matched by hash, and the event and command queues use ring buffers.
