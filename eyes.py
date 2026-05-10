"""Связь с ESP32 «голова» по USB-UART (эмоции, взгляд, сервы).

Протокол — текстовые строки с \\n (115200 baud), как в ardu/sketch/sketch.ino:
  emotion     одна буква: n h s a u y t z l i
  взгляд      L:x,y       (тот же диапазон, что раньше на /look)
  сервы       S:pan,tilt  (0–180)
  покачивание W:on | W:off
  Wi-Fi       WIFI        (на стороне ESP, опционально)

Если порт не открывается, методы становятся no-op — ассистент работает без железа.
"""

from __future__ import annotations

import random
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from typing import Optional

import serial

from config import ESP32_SERIAL_BAUD, ESP32_SERIAL_PORT

VALID_EMOTIONS = {"n", "h", "s", "a", "u", "y", "t", "z", "l", "i"}


class Eyes:
    def __init__(
        self,
        port: Optional[str] = None,
        *,
        baud: Optional[int] = None,
        timeout: float = 0.25,
    ):
        self._port_name = (port if port is not None else ESP32_SERIAL_PORT).strip()
        self._baud = int(baud if baud is not None else ESP32_SERIAL_BAUD)
        self._timeout = timeout
        self._ser: Optional[serial.Serial] = None
        self._write_lock = threading.Lock()
        self._pool = ThreadPoolExecutor(max_workers=4, thread_name_prefix="eyes-serial")
        self._dozing_stop = threading.Event()
        self._dozing_thread: Optional[threading.Thread] = None
        self._state_lock = threading.Lock()
        self._connected = self._probe()

    def _probe(self) -> bool:
        if not self._port_name:
            print("⚠️  ESP32 serial: задай порт (ESP32_SERIAL_PORT или Eyes(port=…))")
            return False
        try:
            self._ser = serial.Serial(self._port_name, self._baud, timeout=self._timeout)
            print(f"👀 Глаза (ESP32) по Serial: {self._port_name} @ {self._baud}")
            return True
        except Exception as e:
            print(f"⚠️  ESP32 serial не открывается ({self._port_name}): {e}")
            self._ser = None
            return False

    @property
    def connected(self) -> bool:
        return self._connected

    def _run_line(self, line: str) -> None:
        if not self._ser or not self._ser.is_open:
            return
        start = time.monotonic()
        try:
            with self._write_lock:
                self._ser.write((line + "\n").encode("utf-8"))
                self._ser.flush()
            with self._state_lock:
                self._connected = True
            elapsed = time.monotonic() - start
            if len(line) == 1 and line in VALID_EMOTIONS and elapsed > 0.25:
                print(f"⚠️  Медленная запись в Serial ({elapsed:.2f}s)")
        except Exception as e:
            with self._state_lock:
                self._connected = False
            if not line.startswith("L:"):
                print(f"⚠️  Ошибка Serial ESP32 ({line[:32]}…): {e}")

    def _submit_fire_and_forget(self, line: str) -> None:
        self._pool.submit(self._run_line, line)

    def _submit_blocking(self, line: str, wait_timeout: float) -> None:
        fut = self._pool.submit(self._run_line, line)
        fut.result(timeout=wait_timeout)

    def set_emotion(self, emo: str) -> None:
        if emo not in VALID_EMOTIONS:
            emo = "n"
        self.stop_dozing()
        self._submit_fire_and_forget(emo)

    def look_at(self, x: int, y: int) -> None:
        x = max(30, min(98, x))
        y = max(22, min(42, y))
        self._submit_fire_and_forget(f"L:{x},{y}")

    def servo(self, pan: int, tilt: int) -> None:
        pan = max(0, min(180, int(pan)))
        tilt = max(0, min(180, int(tilt)))
        self._run_line(f"S:{pan},{tilt}")

    def servo_wobble(self, on: bool) -> None:
        self._submit_fire_and_forget(f"W:{'on' if on else 'off'}")

    # --- Дремота при ожидании wake word ---------------------------------

    def start_dozing(
        self,
        initial_awake: float = 10.0,
        sleep_span=(7.0, 14.0),
        peek_span=(0.8, 2.0),
    ) -> None:
        self.stop_dozing()
        if not self.connected:
            return
        self._dozing_stop.clear()
        self._dozing_thread = threading.Thread(
            target=self._doze_loop,
            args=(initial_awake, sleep_span, peek_span),
            daemon=True,
        )
        self._dozing_thread.start()

    def stop_dozing(self) -> None:
        if self._dozing_thread and self._dozing_thread.is_alive():
            self._dozing_stop.set()
            self._dozing_thread.join(timeout=0.05)
        self._dozing_thread = None

    def _doze_loop(self, initial_awake, sleep_span, peek_span) -> None:
        wait_s = 25.0
        self._submit_blocking("n", wait_timeout=wait_s)
        if self._dozing_stop.wait(initial_awake):
            return
        self._submit_blocking("z", wait_timeout=wait_s)
        while not self._dozing_stop.is_set():
            sleep_dur = random.uniform(*sleep_span)
            if self._dozing_stop.wait(sleep_dur):
                return
            self._submit_blocking("n", wait_timeout=wait_s)
            peek_dur = random.uniform(*peek_span)
            if self._dozing_stop.wait(peek_dur):
                return
            self._submit_blocking("z", wait_timeout=wait_s)

    def close(self) -> None:
        self.stop_dozing()
        self._pool.shutdown(wait=True, cancel_futures=False)
        try:
            if self._ser and self._ser.is_open:
                self._ser.close()
        finally:
            self._ser = None
