"""Детект лица через MediaPipe Tasks (FaceDetector). Модели — ~/.cache/voice/."""

from __future__ import annotations

import pathlib
import urllib.request
import cv2
import mediapipe as mp
import numpy as np
from mediapipe.tasks import python as mp_tasks_python
from mediapipe.tasks.python import vision

_CACHE = pathlib.Path.home() / ".cache" / "voice"

_MODEL_SHORT = (
    "blaze_face_short_range.tflite",
    "https://storage.googleapis.com/mediapipe-models/face_detector/"
    "blaze_face_short_range/float16/latest/blaze_face_short_range.tflite",
)
_MODEL_FULL = (
    "blaze_face_full_range.tflite",
    "https://storage.googleapis.com/mediapipe-models/face_detector/"
    "blaze_face_full_range/float16/latest/blaze_face_full_range.tflite",
)


def ensure_face_model(range_mode: int = 0) -> pathlib.Path:
    _CACHE.mkdir(parents=True, exist_ok=True)
    name, url = _MODEL_FULL if range_mode == 1 else _MODEL_SHORT
    path = _CACHE / name
    if not path.exists():
        print(f"[face_detector] качаю модель {name} …")
        urllib.request.urlretrieve(url, path)
        print(f"[face_detector] модель сохранена: {path}")
    return path


def create_face_detector(
    range_mode: int = 0,
    *,
    min_detection_confidence: float = 0.5,
    min_suppression_threshold: float = 0.3,
) -> vision.FaceDetector:
    range_mode = max(0, min(1, int(range_mode)))
    model_path = ensure_face_model(range_mode)
    options = vision.FaceDetectorOptions(
        base_options=mp_tasks_python.BaseOptions(model_asset_path=str(model_path)),
        running_mode=vision.RunningMode.IMAGE,
        min_detection_confidence=min_detection_confidence,
        min_suppression_threshold=min_suppression_threshold,
    )
    return vision.FaceDetector.create_from_options(options)


def run_face_detection(frame_bgr: np.ndarray, detector: vision.FaceDetector):
    rgb = cv2.cvtColor(frame_bgr, cv2.COLOR_BGR2RGB)
    rgb = np.ascontiguousarray(rgb)
    mp_image = mp.Image(image_format=mp.ImageFormat.SRGB, data=rgb)
    return detector.detect(mp_image)


def largest_face_xywh(
    frame_bgr: np.ndarray, detector: vision.FaceDetector
) -> tuple[int, int, int, int] | None:
    result = run_face_detection(frame_bgr, detector)
    if not result.detections:
        return None
    best: tuple[int, int, int, int] | None = None
    best_area = 0
    for det in result.detections:
        b = det.bounding_box
        w, h = int(b.width), int(b.height)
        if w <= 0 or h <= 0:
            continue
        area = w * h
        if area > best_area:
            best_area = area
            best = (int(b.origin_x), int(b.origin_y), w, h)
    return best
