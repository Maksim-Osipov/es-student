# Рекордер: запускает поток прибора, принимает двоичные кадры, считает пропуски
# по номерам и пишет итог в лог. С ключом --wav сохраняет запись в файл WAV.
#
#   python rec_audio.py --seconds 5                          поток, итог в stream.log
#   python rec_audio.py --seconds 3 --wav recording.wav      запись, итог в recording.log
#   python rec_audio.py --seconds 3 --wav recording-8bit.wav --bits 8
#   python rec_audio.py --wav melody.wav --melody            мелодия с GP20 на GP26

import argparse
import json
import math
from pathlib import Path
import struct
import tempfile
import time
import wave
from datetime import datetime

import serial
from serial.tools import list_ports

VENDOR_ID = 0x2E8A
PRODUCT_ID = 0x000A

PROJECT = "321-audio-recorder"
SAMPLE_RATE = 44100

# заголовок кадра: синхрослово a5 5a, номер, число отсчётов, всё младшим байтом вперёд
SYNC_WORD = b"\xa5\x5a"
HEADER = struct.Struct("<HHH")

# смещение сигнала считается по первым 0,1 с записи
BIAS_SAMPLES = SAMPLE_RATE // 10

# Припев песни «Трава у дома», музыка В. Мигули, слова А. Поперечного.
# Ноты по изданию с аккомпанементом, перенесены из соль минора в ля минор.
# Каждая нота — имя и длительность в долях такта на 4/4, None — пауза.
MELODY_BPM = 126
MELODY = [
    ("E5", 0.5), ("F5", 1), ("D5", 0.5), ("E5", 1), ("E5", 0.5), ("F5", 1),
    ("D5", 1), ("E5", 1.5), ("C5", 1), ("B4", 1.5), ("D5", 4.5), (None, 2),
    ("E5", 0.5), ("F5", 1), ("D5", 0.5), ("E5", 1), ("C5", 0.5), ("D5", 1.25),
    ("B4", 0.25), ("B4", 2), ("G#4", 0.5), ("F4", 0.5), ("E4", 2), (None, 2),
    ("E5", 0.5), ("F5", 1), ("D5", 0.5), ("E5", 1), ("E5", 0.5), ("F5", 1),
    ("D5", 1), ("E5", 1.5), ("C5", 1), ("B4", 1.5), ("D5", 4.5), (None, 1.5),
    ("E4", 0.5), ("D5", 0.5), ("C5", 0.5), ("C5", 0.5), ("B4", 0.5),
    ("D5", 0.5), ("C5", 0.5), ("B4", 0.5), ("A4", 0.5), ("A4", 3),
]

# частоты нот в герцах, округлённые до целых
NOTE_HZ = {
    "E4": 330, "F4": 349, "G#4": 415, "A4": 440, "B4": 494,
    "C5": 523, "D5": 587, "E5": 659, "F5": 698,
}

# тишина перед каждой нотой, чтобы соседние одинаковые ноты не слились, с
NOTE_GAP_S = 0.04

# мелодия начинается и заканчивается с запасом от краёв записи, с
MELODY_MARGIN_S = 0.5


def find_board():
    for port in list_ports.comports():
        if port.vid == VENDOR_ID and port.pid == PRODUCT_ID:
            return port
    return None


def read_line_until(port, prefix, timeout_s):
    """Читает строки ответа, пока не встретит строку с началом prefix."""
    deadline = time.monotonic() + timeout_s
    text = b""
    while time.monotonic() < deadline:
        text += port.read(256)
        while b"\n" in text:
            line, text = text.split(b"\n", 1)
            line = line.decode("ascii", "replace").strip()
            if line.startswith(prefix):
                return line, text
    return None, text


class SampleStore:
    """Raw samples on disk: RAM use is bounded even for a long recording."""

    def __init__(self, bits):
        if bits not in (8, 16):
            raise ValueError("bits must be 8 or 16")
        self.file = tempfile.TemporaryFile()
        self.width = 2 if bits == 16 else 1
        self.code = "H" if bits == 16 else "B"
        self.count = self.total = 0
        self.minimum = self.maximum = None

    def extend(self, values):
        if not values:
            return
        self.file.seek(0, 2)
        self.file.write(struct.pack("<%d%s" % (len(values), self.code), *values))
        self.minimum = min(values) if self.minimum is None else min(self.minimum, min(values))
        self.maximum = max(values) if self.maximum is None else max(self.maximum, max(values))
        self.total += sum(values)
        self.count += len(values)

    def __len__(self):
        return self.count

    def __getitem__(self, key):
        if isinstance(key, int):
            index = key if key >= 0 else self.count + key
            if not 0 <= index < self.count:
                raise IndexError(key)
            return self[index:index + 1][0]
        start, stop, step = key.indices(self.count)
        if step != 1:
            raise ValueError("only contiguous sample slices are supported")
        self.file.seek(start * self.width)
        data = self.file.read(max(0, stop - start) * self.width)
        return struct.unpack("<%d%s" % (len(data) // self.width, self.code), data)

    def chunks(self, size=8192):
        for i in range(0, self.count, size):
            yield self[i:i + size]

    def __iter__(self):
        for values in self.chunks():
            yield from values

    def close(self):
        self.file.close()


class Receiver:
    """Собирает кадры из потока байтов и считает пропуски по номерам."""

    def __init__(self, bits):
        self.bits = bits
        self.sample_bytes = 2 if bits == 16 else 1
        self.expected = 1024 // self.sample_bytes
        self.buffer = bytearray()
        self.last_number = None
        self.frames = 0
        self.lost = 0
        self.skipped = 0
        self.samples = SampleStore(bits)

    def feed(self, data):
        self.buffer += data
        while True:
            start = self.buffer.find(SYNC_WORD)
            if start < 0:
                # последний байт может оказаться началом синхрослова
                keep = 1 if self.buffer.endswith(SYNC_WORD[:1]) else 0
                self.skipped += len(self.buffer) - keep
                del self.buffer[:len(self.buffer) - keep]
                return
            if start > 0:
                self.skipped += start
                del self.buffer[:start]
            if len(self.buffer) < HEADER.size:
                return
            sync_word, number, count = HEADER.unpack_from(self.buffer)
            # синхрослово встретилось внутри данных: число отсчётов не то, ищем дальше
            if count != self.expected:
                self.skipped += 1
                del self.buffer[:1]
                continue
            size = HEADER.size + count * self.sample_bytes
            if len(self.buffer) < size:
                return
            layout = "<%dH" % count if self.bits == 16 else "<%dB" % count
            self.samples.extend(struct.unpack_from(layout, self.buffer, HEADER.size))
            if self.last_number is not None:
                self.lost += (number - self.last_number - 1) & 0xFFFF
            self.last_number = number
            self.frames += 1
            del self.buffer[:size]


def melody_events():
    """Моменты от начала мелодии, в которые прибору нужно сменить тон."""
    beat_s = 60 / MELODY_BPM
    events = []
    t = 0
    for note, beats in MELODY:
        if note is not None:
            events.append((t, 0))
            events.append((t + NOTE_GAP_S, NOTE_HZ[note]))
        t += beats * beat_s
    events.append((t, 0))
    return events, t


def record(board, seconds, bits, melody):
    exchange = []
    events = []
    if melody:
        events, duration = melody_events()
        events = [(MELODY_MARGIN_S + t, hz) for t, hz in events]
        seconds = duration + 2 * MELODY_MARGIN_S
    receiver = Receiver(bits)
    elapsed = 0.0
    try:
        with serial.Serial(board.device, baudrate=115200, timeout=0.01, write_timeout=1) as port:
            time.sleep(0.2)
            port.write(b"stream_stop\r")
            time.sleep(0.1)
            port.reset_input_buffer()
            command = "stream_start" if bits == 16 else "stream_start 8"
            try:
                port.write((command + "\r").encode("ascii"))
                exchange.append(("-->", command))
                answer, rest = read_line_until(port, "stream:", 2)
                if answer != "stream: started, 44100 Hz, %d bit" % bits:
                    raise RuntimeError("Прибор не запустил поток: " + str(answer))
                exchange.append(("<--", answer))
                receiver.feed(rest)
                started = time.monotonic()
                tones = 0
                try:
                    while time.monotonic() - started < seconds:
                        receiver.feed(port.read(max(1, min(65536, port.in_waiting))))
                        while events and time.monotonic() - started >= events[0][0]:
                            hz = events.pop(0)[1]
                            port.write(("generate_tone %d\r" % hz).encode("ascii"))
                            tones += 1
                            if hz == 0 and events:
                                gap_end = time.monotonic() - started + NOTE_GAP_S
                                events[0] = (max(events[0][0], gap_end), events[0][1])
                except KeyboardInterrupt:
                    print("Запись прервана; сохраняю принятые отсчёты")
                elapsed = time.monotonic() - started
                if melody:
                    exchange.append(("-->", "generate_tone: %d команд, мелодия %.1f с" % (tones, seconds)))
            finally:
                try:
                    if melody:
                        port.write(b"generate_tone 0\r")
                finally:
                    port.write(b"stream_stop\r")
                    exchange.append(("-->", "stream_stop"))
                tail = b""
                answer = None
                deadline = time.monotonic() + 2
                while time.monotonic() < deadline and answer is None:
                    data = port.read(4096)
                    tail = (tail + data)[-65536:]
                    receiver.feed(data)
                    answer, _ = read_line_until_bytes(tail, "stream: stopped")
                exchange.append(("<--", answer or "нет ответа"))
    except BaseException:
        receiver.samples.close()
        raise
    return receiver, exchange, elapsed


def read_line_until_bytes(data, prefix):
    start = data.find(prefix.encode("ascii"))
    if start < 0:
        return None, data
    end = data.find(b"\n", start)
    if end < 0:
        return None, data
    line = data[start:end]
    return line.decode("ascii", "replace").strip(), data


def remove_dc(samples):
    """Убирает постоянную составляющую: у мелодии она меняется от ноты к паузе."""
    out = []
    prev_x = samples[0] if samples else 0
    y = 0.0
    for x in samples:
        # фильтр верхних частот первого порядка, срез около 35 Гц
        y = x - prev_x + 0.995 * y
        prev_x = x
        out.append(y)
    return out


def save_wav(path, samples, bits, melody):
    if not len(samples):
        raise ValueError("Нет отсчётов для WAV")
    first = samples[:min(len(samples), BIAS_SAMPLES)]
    bias = 0.0 if melody else sum(first) / len(first)
    chunks = samples.chunks() if isinstance(samples, SampleStore) else (
        samples[i:i + 8192] for i in range(0, len(samples), 8192))
    previous, filtered = samples[0], 0.0
    with wave.open(str(path), "wb") as wav:
        wav.setnchannels(1)
        wav.setframerate(SAMPLE_RATE)
        if bits == 16:
            wav.setsampwidth(2)
        else:
            wav.setsampwidth(1)
        for chunk in chunks:
            values = []
            for raw in chunk:
                if melody:
                    filtered = raw - previous + 0.995 * filtered
                    previous = raw
                    value = filtered / 4
                else:
                    value = raw - bias
                if bits == 16:
                    values.append(max(-32768, min(32767, round(value * 16))))
                else:
                    values.append(max(0, min(255, round(value) + 128)))
            wav.writeframesraw(struct.pack("<%dh" % len(values), *values) if bits == 16 else bytes(values))
    return bias


def write_log(path, board, task, exchange, receiver, elapsed, wav_path, bias, source="hardware"):
    samples = receiver.samples
    with open(path, "w", encoding="utf-8") as log:
        log.write("источник: " + ("учебная модель, без платы и физических измерений" if source == "simulation" else "запись с платы по USB") + "\n")
        log.write("задание: " + task + "\n")
        log.write("проект: " + PROJECT + "\n")
        log.write("устройство: %04x:%04x\n" % (board.vid, board.pid))
        log.write("серийный номер: " + str(board.serial_number) + "\n")
        log.write("порт: " + board.device + "\n")
        log.write("начало: " + datetime.now().isoformat(timespec="seconds") + "\n")
        for direction, text in exchange[:2]:
            log.write("%s %s\n" % (direction, text))
        log.write("принято: кадров %d, отсчётов %d, пропущено кадров %d, байтов вне кадров %d\n"
                  % (receiver.frames, len(samples), receiver.lost, receiver.skipped))
        log.write("скорость: %.0f отсчётов в секунду за %.2f с\n" % (len(samples) / max(elapsed, 1e-9), elapsed))
        if samples:
            log.write("отсчёты: наименьший %d, наибольший %d, средний %.1f\n"
                      % (samples.minimum, samples.maximum, samples.total / len(samples)))
        if wav_path:
            log.write("файл: %s, %d бит, %d Гц, %.2f с, смещение %.1f\n"
                      % (wav_path, receiver.bits, SAMPLE_RATE, len(samples) / SAMPLE_RATE, bias))
        for direction, text in exchange[2:]:
            log.write("%s %s\n" % (direction, text))


def main():
    parser = argparse.ArgumentParser(description="Рекордер звука на Raspberry Pi Pico")
    parser.add_argument("--seconds", type=float, default=5, help="длительность записи, с")
    parser.add_argument("--wav", help="сохранить WAV")
    parser.add_argument("--bits", type=int, choices=(8, 16), default=16)
    parser.add_argument("--port", help="COM-порт вместо автоматического поиска")
    parser.add_argument("--melody", action="store_true", help="испытательная мелодия, перемычка GP20–GP26")
    args = parser.parse_args()
    if not math.isfinite(args.seconds) or args.seconds <= 0:
        parser.error("seconds должно быть положительным конечным числом")
    if args.melody and not args.wav:
        parser.error("для мелодии укажите --wav melody.wav")
    board = find_board()
    if args.port:
        board = next((p for p in list_ports.comports() if p.device == args.port), None)
    if board is None:
        parser.exit(1, "Плата не найдена. Подключите Pico с прошивкой 321-audio-recorder.\n")
    receiver, exchange, elapsed = record(board, args.seconds, args.bits, args.melody)
    try:
        bias = save_wav(args.wav, receiver.samples, args.bits, args.melody) if args.wav else None
        log_path = str(Path(args.wav).with_suffix(".log")) if args.wav else "stream.log"
        task = "3.2.5" if args.melody else ("3.2.7д" if args.bits == 8 else "3.2.7") if args.wav else "3.2.4"
        write_log(log_path, board, task, exchange, receiver, elapsed, args.wav, bias)
        meta_path = Path(args.wav or "stream.log").with_suffix(".meta.json")
        meta_path.write_text(json.dumps({"source": "hardware", "description": "Запись с платы по USB"},
                                       ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print("Кадров %d, отсчётов %d, пропущено %d" % (receiver.frames, len(receiver.samples), receiver.lost))
        print("Итог записан в " + log_path)
        if not receiver.frames or receiver.lost or not any("0 overruns" in text for _, text in exchange):
            parser.exit(1, "Запись неполная: проверьте лог и подключение.\n")
    finally:
        receiver.samples.close()


if __name__ == "__main__":
    main()
