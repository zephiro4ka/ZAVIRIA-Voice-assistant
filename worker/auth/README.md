# Сервер входа ZAVIRIA — auth.zaviria.org

Cloudflare Worker для кнопки «Войти через Telegram» (Telegram Login Widget).

## Как это работает
1. Программа открывает на этом компьютере порт `127.0.0.1:<случайный>` и одноразовый `state` (32 случайных байта), затем открывает в браузере `https://auth.zaviria.org/login?port=…&state=…`.
2. Страница показывает виджет Telegram. После подтверждения виджет уводит вкладку **только** на `http://127.0.0.1:<порт>/telegram-login?state=…&id=…&hash=…` (порт и state проверены регулярками, других адресов нет).
3. Программа сверяет `state` в постоянное время и отправляет поля на `POST https://auth.zaviria.org/verify` по HTTPS. Worker проверяет подпись (HMAC-SHA256, ключ = SHA256(BOT_TOKEN)) и свежесть `auth_date` (15 минут) и возвращает пользователя. Данным из браузера программа сама не верит.

## Настройка (один раз)
- Секрет `BOT_TOKEN` (тип Secret) — токен бота, для которого в BotFather сделан `/setdomain` → `auth.zaviria.org`.
- Ник бота по умолчанию — `ZAVIRIA_bot` (в коде). Для другого бота — переменная `BOT_USERNAME` (без @).

## Как выложить
**В панели:** Cloudflare → Workers & Pages → твой Worker → **Edit code** → удалить всё, вставить `worker.js` → **Deploy**.

**Или из терминала** в этой папке: `npx wrangler deploy` (wrangler.toml уже указывает домен auth.zaviria.org).

Проверка: `https://auth.zaviria.org/` → «Сервер входа работает».
