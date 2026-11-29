# Прошивки занятия 4.1

В готовом комплекте здесь лежат два UF2 для обычной Raspberry Pi Pico (RP2040).

- `411_core1_blink.uf2` нужен для 4.1.3. Ядро 1 меняет состояние штатного LED каждые 500 мс, пока ядро 0 отвечает по USB.
- `411_i2c_spi.uf2` нужен для 4.1.1, 4.1.2, 4.1.4 и 4.1.5. Ядро 1 управляет LED по карте регистров I²C/SPI.

Зажмите BOOTSEL, подключите Pico по USB и скопируйте нужный UF2 на диск RPI-RP2. После перезапуска плата появится как COM-порт.

Комплект `es-student-4.1-ready` публикуется в [GitHub Actions](https://github.com/Maksim-Osipov/es-student/actions/workflows/bus-firmware.yml).
В Git хранятся исходники. Подключение и запуск описаны в [README проекта](../README.md).
