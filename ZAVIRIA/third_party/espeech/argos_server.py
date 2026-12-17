"""Офлайн-перевод для ZAVIRIA: Argos Translate (OpenNMT/CTranslate2, MIT), без интернета и без нейросети.

ZAVIRIA запускает сервер скрыто, когда нужен перевод, а нейросеть выключена или не готова; закрывает вместе с собой.

  GET  /health                       -> 200 "ok", когда модели загружены
  POST /translate {"text", "to"}     -> {"text": "..."} — каждая строка переводится отдельно (строки разделены \\n),
                                        язык каждой строки угадываем сами: кириллица — русский, иначе английский

Модели (en→ru, ru→en, версия 1.9) — в models/argos/packages (ARGOS_PACKAGES_DIR).
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import urllib.request
import zipfile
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


# Linux: без пакета argostranslate (он тянет PyTorch на гигабайты) — те же модели напрямую через CTranslate2
MODELS = {
    ("en", "ru"): "https://argos-net.com/v1/translate-en_ru-1_9.argosmodel",
    ("ru", "en"): "https://argos-net.com/v1/translate-ru_en-1_9.argosmodel",
}
READY = "ready"  # метка в папке моделей: установка закончена целиком


def find_models(packages: str) -> dict:
    found = {}
    for name in os.listdir(packages) if os.path.isdir(packages) else []:
        folder = os.path.join(packages, name)
        try:
            with open(os.path.join(folder, "metadata.json"), encoding="utf-8") as f:
                meta = json.load(f)
        except (OSError, ValueError):
            continue
        if os.path.isdir(os.path.join(folder, "model")) and os.path.isfile(os.path.join(folder, "sentencepiece.model")):
            found[(meta.get("from_code"), meta.get("to_code"))] = (folder, meta)
    return found


def setup(packages: str) -> int:
    os.makedirs(packages, exist_ok=True)
    marker = os.path.join(packages, READY)
    if os.path.exists(marker):
        os.remove(marker)
    print("pip: ctranslate2, sentencepiece", flush=True)
    pip = [sys.executable, "-m", "pip", "install", "--disable-pip-version-check", "--no-input", "ctranslate2>=4,<5", "sentencepiece"]
    if subprocess.run(pip).returncode != 0:
        print("pip не смог поставить пакеты", flush=True)
        return 1
    have = find_models(packages)
    for pair, url in MODELS.items():
        if pair in have:
            continue
        print("модель", pair, url, flush=True)
        fd, tmp = tempfile.mkstemp(suffix=".argosmodel", dir=packages)
        os.close(fd)
        try:
            request = urllib.request.Request(url, headers={"User-Agent": "ZAVIRIA-offline-translate"})  # стандартное имя Python сайт моделей не пускает (403)
            with urllib.request.urlopen(request, timeout=60) as response, open(tmp, "wb") as out:
                shutil.copyfileobj(response, out)
            root = os.path.realpath(packages)
            with zipfile.ZipFile(tmp) as z:
                for member in z.namelist():  # архив чужой: ничего за пределы папки моделей
                    target = os.path.realpath(os.path.join(root, member))
                    if target != root and not target.startswith(root + os.sep):
                        raise ValueError("подозрительный путь в архиве: " + member)
                z.extractall(root)
        except Exception as error:
            print("не скачалась модель", pair, error, flush=True)
            return 1
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)
    if set(MODELS) - set(find_models(packages)):
        print("модели неполные", flush=True)
        return 1
    import ctranslate2, sentencepiece  # noqa: F401 — проверка, что пакеты встали
    with open(marker, "w") as f:
        f.write("ok")
    print("готово", flush=True)
    return 0


def direct_engine(packages: str):
    import ctranslate2
    import sentencepiece

    engines = {}
    for pair, (folder, meta) in find_models(packages).items():
        engines[pair] = (
            ctranslate2.Translator(os.path.join(folder, "model"), device="cpu", inter_threads=1, intra_threads=max(1, (os.cpu_count() or 2) // 2)),
            sentencepiece.SentencePieceProcessor(model_file=os.path.join(folder, "sentencepiece.model")),
            meta.get("target_prefix") or "",
        )

    def run(line: str, src: str, to: str) -> str:
        engine = engines.get((src, to))
        if not engine:
            return line
        translator, sp, prefix = engine
        tokens = sp.encode(line, out_type=str)
        result = translator.translate_batch(
            [tokens], beam_size=4, replace_unknowns=True, length_penalty=0.2,
            target_prefix=[[prefix]] if prefix else None)
        out = result[0].hypotheses[0]
        if prefix and out and out[0] == prefix:
            out = out[1:]
        return sp.decode(out)

    return run


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--packages", required=True)
    p.add_argument("--port", type=int, default=18083)
    p.add_argument("--setup", action="store_true")
    args = p.parse_args()
    if args.setup:
        return setup(args.packages)
    os.environ["ARGOS_PACKAGES_DIR"] = args.packages
    os.environ.setdefault("ARGOS_DEVICE_TYPE", "cpu")  # видеокарта занята голосом и нейросетью; на процессоре быстро
    try:
        import argostranslate.translate as T
        engine = T.translate
    except ImportError:
        engine = direct_engine(args.packages)

    lock = threading.Lock()

    def lang_of(line: str) -> str:
        cyr = sum(1 for c in line if "а" <= c.lower() <= "я" or c.lower() == "ё")
        lat = sum(1 for c in line if "a" <= c.lower() <= "z")
        return "ru" if cyr > lat else "en"

    def translate(text: str, to: str) -> str:
        out = []
        for line in text.split("\n"):
            src = lang_of(line)
            if not line.strip() or src == to or to not in ("ru", "en"):
                out.append(line)
                continue
            with lock:
                out.append(engine(line, src, to).replace("\n", " "))
        return "\n".join(out)

    translate("Hello", "ru")  # прогрев: первая настоящая фраза не ждёт загрузки моделей

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            if not _authorized(self):
                return
            self._reply(200 if self.path == "/health" else 404, b"ok" if self.path == "/health" else b"not found", "text/plain")

        def do_POST(self):
            if not _authorized(self):
                return
            if self.path != "/translate":
                return self._reply(404, b"not found", "text/plain")
            try:
                req = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))).decode("utf-8"))
                text = translate(str(req.get("text", ""))[:20000], str(req.get("to", "ru")))
                self._reply(200, json.dumps({"text": text}, ensure_ascii=False).encode("utf-8"), "application/json")
            except Exception as error:
                self._reply(500, str(error).encode("utf-8"), "text/plain")

        def _reply(self, code, body, content_type):
            self.send_response(code)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    server = HTTPServer(("127.0.0.1", args.port), Handler)
    print("argos ready", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    sys.exit(main())
