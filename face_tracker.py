"""Трекинг лица: MJPEG → MediaPipe → сервы + зрачки."""

from __future__ import annotations

import math
import socket
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from typing import Callable, Optional

import cv2
import numpy as np

from config import ESP32_CAM_STREAM_URL
from eyes import Eyes
from face_detector_mp import create_face_detector, largest_face_xywh
from mediapipe.tasks.python import vision

# ---------------------------------------------------------------------------
# HTTP-превью последнего найденного лица
# ---------------------------------------------------------------------------
SNAPSHOT_PORT = 5050

# ---------------------------------------------------------------------------
# Настройки камеры / детектора
# ---------------------------------------------------------------------------
DETECTOR_RANGE_MODE = 1  # 0=вблизи, 1=вдали (full range)
DETECTION_CONFIDENCE = 0.4  # порог уверенности

# ---------------------------------------------------------------------------
# Сканирование (режим search) — змейка
# ---------------------------------------------------------------------------
PAN_MIN = 0
PAN_MAX = 180
PAN_STEP = 40
TILT_MIN = 30
TILT_MAX = 90
TILT_STEP = 20
SCAN_DWELL = 1

# сколько кадров подряд с лицом нужно, чтобы считать его найденным
STABLE_FRAMES_TO_LOCK = 2

# ---------------------------------------------------------------------------
# Отслеживание (режим track)
# ---------------------------------------------------------------------------
LOST_HOLD_SEC        = 10.0   # сколько ждём без детекта перед возвратом в search
STABLE_FRAMES_TRACK  = 2      # буфер стабильности перед движением серв

PAN_GAIN   = 20.0    # усиление ошибки по горизонтали → угол серво
TILT_GAIN  = 14.0
PAN_SIGN   = 1.0     # +1 / -1 в зависимости от монтажа камеры
TILT_SIGN  = 1.0
SMOOTH     = 0.40    # коэффициент экспоненциального сглаживания (0..1)
DEADBAND   = 0.1    # нормированная зона нечувствительности (±5% кадра)
SERVO_MIN_INTERVAL   = 0.12   # минимальный интервал отправки серво-команды, с
TRACK_SETTLE_SEC     = 0.5    # пауза перед первым движением серво после входа в track

# ---------------------------------------------------------------------------
# Зрачки
# ---------------------------------------------------------------------------
PUPIL_CENTER_X = 64
PUPIL_CENTER_Y = 32
PUPIL_RANGE_X  = 12
PUPIL_RANGE_Y  = 10
LOOK_INTERVAL  = 0.20   # интервал обновления зрачков, с


# ---------------------------------------------------------------------------
# Вспомогательные функции
# ---------------------------------------------------------------------------

def _clamp(v: float, lo: float, hi: float) -> float:
    return max(lo, min(hi, v))

def _servo_int(v: float) -> int:
    return int(round(_clamp(v, 0.0, 180.0)))

def _deadband(v: float, band: float) -> float:
    if v > band:  return v - band
    if v < -band: return v + band
    return 0.0

def _guess_lan_ip() -> str:
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            s.connect(("8.8.8.8", 80))
            return str(s.getsockname()[0])
        finally:
            s.close()
    except OSError:
        return "127.0.0.1"


# ---------------------------------------------------------------------------
# HTTP-сервер для снимка лица
# ---------------------------------------------------------------------------

class _SnapshotServer:
    """Простой HTTP-сервер: отдаёт последний кадр с найденным лицом."""

    def __init__(self, port: int = SNAPSHOT_PORT) -> None:
        self.port = port
        self._lock = threading.Lock()
        self._jpeg: bytes | None = None
        self._timestamp: float = 0.0
        self._httpd: HTTPServer | None = None
        self._thread: threading.Thread | None = None

    def update(self, frame_bgr: np.ndarray, rect: tuple[int, int, int, int]) -> None:
        """Сохраняем кадр с рамкой вокруг лица."""
        x, y, w, h = rect
        out = frame_bgr.copy()
        cv2.rectangle(out, (x, y), (x + w, y + h), (0, 255, 0), 2)
        ok, buf = cv2.imencode(".jpg", out, [int(cv2.IMWRITE_JPEG_QUALITY), 85])
        if ok:
            with self._lock:
                self._jpeg = buf.tobytes()
                self._timestamp = time.time()

    def _get_jpeg(self) -> bytes | None:
        with self._lock:
            return self._jpeg

    def _build_handler(self) -> type[BaseHTTPRequestHandler]:
        outer = self

        class Handler(BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def log_message(self, fmt: str, *args) -> None:
                pass

            def do_GET(self) -> None:
                path = self.path.split("?", 1)[0].rstrip("/") or "/"
                if path == "/snapshot.jpg":
                    jpg = outer._get_jpeg()
                    if jpg:
                        self.send_response(200)
                        self.send_header("Content-Type", "image/jpeg")
                        self.send_header("Content-Length", str(len(jpg)))
                        self.send_header("Cache-Control", "no-store")
                        self.end_headers()
                        self.wfile.write(jpg)
                    else:
                        self.send_error(404, "No snapshot yet")
                    return

                html = f"""<!DOCTYPE html>
<html><head><meta charset="utf-8"><title>Face Snapshot</title>
<style>body{{margin:0;background:#111;color:#eee;font-family:system-ui;display:flex;flex-direction:column;align-items:center;padding:20px}}
img{{max-width:100%;border:2px solid #333;margin-top:20px}}</style></head>
<body><h2>Последний найденный кадр с лицом</h2>
<img src="/snapshot.jpg?t={time.time()}" alt="snapshot">
<p style="color:#888;margin-top:12px">Обновите страницу для нового снимка</p>
</body></html>"""
                body = html.encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        return Handler

    def start(self) -> None:
        if self._thread and self._thread.is_alive():
            return
        self._thread = threading.Thread(target=self._serve, daemon=True)
        self._thread.start()

    def _serve(self) -> None:
        try:
            self._httpd = HTTPServer(("0.0.0.0", self.port), self._build_handler())
        except OSError as e:
            print(f"⚠️  Snapshot server: порт {self.port} недоступен ({e})")
            return
        lan = _guess_lan_ip()
        print(f"📷 Снимок лица: http://127.0.0.1:{self.port}/  |  LAN http://{lan}:{self.port}/")
        try:
            self._httpd.serve_forever()
        except Exception:
            pass

    def stop(self) -> None:
        if self._httpd:
            try:
                self._httpd.shutdown()
            except Exception:
                pass
            self._httpd = None
        if self._thread and self._thread.is_alive():
            self._thread.join(timeout=2.0)
        self._thread = None


# ---------------------------------------------------------------------------
# Основной класс
# ---------------------------------------------------------------------------

class FaceTracker:
    """
    search  → сканируем пространство серво-моторами.
              При нахождении N стабильных кадров: НЕ двигаем серво,
              переходим в track.

    track   → детектим каждый кадр; серво центрируют лицо;
              зрачки двигаются на on_face_detected.
              Не видим лицо LOST_HOLD_SEC → обратно в search.
    """

    def __init__(
        self,
        eyes: Eyes,
        cam_url: Optional[str] = None,
        on_face_detected: Optional[Callable[[int, int], None]] = None,
        on_face_found:    Optional[Callable[[], None]] = None,
    ) -> None:
        self._eyes = eyes
        self._cam_url = (cam_url or ESP32_CAM_STREAM_URL).strip()
        self.on_face_detected = on_face_detected
        self.on_face_found    = on_face_found

        self._stop   = threading.Event()
        self._thread: Optional[threading.Thread] = None

        self._reset_search_state()
        self._reset_track_state()

        self._mode = "search"   # "search" | "track"
        self._initialized = False

        # для снимка при нахождении лица
        self._last_frame: np.ndarray | None = None
        self._last_rect: tuple[int, int, int, int] | None = None
        self._snapshot_server = _SnapshotServer(SNAPSHOT_PORT)

    # ------------------------------------------------------------------
    # Публичный интерфейс
    # ------------------------------------------------------------------

    def start(self) -> None:
        if self._thread and self._thread.is_alive():
            return
        self._stop.clear()
        self._snapshot_server.start()
        self._thread = threading.Thread(target=self._loop, daemon=True)
        self._thread.start()
        print(f"👁  FaceTracker запущен: {self._cam_url}")

    def stop(self) -> None:
        self._stop.set()
        if self._thread and self._thread.is_alive():
            self._thread.join(timeout=3.0)
        self._thread = None
        self._snapshot_server.stop()
        print("👁  FaceTracker остановлен")

    @property
    def running(self) -> bool:
        return self._thread is not None and self._thread.is_alive()

    # ------------------------------------------------------------------
    # Инициализация состояний
    # ------------------------------------------------------------------

    def _reset_search_state(self) -> None:
        """Сбрасываем всё, что нужно для режима search."""
        self._scan_pan = PAN_MIN
        self._scan_tilt = TILT_MIN
        self._scan_pan_dir = 1        # 1 = вправо, -1 = влево
        self._can_detect_ts = 0.0
        self._found_streak = 0
        self._sent_pan = PAN_MIN      # реальная позиция серво (последняя отправленная)
        self._sent_tilt = TILT_MIN

    def _reset_track_state(self) -> None:
        """Сбрасываем всё, что нужно для режима track."""
        self._track_pan   = float(self._scan_pan if hasattr(self, "_scan_pan") else 90)
        self._track_tilt  = float(self._scan_tilt if hasattr(self, "_scan_tilt") else 90)
        self._track_streak   = 0
        self._last_face_ts   = 0.0
        self._last_servo_ts  = 0.0
        self._last_look_ts   = 0.0
        self._pupil_x = PUPIL_CENTER_X
        self._pupil_y = PUPIL_CENTER_Y

    # ------------------------------------------------------------------
    # Главный цикл
    # ------------------------------------------------------------------

    def _loop(self) -> None:
        detector: Optional[vision.FaceDetector] = None
        cap: Optional[cv2.VideoCapture] = None
        try:
            detector = create_face_detector(
                DETECTOR_RANGE_MODE, min_detection_confidence=DETECTION_CONFIDENCE
            )
        except Exception as e:
            print(f"⚠️  Не удалось создать детектор: {e}")
            return

        try:
            while not self._stop.is_set():
                try:
                    # открываем/переоткрываем поток
                    if cap is None or not cap.isOpened():
                        cap = cv2.VideoCapture(self._cam_url, cv2.CAP_FFMPEG)
                        cap.set(cv2.CAP_PROP_BUFFERSIZE, 1)
                        if not cap.isOpened():
                            self._stop.wait(2.0)
                            continue

                    ok, frame = cap.read()
                    if not ok or frame is None:
                        cap.release(); cap = None
                        self._stop.wait(0.5)
                        continue

                    self._process_frame(frame, detector)

                except Exception as e:
                    print(f"⚠️  face_tracker loop: {e}")
                    if cap: cap.release(); cap = None
                    self._stop.wait(2.0)
        finally:
            if cap:      cap.release()
            if detector: detector.close()

    # ------------------------------------------------------------------
    # Обработка одного кадра
    # ------------------------------------------------------------------

    def _process_frame(self, frame: np.ndarray, detector: vision.FaceDetector) -> None:
        now = time.monotonic()

        # первый кадр — начинаем сканирование
        if not self._initialized:
            self._initialized = True
            self._enter_search(now)

        # детектим всегда (и в search, и в track)
        run_det = True

        rect = largest_face_xywh(frame, detector) if run_det else None
        has_face = rect is not None

        nx, ny = 0.0, 0.0
        if has_face:
            x, y, w, h = rect
            fh, fw = frame.shape[:2]
            cx = x + w / 2
            cy = y + h / 2
            nx = _clamp((cx - fw / 2) / (fw / 2) * 2.2, -1.0, 1.0)
            ny = _clamp((cy - fh / 2) / (fh / 2) * 2.2, -1.0, 1.0)
            # обновляем зрачки
            self._pupil_x = int(PUPIL_CENTER_X - nx * PUPIL_RANGE_X)
            self._pupil_y = int(PUPIL_CENTER_Y + ny * PUPIL_RANGE_Y)
            self._last_face_ts = now
            # сохраняем кадр и координаты для снимка
            self._last_frame = frame
            self._last_rect = rect

        if self._mode == "search":
            self._step_search(now, has_face, nx, ny)
        else:
            self._step_track(now, has_face, nx, ny)

    # ------------------------------------------------------------------
    # Режим search
    # ------------------------------------------------------------------

    def _enter_search(self, now: float) -> None:
        import time as _time
        ts = int(_time.time() * 1000) % 100000
        print(f"🔍 [t={ts}] Режим: поиск лица")
        self._mode = "search"
        self._eyes.servo_wobble(False)
        self._eyes.look_at(PUPIL_CENTER_X, PUPIL_CENTER_Y)
        self._reset_search_state()
        self._do_scan_step(now)

    def _do_scan_step(self, now: float) -> None:
        """Змейка: идём по pan, на краю сдвигаемся по tilt."""
        import time as _time
        ts = int(_time.time() * 1000) % 100000
        # сохраняем и отправляем текущую позицию
        self._sent_pan = self._scan_pan
        self._sent_tilt = self._scan_tilt
        print(f"↻ [t={ts}] скан SEND pan={self._scan_pan} tilt={self._scan_tilt}")
        self._eyes.servo(self._scan_pan, self._scan_tilt)
        self._can_detect_ts = now + SCAN_DWELL
        self._found_streak = 0

        # вычисляем следующую позицию
        next_pan = self._scan_pan + self._scan_pan_dir * PAN_STEP

        if next_pan > PAN_MAX:
            # дошли до правого края — сдвиг вниз, разворот
            self._scan_pan = PAN_MAX
            self._scan_tilt += TILT_STEP
            self._scan_pan_dir = -1
            if self._scan_tilt > TILT_MAX:
                self._scan_tilt = TILT_MIN  # начинаем сверху
        elif next_pan < PAN_MIN:
            # дошли до левого края — сдвиг вниз, разворот
            self._scan_pan = PAN_MIN
            self._scan_tilt += TILT_STEP
            self._scan_pan_dir = 1
            if self._scan_tilt > TILT_MAX:
                self._scan_tilt = TILT_MIN
        else:
            self._scan_pan = next_pan

    def _step_search(self, now: float, has_face: bool, nx: float, ny: float) -> None:
        # ждём пока серво доедет
        if now < self._can_detect_ts:
            return

        # проверяем лицо
        if has_face:
            self._found_streak += 1
            if self._found_streak >= STABLE_FRAMES_TO_LOCK:
                print("✅ Лицо найдено!")
                self._enter_track(now)
                return
        else:
            self._found_streak = 0
            self._do_scan_step(now)

    # ------------------------------------------------------------------
    # Режим track
    # ------------------------------------------------------------------

    def _enter_track(self, now: float) -> None:
        import time as _time
        ts = int(_time.time() * 1000) % 100000
        print(f"✅ [t={ts}] Лицо найдено — режим: отслеживание | sent_pan={self._sent_pan} sent_tilt={self._sent_tilt}")
        self._mode = "track"
        # берём РЕАЛЬНУЮ позицию серво (последнюю отправленную) как базу для track
        self._track_pan   = self._sent_pan
        self._track_tilt  = self._sent_tilt
        self._track_streak   = 0          # накапливаем стабильность заново
        self._last_face_ts   = now
        self._last_servo_ts  = now + TRACK_SETTLE_SEC  # блокируем серво на паузу после входа
        self._last_look_ts   = 0.0
        self._eyes.servo_wobble(True)

        # сохраняем снимок для HTTP-превью
        if self._last_frame is not None and self._last_rect is not None:
            self._snapshot_server.update(self._last_frame, self._last_rect)

        if self.on_face_found:
            fn = self.on_face_found
            def _run() -> None:
                print(f"🎤 [t={int(_time.time()*1000)%100000}] on_face_found START")
                try:    fn()
                except Exception as e: print(f"⚠️  on_face_found: {e}")
                print(f"🎤 [t={int(_time.time()*1000)%100000}] on_face_found END")
            threading.Thread(target=_run, daemon=True).start()

    def _step_track(self, now: float, has_face: bool, nx: float, ny: float) -> None:
        if has_face:
            self._track_streak += 1
        else:
            self._track_streak = 0

        # потеряли надолго — уходим в search
        if not has_face and (now - self._last_face_ts) >= LOST_HOLD_SEC:
            import time as _time
            ts = int(_time.time() * 1000) % 100000
            print(f"🔍 [t={ts}] Лицо потеряно — возвращаюсь в поиск")
            self._enter_search(now)
            return

        # центрируем серво только при стабильном детекте
        if self._track_streak >= STABLE_FRAMES_TRACK and has_face:
            self._update_servo(nx, ny, now)

        # обновляем зрачки
        if now - self._last_look_ts >= LOOK_INTERVAL:
            self._last_look_ts = now
            if self.on_face_detected:
                self.on_face_detected(self._pupil_x, self._pupil_y)
            else:
                self._eyes.look_at(self._pupil_x, self._pupil_y)

    def _update_servo(self, nx: float, ny: float, now: float) -> None:
        if now - self._last_servo_ts < SERVO_MIN_INTERVAL:
            return
        self._last_servo_ts = now

        err_x = _deadband(nx, DEADBAND)
        err_y = _deadband(ny, DEADBAND)

        target_pan  = self._track_pan  - err_x * PAN_GAIN  * PAN_SIGN
        target_tilt = self._track_tilt + err_y * TILT_GAIN * TILT_SIGN

        target_pan  = _clamp(target_pan,  0.0, 180.0)
        target_tilt = _clamp(target_tilt, 0.0, 180.0)

        # экспоненциальное сглаживание
        self._track_pan  += SMOOTH * (target_pan  - self._track_pan)
        self._track_tilt += SMOOTH * (target_tilt - self._track_tilt)

        import time as _time
        ts = int(_time.time() * 1000) % 100000
        pan_i = _servo_int(self._track_pan)
        tilt_i = _servo_int(self._track_tilt)
        print(f"🎯 [t={ts}] track SEND pan={pan_i} tilt={tilt_i} (target={target_pan:.1f} err_x={err_x:.3f})")
        self._eyes.servo(pan_i, tilt_i)


# ---------------------------------------------------------------------------
if __name__ == "__main__":
    t = FaceTracker(eyes=Eyes())
    t.start()
    try:
        while True:
            time.sleep(1)
    except KeyboardInterrupt:
        t.stop()