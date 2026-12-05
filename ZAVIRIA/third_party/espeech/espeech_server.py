"""Голос Ави на ESpeech (F5-TTS, дообучена на русской речи): маленький локальный сервер озвучки.

ZAVIRIA запускает его скрыто и закрывает вместе с собой. Модель грузится один раз (на видеокарту, если есть).

  GET  /health                 -> 200 "ok", когда модель загружена
  POST /tts  {"text", "rate"}  -> звук: float32, моно, little-endian; частота — в заголовке X-Sample-Rate

Голос повторяется по образцу (models/espeech/avi.wav + avi.txt). Настройки — как в пробах m1–m3,
которые выбрала владелица: 32 шага, cfg 2.0, скорость 0.97, мягкий срез «звона» и прижатие громких мест.
Ударения ставит RUAccent; на безударное «о» добавляем ещё одно ударение, чтобы не было «хачеш», «ладна».

Модель: ESpeech/ESpeech-TTS-1_RL-V2 (Apache 2.0), вокодер Vocos (MIT), RUAccent (Apache 2.0).
"""
import argparse
import json
import os
import re
import sys
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer, ThreadingHTTPServer

import numpy as np
import torch
import torchaudio.functional as AF

CFG = dict(dim=1024, depth=22, heads=16, ff_mult=2, text_dim=512, conv_layers=4)
LOCK = threading.Lock()  # видеокарта одна — фразы озвучиваем по очереди


def soften(x: np.ndarray, sr: int, cut_db=-3.0, f0=6500.0, target=-27.0) -> np.ndarray:
    """Мягче: чуть срезать «звон» сверху, прижать громкие места (выкрики), выровнять громкость."""
    if x.size == 0:
        return x
    X = np.fft.rfft(x)
    f = np.fft.rfftfreq(len(x), 1 / sr)
    x = np.fft.irfft(X * 10 ** (cut_db / 20 / (1 + (f0 / np.maximum(f, 1)) ** 2)), len(x))
    att, rel, thr = np.exp(-1 / (0.004 * sr)), np.exp(-1 / (0.12 * sr)), 10 ** (-26 / 20)
    env, out = 0.0, np.empty_like(x)
    for i, v in enumerate(x):
        a = abs(v)
        env = att * env + (1 - att) * a if a > env else rel * env + (1 - rel) * a
        out[i] = v if env <= thr else v * (thr * (env / thr) ** 0.4) / env
    rms = np.sqrt(np.mean(out ** 2))
    return np.clip(out * (10 ** (target / 20) / rms if rms > 0 else 1.0), -0.98, 0.98)


WORD = re.compile(r"[А-Яа-яЁё+]+")


def clear_o(text: str) -> str:
    """В словах с ударением — «+» и перед каждым безударным «о»: модель тогда говорит «о», а не «а»."""
    def fix(m):
        w = m.group(0)
        if "+" not in w:
            return w
        return re.sub(r"(?<!\+)([оО])", r"+\1", w)
    return WORD.sub(fix, text)


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--models", required=True)   # папка models\espeech
    p.add_argument("--port", type=int, default=18082)
    p.add_argument("--accent-dir", default="")   # где лежат словари RUAccent; пусто — без автоударений
    args = p.parse_args()

    from f5_tts.infer.utils_infer import infer_process, load_model, load_vocoder, preprocess_ref_audio_text
    from f5_tts.model import DiT

    model = load_model(DiT, CFG, os.path.join(args.models, "espeech_tts_rlv2.pt"), vocab_file=os.path.join(args.models, "vocab.txt"))
    vocoder = load_vocoder(vocoder_name="vocos", is_local=os.path.isdir(os.path.join(args.models, "vocos")),
                           local_path=os.path.join(args.models, "vocos"))
    with open(os.path.join(args.models, "avi.txt"), encoding="utf-8") as fh:
        ref_text_raw = fh.read().strip()
    ref_audio, ref_text = preprocess_ref_audio_text(os.path.join(args.models, "avi.wav"), ref_text_raw, show_info=lambda *a: None)

    accent = None
    if args.accent_dir and os.path.isdir(os.path.join(args.accent_dir, "dictionary")):
        try:
            import shutil
            import pycrfsuite
            class AsciiTagger(pycrfsuite.Tagger):
                def open(self, path, *rest):
                    # pycrfsuite не открывает пути с кириллицей («C:\Херня\…») — кладём копию в папку словарей
                    if not str(path).isascii():
                        copy = os.path.join(args.accent_dir, os.path.basename(path))
                        if not os.path.exists(copy):
                            shutil.copyfile(path, copy)
                        path = copy
                    return super().open(path, *rest)
            pycrfsuite.Tagger = AsciiTagger
            from ruaccent import RUAccent
            accent = RUAccent()
            accent.load(omograph_model_size="tiny2.1", use_dictionary=True, workdir=args.accent_dir)
        except Exception as error:
            print(f"ruaccent unavailable: {error}", flush=True)
            accent = None

    def prepare(text: str) -> str:
        if accent and "+" not in text:
            try:
                text = accent.process_all(text)
            except Exception:
                pass
        return clear_o(text) + " "

    def speak(text: str, rate: int, nfe: int = 32) -> np.ndarray:
        with LOCK:
            torch.manual_seed(1)
            wav, sr, _ = infer_process(ref_audio, ref_text, prepare(text), model, vocoder, nfe_step=nfe, cfg_strength=2.0,
                                       speed=0.97, cross_fade_duration=0.15, show_info=lambda *a: None)
        w = soften(np.asarray(wav, dtype=np.float64), sr)
        if rate != sr:
            w = AF.resample(torch.from_numpy(w).float(), sr, rate).numpy()
        return w.astype("<f4")

    speak("Привет.", 48000)  # прогрев

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            if self.path == "/health":
                self._reply(200, b"ok", "text/plain")
            else:
                self._reply(404, b"not found", "text/plain")

        def do_POST(self):
            if self.path != "/tts":
                return self._reply(404, b"not found", "text/plain")
            try:
                req = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8"))
                text = str(req.get("text", "")).strip()[:900]
                rate = int(req.get("rate", 48000))
                nfe = max(6, min(32, int(req.get("nfe", 32))))  # меньше шагов — быстрее (первая фраза ответа)
                if rate not in (16000, 24000, 48000):
                    rate = 48000
                if not text:
                    return self._reply(400, b"empty text", "text/plain")
                self._reply(200, speak(text, rate, nfe).tobytes(), "application/octet-stream", {"X-Sample-Rate": str(rate)})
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
    print("espeech ready" + (" (ударения: RUAccent)" if accent else " (без автоударений)"), flush=True)
    server.serve_forever()


if __name__ == "__main__":
    sys.exit(main())
