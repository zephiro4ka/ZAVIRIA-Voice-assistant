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
import sys
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--packages", required=True)
    p.add_argument("--port", type=int, default=18083)
    args = p.parse_args()
    os.environ["ARGOS_PACKAGES_DIR"] = args.packages
    os.environ.setdefault("ARGOS_DEVICE_TYPE", "cpu")  # видеокарта занята голосом и нейросетью; на процессоре быстро
    import argostranslate.translate as T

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
                out.append(T.translate(line, src, to).replace("\n", " "))
        return "\n".join(out)

    translate("Hello", "ru")  # прогрев: первая настоящая фраза не ждёт загрузки моделей

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *_):
            pass

        def do_GET(self):
            self._reply(200 if self.path == "/health" else 404, b"ok" if self.path == "/health" else b"not found", "text/plain")

        def do_POST(self):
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
