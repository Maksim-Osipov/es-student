"""Последовательно запустить проверки 4.1 на Pico."""
import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parent


def capture(number, args):
    command = [sys.executable, str(ROOT / f"check-4-1-{number}.py")]
    if args.port:
        command += ["--port", args.port]
    if number in (1, 4, 5):
        command += ["--address", args.address]
    if number == 2 and args.without_sensor:
        command.append("--without-sensor")

    # Keep the previous log if the course probe fails partway through.
    with TemporaryDirectory(dir=ROOT) as staging:
        result = subprocess.run(command, cwd=staging, check=False)
        if result.returncode:
            raise SystemExit(result.returncode)
        if number != 3:
            filename = f"device-4-1-{number}.log"
            temp_log = Path(staging) / filename
            text = temp_log.read_text(encoding="utf-8")
            temp_log.write_text("источник: измерение на плате по USB\n" + text,
                                encoding="utf-8", newline="\n")
            temp_log.replace(ROOT / filename)


def ready(message):
    input(message + "\nНажмите Enter, когда всё подключено. ")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--address", choices=("0x76", "0x77"), default="0x76")
    parser.add_argument("--port", help="COM-порт ведущей Pico")
    parser.add_argument("--without-sensor", action="store_true",
                        help="оставить четырёхконтактный BME280 на I²C и проверить SPI со свободным MISO")
    parser.add_argument("--stage", type=int, choices=range(1, 6),
                        help="запустить одну нумерованную проверку при уже собранной схеме")
    args = parser.parse_args()
    if args.stage:
        capture(args.stage, args)
        return

    ready("4.1.3. Загрузите 411_core1_blink.uf2. Проверьте, что LED меняет состояние каждые полсекунды. Закройте COM-терминал.")
    capture(3, args)
    ready("4.1.1. Загрузите 411_i2c_spi.uf2. При снятом питании подключите BME280 к I²C по схеме в README и включите Pico.")
    capture(1, args)
    if args.without_sensor:
        ready("4.1.2. Оставьте BME280 на I²C. GP4 должен быть свободен.")
    else:
        ready("4.1.2. Отключите USB. Подключите шестиконтактный BME280 к SPI вместо I²C по README и снова включите Pico.")
    capture(2, args)
    ready("4.1.4. Отключите USB. Верните BME280 на I²C. Добавьте GP8–GP6 и GP9–GP7, затем включите Pico.")
    capture(4, args)
    ready("4.1.5. Отключите USB. Оставьте I²C. Добавьте GP2–GP10, GP3–GP12, GP4–GP11 и GP5–GP13, затем включите Pico.")
    capture(5, args)
    print("Проверки завершены. В папке проекта сохранены логи с платы для 4.1.1, 4.1.2, 4.1.4 и 4.1.5.")


if __name__ == "__main__":
    main()
