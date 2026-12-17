"""Сервер голоса Chatterbox Multilingual (Resemble AI, MIT) для ZAVIRIA.

  GET  /health                 -> 200 "ok", когда модель загружена
  POST /tts  {"text", "rate"}  -> звук: float32, моно, little-endian; частота — в заголовке X-Sample-Rate

Голос повторяет образец Ави (models\\espeech\\avi.wav), язык — русский.
"""
import argparse
import builtins
import json
import os
import re
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

# Ключ этого запуска ZAVIRIA (переменная окружения от программы): без него сервер не отвечает —
# другие программы на компьютере не могут пользоваться голосом/переводом/распознаванием в обход Ави
import hmac as _hmac
import os as _zos
_ZAVIRIA_TOKEN = _zos.environ.get("ZAVIRIA_TOKEN", "")


def _authorized(handler) -> bool:
    if not _ZAVIRIA_TOKEN:
        return True
    if _hmac.compare_digest(handler.headers.get("Authorization", ""), "Bearer " + _ZAVIRIA_TOKEN):
        return True
    handler.send_response(403)
    handler.send_header("Content-Length", "0")
    handler.end_headers()
    return False


import numpy as np
import torch
import torchaudio.functional as AF

LOCK = threading.Lock()  # видеокарта одна — фразы по очереди


def level(x: np.ndarray, target=-27.0) -> np.ndarray:
    """Та же громкость, что у Ави, без выкриков."""
    if x.size == 0:
        return x
    rms = np.sqrt(np.mean(x ** 2))
    x = x * (10 ** (target / 20) / rms if rms > 0 else 1.0)
    return np.tanh(x * 1.2) / 1.2


SENT = re.compile(r"(?<=[.!?…])\s+")
NEED_VRAM = 4.2 * 2**30  # пик модели в fp32 на видеокарте (замер bench_speed: 3,5–4,0 ГБ) + запас


_said = [None]


def print(*a, **k):  # одно и то же «видеокарта занята» раз в 30 с в журнал не пишем
    msg = " ".join(map(str, a))
    if msg.startswith("device:") and msg.split(" (")[0] == _said[0]:
        return
    if msg.startswith("device:"):
        _said[0] = msg.split(" (")[0]
    builtins.print(*a, **k)


def pick_device() -> str:
    """cuda, если на видеокарте хватает свободной памяти; иначе cpu (модель тогда ждёт)."""
    if not torch.cuda.is_available():
        print("device: cpu (видеокарты нет)", flush=True)
        return "cpu"
    try:  # через nvidia-smi: torch.cuda.mem_get_info сам занял бы ~0,3 ГБ, даже если уйдём на процессор
        import subprocess
        out = subprocess.run(["nvidia-smi", "--query-gpu=memory.free,memory.total", "--format=csv,noheader,nounits", "-i", "0"],
                             capture_output=True, text=True, timeout=10, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        free, total = (int(x) * 2**20 for x in out.stdout.strip().split(","))
    except Exception:
        try:
            free, total = torch.cuda.mem_get_info()
        except Exception as e:
            print("device: cpu (видеокарта не отвечает:", e, ")", flush=True)
            return "cpu"
    gb = lambda b: f"{b / 2**30:.1f} ГБ"
    if free < NEED_VRAM:
        print(f"device: cpu (на видеокарте свободно {gb(free)} из {gb(total)}, нужно {gb(NEED_VRAM)})", flush=True)
        return "cpu"
    print(f"device: cuda (свободно {gb(free)} из {gb(total)})", flush=True)
    return "cuda"


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--models", required=True)   # папка models\chatterbox
    p.add_argument("--voice", required=True)    # образец голоса (wav)
    p.add_argument("--port", type=int, default=18084)
    args = p.parse_args()

    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import fast_decode
    fast_decode.install()  # быстрее T3, токены те же (fp32)
    from stress_fmt import stress  # цифры словами + ударения silero-stress (Chatterbox сам их не ставит)
    from chatterbox.mtl_tts import ChatterboxMultilingualTTS
    # Модель — только на видеокарте: на процессоре фраза в 3 с озвучивалась 120 с (живой ответ так не выйдет).
    # Пока видеокарта занята, модель не грузим вовсе (не тратим 4 ГБ памяти и процессор), /health → 503 "cpu",
    # и ZAVIRIA говорит Ави. Раз в 30 с смотрим свободную видеопамять; хватило — грузим в fp32 и /health → ok.
    state = {"model": None, "sr": 24000}

    def load_when_gpu_free():
        while state["model"] is None:
            if pick_device() == "cuda":
                try:
                    m = ChatterboxMultilingualTTS.from_local(args.models, "cuda")
                    m.prepare_conditionals(args.voice, exaggeration=0.5)
                    state["sr"] = m.sr
                    state["model"] = m
                    speak("Привет.", 48000, 0.5)  # прогрев (и запись графа декодера)
                    state["ready"] = True
                    print("chatterbox ready (cuda)", flush=True)
                    return
                except Exception as e:  # например, видеокарту успели занять — освобождаем и ждём дальше
                    print("загрузка на видеокарту не вышла:", e, flush=True)
                    state["model"] = None
                    torch.cuda.empty_cache()
            time.sleep(30)

    def speak(text: str, rate: int, emotion: float) -> np.ndarray:
        model, sr = state["model"], state["sr"]
        parts = [s for s in SENT.split(text) if s.strip()] or [text]  # длинное — по предложениям, иначе модель «плывёт»
        out = []
        with LOCK:
            for s in parts:
                torch.manual_seed(1)
                try:
                    s = stress(s)
                except Exception as e:  # без ударений лучше, чем молчание
                    print("stress:", e, flush=True)
                wav = model.generate(s, language_id="ru", exaggeration=emotion, cfg_weight=0.5, temperature=0.7)
                out.append(wav.squeeze(0).detach().cpu().numpy().astype(np.float64))
                out.append(np.zeros(int(sr * 0.12)))
        w = level(np.concatenate(out))
        if rate != sr:
            w = AF.resample(torch.from_numpy(w).float(), sr, rate).numpy()
        return w.astype("<f4")

    threading.Thread(target=load_when_gpu_free, daemon=True).start()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            if not _authorized(self):
                return
            if self.path != "/health":
                return self._reply(404, b"not found", "text/plain")
            if state.get("ready"):
                return self._reply(200, b"ok", "text/plain")
            self._reply(503, b"cpu", "text/plain")  # ждём свободную видеокарту

        def do_POST(self):
            if not _authorized(self):
                return
            if self.path != "/tts":
                return self._reply(404, b"not found", "text/plain")
            try:
                req = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8"))
                text = str(req.get("text", "")).strip()[:900]
                rate = int(req.get("rate", 48000))
                emotion = max(0.25, min(1.2, float(req.get("emotion", 0.5))))
                if rate not in (16000, 24000, 48000):
                    rate = 48000
                if not state.get("ready"):
                    return self._reply(503, b"cpu", "text/plain")
                if not text:
                    return self._reply(400, b"empty text", "text/plain")
                self._reply(200, speak(text, rate, emotion).tobytes(), "application/octet-stream", {"X-Sample-Rate": str(rate)})
            except Exception as error:
                self._reply(500, str(error).encode("utf-8"), "text/plain")

        def _reply(self, code, body, content_type, extra=None):
            self.send_response(code)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            for k, v in (extra or {}).items():
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(body)

    server = HTTPServer(("127.0.0.1", args.port), Handler)
    print(f"chatterbox: сервер на порту {args.port}, модель ждёт видеокарту", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    sys.exit(main())
