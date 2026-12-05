import re,sys,os
R=sys.argv[1]; A=R+'/ZAVIRIA/app/'
def load(p): return open(p,encoding='utf-8-sig' if open(p,'rb').read(3)==b'\xef\xbb\xbf' else 'utf-8',newline='').read().replace('\r\n','\n')
def save(p,s):
    bom=open(p,'rb').read(3)==b'\xef\xbb\xbf'
    open(p,'w',encoding='utf-8-sig' if bom else 'utf-8',newline='').write(s.replace('\n','\r\n'))
def rep(s,a,b,p):
    assert s.count(a)==1,(p,a[:80],s.count(a)); return s.replace(a,b)
# SettingsPage
p=A+'SettingsPage.cpp'; s=load(p)
i=s.index('    // Вход как «Войти с Google»'); j=s.index('    void DrawPhoneExpand(float w) {')
s=s[:i]+'''    // Вход как «Войти с Google»: одна кнопка, Telegram сам спросит «Войти?», на компьютере ничего вводить не нужно
    void DrawTelegramAccount(float) {
        static std::string s_seen = "?";
        const std::string account = TelegramLogin::Account();
        if (account != s_seen) { s_seen = account; Copy(g_owner, Config::Value("telegram", "owner", "")); } // «Кому можно» поменялся
        const TelegramLogin::State state = TelegramLogin::Current();
        if (state.phase == TelegramLogin::Phase::Waiting || state.phase == TelegramLogin::Phase::Checking) {
            ImGui::TextDisabled("%s", Lang::Tr(state.phase == TelegramLogin::Phase::Waiting ? "Подтверди вход в открывшемся окне Telegram…" : "Проверяю вход…"));
            if (state.phase == TelegramLogin::Phase::Waiting && Widgets::Action("отменить вход", Icon::Close)) TelegramLogin::Cancel();
            return;
        }
        if (!account.empty()) {
            StatusLine(std::string(Lang::Tr("Вошла как")) + " " + account, true);
            if (Widgets::Action("выйти", Icon::Close)) TelegramLogin::SignOut();
            return;
        }
        if (!TelegramLogin::Available()) { ImGui::TextDisabled("%s", Lang::Tr("Вход через Telegram скоро появится.")); return; }
        if (Widgets::Action("Войти через Telegram", Icon::Send, Widgets::ActionStyle::Primary)) TelegramLogin::Begin();
        if (state.phase == TelegramLogin::Phase::Failed && !state.message.empty()) ImGui::TextDisabled("%s", Lang::Tr(state.message.c_str()));
    }

'''+s[j:]
s=rep(s,'''        { SecurityLink, "Вход через Telegram", "Как «Войти с Google»: подтверди вход в Telegram, и аккаунт сам появится в «Кому можно». ID искать не нужно.", DrawTelegramAccount },
        { SecurityLink, "Ключ входа", "Client Secret из @BotFather → твой бот → Login Widget. Там же в Allowed URLs добавь адрес входа — кнопка ниже его скопирует.", DrawTelegramSecret },''','''        { SecurityLink, "Вход через Telegram", "Нажми кнопку и подтверди вход в Telegram. Больше ничего делать не нужно.", DrawTelegramAccount },''',p)
s=rep(s,'name == "Токен бота" || name == "Ключ входа" || name == "Кому можно"','name == "Токен бота" || name == "Кому можно"',p)
s=rep(s,'        Copy(g_loginSecret, Config::Value("telegram", "login_secret", ""));\n','',p)
s=rep(s,', g_loginSecret[128] = "";','; ',p) if ', g_loginSecret[128] = "";' in s else s
s=s.replace('g_discordApp[32] = "", g_loginSecret[128] = "";','g_discordApp[32] = "";')
s=rep(s,'''            { "6. В @BotFather открой своего бота → Login Widget. В Allowed URLs добавь адрес входа (кнопка «скопировать адрес входа»).", "Ключ входа", nullptr, nullptr },
            { "7. Там же скопируй Client Secret и вставь сюда:", "Ключ входа", nullptr, nullptr },
            { "8. Нажми «Войти через Telegram» и подтверди вход. Всё! Слева от поля ввода появится кнопка «Пульт».", "Вход через Telegram", nullptr, nullptr },
            { "Код бота и Client Secret — как пароли. Никому их не показывай.", nullptr, nullptr, nullptr } };''','''            { "6. Нажми «Войти через Telegram» и подтверди вход. Всё! Слева от поля ввода появится кнопка «Пульт».", "Вход через Telegram", nullptr, nullptr },
            { "Код бота — как пароль. Никому его не показывай.", nullptr, nullptr, nullptr } };''',p)
assert 'g_loginSecret' not in s and 'DrawTelegramSecret' not in s and 'Redirect()' not in s
save(p,s)
# Settings.cpp
p=A+'Settings.cpp'; s=load(p); s=rep(s,' || k == "login_secret"','',p); save(p,s)
# Http
p=A+'Http.h'; s=load(p); s=rep(s,'int timeoutMs = 20000, const std::wstring& extraHeaders = L"");','int timeoutMs = 20000);',p); save(p,s)
p=A+'Http.cpp'; s=load(p); s=rep(s,'int timeoutMs,\n                            const std::wstring& extraHeaders) {','int timeoutMs) {',p)
s=rep(s,'L"\\r\\n" + extraHeaders;','L"\\r\\n";',p); save(p,s)
# LangEn
p=A+'LangEn.inc'; s=load(p)
drop=['Как «Войти с Google»: подтверди','Client Secret из @BotFather → твой бот','"6. В @BotFather открой','"7. Там же скопируй','"8. Нажми «Войти через Telegram»','"Код бота и Client Secret','"Ключ входа"','"Client Secret из @BotFather → Login Widget"','"скопировать адрес входа"','"Сначала вставь токен бота"','"Сначала вставь Client Secret','"Не получилось открыть браузер"' if False else '\x00','"В @BotFather → Login Widget выбери','"Подпись Telegram не сошлась"','"Неверный Client Secret','"Добавь адрес входа в','"Telegram отклонил вход"','"Telegram прислал неверный ответ"','"Нет связи с Telegram"','"Порт входа занят']
lines=s.split('\n'); lines=[l for l in lines if not any(l.startswith('{ '+d) or l.startswith('{ "'+d) for d in drop)]
s='\n'.join(lines)
keys=set(re.findall(r'^\{ "((?:[^"\\]|\\.)*)", ',s,re.M))
add=['{ "Нажми кнопку и подтверди вход в Telegram. Больше ничего делать не нужно.", "Press the button and confirm in Telegram. Nothing else to do." },',
'{ "6. Нажми «Войти через Telegram» и подтверди вход. Всё! Слева от поля ввода появится кнопка «Пульт».", "6. Press “Sign in with Telegram” and confirm. Done! A “Remote” button appears by the input." },',
'{ "Код бота — как пароль. Никому его не показывай.", "The bot code is a password. Never show it." },',
'{ "Вход через Telegram скоро появится.", "Sign in with Telegram is coming soon." },',
'{ "Telegram не подтвердил вход", "Telegram didn’t confirm the sign-in" },',
'{ "Нет связи с интернетом", "No internet connection" },',
'{ "Не получилось войти. Попробуй ещё раз", "Couldn’t sign in. Try again" },',
'{ "Нет связи с сервером входа. Попробуй позже", "Can’t reach the sign-in server. Try later" },']
if not s.endswith('\n'): s+='\n'
for a in add:
    k=re.match(r'\{ "((?:[^"\\]|\\.)*)"',a).group(1)
    if k not in keys: s+=a+'\n'
save(p,s)
print('ok')
