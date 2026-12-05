"""Разметка ударений silero-stress («+» перед ударной гласной) → формат Chatterbox
(ударная гласная + U+0301, как у russian_text_stresser, который Chatterbox ищет сам).

Односложные слова и слова с «ё» без знака: там ударение и так однозначно,
лишние знаки модели только мешают.
"""
import re

VOWELS = "аеёиоуыэюяАЕЁИОУЫЭЮЯ"
ACUTE = "́"
_word = re.compile(r"[\w+\-]+", re.U)


def _fix(word: str) -> str:
    plain = word.replace("+", "")
    nvow = sum(ch in VOWELS for ch in plain)
    if nvow <= 1 or "ё" in plain.lower():
        return plain
    out, i = [], 0
    while i < len(word):
        ch = word[i]
        if ch == "+" and i + 1 < len(word) and word[i + 1] in VOWELS:
            out.append(word[i + 1] + ACUTE)
            i += 2
            continue
        if ch != "+":
            out.append(ch)
        i += 1
    return "".join(out)


# безударные части через дефис: «по-разному», «из-под», «кое-что», «что-то», «как-нибудь»
_CLITIC_HEAD = {"по", "из", "кое", "во"}
_CLITIC_TAIL = {"то", "либо", "нибудь", "ка", "де", "таки"}


def _hyphen(word: str) -> str:
    parts = word.split("-")
    if len(parts) < 2:
        return word
    out = []
    for i, p in enumerate(parts):
        plain = p.replace(ACUTE, "").lower()
        if (i == 0 and plain in _CLITIC_HEAD) or (i > 0 and plain in _CLITIC_TAIL):
            p = p.replace(ACUTE, "")
        out.append(p)
    return "-".join(out)


def to_chatterbox(silero_text: str) -> str:
    return _word.sub(lambda m: _hyphen(_fix(m.group(0))), silero_text)


_acc = None


def stress(text: str) -> str:
    """Сразу расставить ударения в обычном тексте."""
    global _acc
    if _acc is None:
        from silero_stress import load_accentor
        _acc = load_accentor()
    from textnorm import normalize
    return to_chatterbox(_acc(normalize(text)))
