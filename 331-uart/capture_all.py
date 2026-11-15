"""Guided real-board capture for 3.3. Replaces examples with fresh USB logs."""
import argparse
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import subprocess
import sys
import time

from serial.tools import list_ports

ROOT = Path(__file__).resolve().parent
STAGES = {
    "edge": ((1,), "Отключите USB. Соберите GP22 → 1 кОм → GP26; конденсатор 4,7 мкФ от GP26 к AGND (минус к AGND). Подключите USB."),
    "loop": ((2,), "Отключите USB. Установите только UART-перемычку GP0–GP1. Подключите USB."),
    "link": ((3, 4), "Отключите USB. ОБЯЗАТЕЛЬНО снимите GP0–GP1. Установите GP0–GP9 и GP8–GP1. Подключите USB."),
    "scope": ((5,), "Отключите USB. Оставьте GP0–GP9 и GP8–GP1. Снимите RC-цепь с GP26 целиком (особенно конденсатор). Добавьте GP0–GP26. Подключите USB."),
}


def board_required():
    boards = [p for p in list_ports.comports() if (p.vid, p.pid) == (0x2E8A, 0x000A)]
    if not boards:
        raise SystemExit("Pico не найдена. Загрузите 331_uart.uf2 через BOOTSEL и подключите USB-кабель с передачей данных.")
    if len(boards) != 1:
        raise SystemExit("Подключите одну Pico, чтобы скрипты курса выбрали нужную плату.")
    return boards[0]


def metadata(number, board, capacitance):
    # Record the current source of each log, including untouched model examples.
    result = {"description": "Источник текущих логов; examples.meta.json описывает исходную учебную модель", "tasks": {}}
    for n in range(1, 6):
        path = ROOT / ("device-3-3-%d.log" % n)
        text = path.read_text(encoding="utf-8") if path.exists() else ""
        result["tasks"][str(n)] = {"source": "simulation" if "SIMULATED" in text else "unverified"}
    target = ROOT / "captures.meta.json"
    if target.exists():
        previous = json.loads(target.read_text(encoding="utf-8"))
        for n, data in previous.get("tasks", {}).items():
            if n in result["tasks"] and result["tasks"][n]["source"] != "simulation":
                result["tasks"][n] = data
    result["tasks"][str(number)] = {
        "source": "hardware", "captured_at": datetime.now(timezone.utc).isoformat(),
        "port": board.device, "serial": board.serial_number,
    }
    if number == 1:
        result["tasks"]["1"]["capacitance_uf"] = capacitance
    target.write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def capture(number, capacitance):
    board = board_required()
    log = ROOT / ("device-3-3-%d.log" % number)
    command = [sys.executable, "check-3-3-%d.py" % number]
    if number == 1:
        command.append(str(capacitance))
    started = time.time()
    subprocess.run(command, cwd=ROOT, check=True)
    text = log.read_text(encoding="utf-8") if log.exists() else ""
    if not text or log.stat().st_mtime < started - 1 or "SIMULATED" in text:
        raise SystemExit("Новый лог с платы не получен: " + log.name)
    if "project: 331-uart" not in text:
        raise SystemExit("На плате другая прошивка. Загрузите 331_uart.uf2 и повторите этап.")
    if number == 1 and "timeout" in text:
        raise SystemExit("RC-фронт не измерен. Проверьте полярность, ёмкость и схему в README, затем повторите этап edge.")
    metadata(number, board, capacitance)
    print("Получен реальный лог: " + log.name)


def main():
    parser = argparse.ArgumentParser(description="Реальные измерения 3.3 с подсказками по подключению")
    parser.add_argument("--stage", choices=("all", *STAGES), default="all")
    parser.add_argument("--cap", type=lambda x: float(x.replace(",", ".")), default=4.7,
                        help="ёмкость конденсатора в мкФ (2,2–10), по умолчанию 4.7")
    args = parser.parse_args()
    if not math.isfinite(args.cap) or not 2.2 <= args.cap <= 10:
        parser.error("--cap: укажите ёмкость 2,2–10 мкФ")
    board_required()
    print("Закройте COM-терминалы. Переставляйте провода только при отключённом USB.")
    stages = tuple(STAGES) if args.stage == "all" else (args.stage,)
    for stage in stages:
        numbers, prompt = STAGES[stage]
        if stage == "edge":
            prompt = prompt.replace("4,7", "%g" % args.cap)
        input(prompt + " Нажмите Enter после подключения: ")
        time.sleep(2)
        for number in numbers:
            capture(number, args.cap)
    print("Этапы завершены. Проверьте логи и график scope-3-3-5.png; отправьте изменённые результаты в GitHub.")


if __name__ == "__main__":
    main()
