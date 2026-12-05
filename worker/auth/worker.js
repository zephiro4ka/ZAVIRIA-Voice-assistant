// Сервер входа ZAVIRIA (Cloudflare Worker на auth.zaviria.org): «Войти через Telegram» по Telegram Login Widget.
// https://core.telegram.org/widgets/login — проверка: HMAC-SHA256(data_check_string, ключ = SHA256(BOT_TOKEN)).
// Секрет BOT_TOKEN — только в секретах Worker'а. Необязательная переменная BOT_USERNAME (без @) — иначе берём из getMe.
// Ничего не хранит.
//   GET  /login?port=P&state=S → страница с виджетом; после входа вкладка уходит ТОЛЬКО на http://127.0.0.1:P/telegram-login?state=S&<поля>
//   POST /verify {поля Telegram} → { ok, user } — программа сама переспрашивает сервер по HTTPS, подписи из браузера не верит

const PORT = /^\d{4,5}$/;
const STATE = /^[A-Za-z0-9_-]{32,64}$/;
const KEY = /^[a-z_]{1,32}$/;
const HASH = /^[0-9a-f]{64}$/;
const MAX_AGE = 15 * 60; // секунд: свежесть auth_date

const SECURITY = {
  "Cache-Control": "no-store",
  "Referrer-Policy": "no-referrer",
  "X-Content-Type-Options": "nosniff",
  "X-Frame-Options": "DENY",
};

function json(body, status = 200) {
  return new Response(JSON.stringify(body), { status, headers: { ...SECURITY, "Content-Type": "application/json; charset=utf-8" } });
}

const STYLE = `:root{--bg:#f2f3f5;--card:#fbfbfc;--ink:#1e1f24;--muted:#62646b;--line:#e1e2e6}
@media(prefers-color-scheme:dark){:root{--bg:#18181b;--card:#202024;--ink:#ececee;--muted:#9b9ba1;--line:#2e2e33}}
body{margin:0;min-height:100vh;display:grid;place-items:center;background:var(--bg);color:var(--ink);font:16px/1.5 system-ui,-apple-system,"Segoe UI",sans-serif}
main{box-sizing:border-box;width:min(420px,calc(100vw - 32px));padding:40px 32px;border:1px solid var(--line);border-radius:24px;background:var(--card);text-align:center}
h1{margin:0 0 8px;font-size:26px;letter-spacing:-.02em}p{margin:0 0 24px;color:var(--muted)}#w{min-height:48px}`;

function page(title, text, status = 200, extra = "", csp = "default-src 'none'; style-src 'unsafe-inline'") {
  const html = `<!doctype html><html lang="ru"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>ZAVIRIA</title><style>${STYLE}</style><main><h1>${title}</h1><p>${text}</p>${extra}</main></html>`;
  return new Response(html, {
    status,
    headers: { ...SECURITY, "Content-Type": "text/html; charset=utf-8", "Content-Security-Policy": csp + "; base-uri 'none'; form-action 'none'; frame-ancestors 'none'" },
  });
}

let cachedBot = "";
async function botUsername(env) {
  const fixed = (env.BOT_USERNAME || "ZAVIRIA_bot").replace(/^@/, ""); // ник бота ZAVIRIA; переменная BOT_USERNAME — для своего бота
  if (/^[A-Za-z0-9_]{5,32}$/.test(fixed)) return fixed;
  if (cachedBot) return cachedBot;
  try {
    const r = await fetch(`https://api.telegram.org/bot${env.BOT_TOKEN}/getMe`);
    const j = await r.json();
    const name = j && j.ok && j.result && typeof j.result.username === "string" ? j.result.username : "";
    if (/^[A-Za-z0-9_]{5,32}$/.test(name)) cachedBot = name;
  } catch { /* ниже — ошибка */ }
  return cachedBot;
}

function hexToBytes(hex) {
  const out = new Uint8Array(hex.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(hex.substr(i * 2, 2), 16);
  return out;
}

// Официальная проверка: data_check_string = «key=value» по алфавиту через \n, без hash; ключ HMAC = SHA256(токен бота)
async function checkTelegram(fields, token) {
  const hash = fields.hash;
  if (typeof hash !== "string" || !HASH.test(hash)) return "bad_request";
  const keys = Object.keys(fields).filter((k) => k !== "hash").sort();
  const dataCheck = keys.map((k) => `${k}=${fields[k]}`).join("\n");
  const enc = new TextEncoder();
  const secret = await crypto.subtle.digest("SHA-256", enc.encode(token));
  const key = await crypto.subtle.importKey("raw", secret, { name: "HMAC", hash: "SHA-256" }, false, ["verify"]);
  // subtle.verify сравнивает подпись в постоянное время
  const ok = await crypto.subtle.verify("HMAC", key, hexToBytes(hash), enc.encode(dataCheck));
  if (!ok) return "bad_hash";
  const now = Math.floor(Date.now() / 1000);
  const authDate = Number(fields.auth_date);
  if (!Number.isInteger(authDate) || authDate > now + 60 || now - authDate > MAX_AGE) return "expired";
  return "";
}

async function verify(request, env) {
  if (!(request.headers.get("Content-Type") || "").startsWith("application/json")) return json({ error: "bad_request" }, 400);
  const raw = await request.text();
  if (raw.length > 4096) return json({ error: "bad_request" }, 400);
  let body;
  try { body = JSON.parse(raw); } catch { return json({ error: "bad_request" }, 400); }
  if (!body || typeof body !== "object" || Array.isArray(body)) return json({ error: "bad_request" }, 400);
  const fields = {};
  const keys = Object.keys(body);
  if (keys.length > 16) return json({ error: "bad_request" }, 400);
  for (const k of keys) {
    const v = body[k];
    if (!KEY.test(k) || (typeof v !== "string" && typeof v !== "number") || String(v).length > 512) return json({ error: "bad_request" }, 400);
    fields[k] = String(v);
  }
  if (!/^\d{1,20}$/.test(fields.id || "")) return json({ error: "bad_request" }, 400);
  const problem = await checkTelegram(fields, env.BOT_TOKEN);
  if (problem) return json({ error: problem }, problem === "bad_request" ? 400 : 401);
  const user = { id: fields.id, first_name: fields.first_name || "", last_name: fields.last_name || "", username: fields.username || "", photo_url: fields.photo_url || "" };
  const { photo, note } = await botPhoto(fields.id, env.BOT_TOKEN);
  return json(photo ? { ok: true, user, photo } : { ok: true, user, photo_note: note });
}

// Ссылка photo_url из виджета часто отдаёт 404 — берём аватар через Bot API (только после проверенной подписи).
// Возвращаем саму картинку base64 (JPEG до 256 КБ): ссылка на файл содержит токен бота, наружу её не отдаём.
async function botPhoto(id, token) {
  try {
    const api = `https://api.telegram.org/bot${token}`;
    const list = await (await fetch(`${api}/getUserProfilePhotos?user_id=${id}&limit=1`)).json();
    if (!list || !list.ok) return { note: "api_" + (list && Number.isInteger(list.error_code) ? list.error_code : "error") };
    const sizes = list.result && Array.isArray(list.result.photos) && list.result.photos[0];
    if (!Array.isArray(sizes) || !sizes.length) return { note: "no_photos" }; // фото нет или скрыто настройками приватности
    const pick = sizes.find((s) => s.width >= 160) || sizes[sizes.length - 1];
    const file = await (await fetch(`${api}/getFile?file_id=${encodeURIComponent(pick.file_id)}`)).json();
    const path = file && file.ok && file.result && typeof file.result.file_path === "string" ? file.result.file_path : "";
    if (!/^[A-Za-z0-9_./-]{1,256}$/.test(path)) return { note: "no_file" };
    const r = await fetch(`https://api.telegram.org/file/bot${token}/${path}`);
    const bytes = new Uint8Array(await r.arrayBuffer());
    if (!r.ok || bytes.length < 64 || bytes.length > 256 * 1024) return { note: "bad_size" };
    let bin = "";
    for (let i = 0; i < bytes.length; i += 0x8000) bin += String.fromCharCode(...bytes.subarray(i, i + 0x8000));
    return { photo: btoa(bin) };
  } catch {
    return { note: "fetch_failed" };
  }
}

async function login(url, env) {
  const port = url.searchParams.get("port") || "";
  const state = url.searchParams.get("state") || "";
  const n = Number(port);
  if (!PORT.test(port) || n < 1024 || n > 65535 || !STATE.test(state)) {
    return page("Ссылка устарела", "Нажми «Войти через Telegram» в ZAVIRIA ещё раз.", 400);
  }
  const bot = await botUsername(env);
  if (!bot) return page("Сервер входа не настроен", "Попробуй позже.", 503);
  // Виджет сам добавит поля входа к data-auth-url (через «&», если «?» уже есть) и уведёт вкладку туда.
  // Адрес собран только из проверенных цифр порта и base64url-state — открытого редиректа нет, eval и inline-скриптов тоже.
  const back = `http://127.0.0.1:${n}/telegram-login?state=${state}`;
  const widget = `<div id="w"><script async src="https://telegram.org/js/telegram-widget.js?22" data-telegram-login="${bot}" data-size="large" data-radius="12" data-request-access="write" data-auth-url="${back}"></script></div>`;
  const csp = "default-src 'none'; style-src 'unsafe-inline'; script-src https://telegram.org; frame-src https://oauth.telegram.org; img-src https://telegram.org https://t.me data:";
  return page("Вход в ZAVIRIA", "Нажми кнопку и подтверди вход в Telegram.", 200, widget, csp);
}

export default {
  async fetch(request, env) {
    if (!env.BOT_TOKEN) return json({ error: "not_configured" }, 503);
    const url = new URL(request.url);
    if (url.pathname === "/login" && request.method === "GET") return login(url, env);
    if (url.pathname === "/verify" && request.method === "POST") return verify(request, env);
    if (url.pathname === "/" && request.method === "GET") return page("ZAVIRIA", "Сервер входа работает.");
    return json({ error: "not_found" }, 404);
  },
};
