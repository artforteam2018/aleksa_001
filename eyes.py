"""Связь с ESP32 по USB-UART: только эмоции (одна буква + \\n, 115200 baud)."""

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
        self._io_lock = threading.Lock()
        self._pool = ThreadPoolExecutor(max_workers=2, thread_name_prefix="eyes-serial")
        self._dozing_stop = threading.Event()
        self._dozing_thread: Optional[threading.Thread] = None
        self._state_lock = threading.Lock()
        self._connected = self._probe()

    def _probe(self) -> bool:
        if not self._port_name:
            print("⚠️  ESP32 serial: задай ESP32_SERIAL_PORT в .env")
            return False
        try:
            self._ser = serial.Serial(self._port_name, self._baud, timeout=self._timeout)
            print(f"👀 Глаза (ESP32) Serial: {self._port_name} @ {self._baud}")
            return True
        except Exception as e:
            print(f"⚠️  ESP32 serial ({self._port_name}): {e}")
            self._ser = None
            return False

    @property
    def connected(self) -> bool:
        return self._connected

    def _run_line(self, line: str) -> None:
        if not self._ser or not self._ser.is_open:
            return
        try:
            with self._io_lock:
                self._ser.write((line + "\n").encode("utf-8"))
                self._ser.flush()
            with self._state_lock:
                self._connected = True
        except Exception as e:
            with self._state_lock:
                self._connected = False
            print(f"⚠️  Ошибка Serial ESP32 ({line}): {e}")

    def _submit(self, line: str) -> None:
        self._pool.submit(self._run_line, line)

    def _submit_blocking(self, line: str, wait_timeout: float) -> None:
        fut = self._pool.submit(self._run_line, line)
        fut.result(timeout=wait_timeout)

    def set_emotion(self, emo: str) -> None:
        if emo not in VALID_EMOTIONS:
            emo = "n"
        self.stop_dozing()
        self._submit(emo)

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
            if self._dozing_stop.wait(random.uniform(*sleep_span)):
                return
            self._submit_blocking("n", wait_timeout=wait_s)
            if self._dozing_stop.wait(random.uniform(*peek_span)):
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
