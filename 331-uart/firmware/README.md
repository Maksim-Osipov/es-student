# Готовая прошивка 3.3

В готовом ZIP здесь находятся `331_uart.uf2` и `SHA256SUMS`.
Зажмите BOOTSEL, подключите обычную Raspberry Pi Pico / RP2040 и скопируйте
`331_uart.uf2` на диск RPI-RP2. Плата перезапустится как USB COM-порт.

Прошивка также доступна в артефакте `es-student-3.3-ready` последнего успешного
запуска [сборки 3.3](https://github.com/Maksim-Osipov/es-student/actions/workflows/uart-firmware.yml).
В исходниках Git бинарные файлы исключены по требованиям задания 1.1.4.
Подключение и измерения описаны в [README проекта](../README.md).
