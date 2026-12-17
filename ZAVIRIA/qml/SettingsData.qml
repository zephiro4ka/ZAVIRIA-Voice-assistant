pragma Singleton
import QtQuick
import Zaviria

// Все настройки одним списком (вместо kItems старой SettingsPage.cpp). Строка:
//   t — название (по нему же значок, Glyphs::ForTitle), h — пояснение, k — вид (см. SettingControl), id/def — адрес в Prefs,
//   o — варианты, src — варианты из ядра, more — под «Дополнительно», compact — короткая строка сеткой,
//   wide — управление на всю ширину, show — [адрес, значение]: строка видна только при этом значении.
QtObject {
    readonly property var acts: opts([[qsTr("колесо вниз"), "wheel_down"], [qsTr("колесо вверх"), "wheel_up"], [qsTr("левый щелчок"), "lclick"], [qsTr("правый щелчок"), "rclick"],
        [qsTr("щелчок колёсиком"), "mclick"], [qsTr("страница вниз"), "page_down"], [qsTr("страница вверх"), "page_up"], [qsTr("пробел"), "space"], [qsTr("Enter"), "enter"],
        [qsTr("следующий трек"), "media_next"], [qsTr("пауза / играть"), "media_play"]])
    function opts(list) { return list.map(x => x.length > 2 ? ({ text: x[0], value: x[1], face: x[2] }) : ({ text: x[0], value: x[1] })) }

    readonly property var pages: ({
        general: { name: qsTr("Общее"), about: qsTr("Автозапуск, язык, обновления"), rows: [
            { t: qsTr("Язык"), h: qsTr("Интерфейс, распознавание и озвучка"), k: "combo", id: "app/lang", def: "system", set: "!lang",
              o: opts([[qsTr("Как в системе"), "system"], ["Русский", "ru"], ["English", "en"]]) },
            { t: qsTr("Имя помощницы"), h: qsTr("Так она отзывается на голос и подписывается в окне"), k: "text", id: "@assistant", ph: "Ави", w: 200 },
            { t: qsTr("Как тебя зовут"), h: qsTr("Так Ави пишет твоё имя на экране и в разговоре"), k: "text", id: "@name", ph: qsTr("друг"), w: 200 },
            { t: qsTr("Обращаться ко мне"), h: qsTr("«ты сделала», «ты сделал» или без рода"), k: "seg", id: "user/gender", def: "f",
              o: opts([[qsTr("она"), "f"], [qsTr("он"), "m"], [qsTr("без рода"), "n"]]) },
            { t: qsTr("Запускать вместе с Windows"), h: qsTr("Тихо стартует в трее, когда включаешь компьютер"), k: "toggle", id: "!autostart" },
            { t: qsTr("Обучение"), h: qsTr("Коротко показать, что здесь где"), k: "button", b: qsTr("показать"), act: "tour", more: true },
            { t: qsTr("Фоновый режим"), h: qsTr("Крестик прячет программу к часам, а не закрывает"), k: "toggle", id: "@tray" },
            { t: qsTr("Запускать сразу в фоне"), h: qsTr("Без окна — ждёт, когда позовут"), k: "toggle", id: "app/start_hidden", def: "0", more: true },
            { t: qsTr("Поисковик"), h: qsTr("Куда уходит «найди …» и «загугли …»"), k: "combo", id: "@search", more: true,
              o: opts([["Google", 0], [qsTr("Яндекс"), 1], ["DuckDuckGo", 2], ["Bing", 3]]) },
            { t: qsTr("Поиск файлов"), h: qsTr("Чем искать «найди файл …»"), k: "combo", id: "search/files", def: "0", more: true,
              o: opts([[qsTr("ZAVIRIA (по умолчанию)"), "0"], [qsTr("Поиск Windows"), "1"], ["Everything", "2"]]) },
            { t: qsTr("Контроль памяти"), h: qsTr("Выгружать лишнее у программ, если память занята больше порога"), k: "toggleSlider", more: true,
              id: "memory/cap", def: "0", id2: "memory/cap_percent", def2: "50", min: 20, max: 95, fmt: qsTr("до %1%") } ] },

        voice: { name: qsTr("Голос и слух"), about: qsTr("Микрофон, имя для вызова, как Ави отвечает"), rows: [
            { t: qsTr("Голос"), h: qsTr("Каким голосом Ави отвечает"), k: "combo", id: "@voice", src: "voices", w: 280 },
            { t: qsTr("Скорость речи"), k: "slider", id: "@rate", min: -5, max: 6 },
            { t: qsTr("Модель распознавания"), h: qsTr("Чем Ави разбирает твою речь"), k: "store", speech: true, wide: true },
            { t: qsTr("Пауза — конец фразы"), h: qsTr("Сколько тишины считать концом фразы"), k: "slider", id: "@silenceMs", min: 300, max: 2000, fmt: qsTr("%1 мс"), more: true },
            { t: qsTr("Реакция на кашель и чих"), h: qsTr("«Будь здоров!» на чих"), k: "toggle", id: "@bodySounds", more: true },
            { t: qsTr("Сама определять язык"), h: qsTr("Выключено — слушает только на языке интерфейса"), k: "toggle", id: "ears/autolang", def: "0", more: true } ] },

        avi: { name: qsTr("Ави"), about: qsTr("Близость и характер"), rows: [
            { t: qsTr("Близость"), h: qsTr("Знакомые — друзья — очень близкие. С 60 открывается характер"), k: "slider", id: "avi/closeness", def: "30", min: 0, max: 100, fmt: "%1" },
            { t: qsTr("Характер"), h: qsTr("Работает при близости от 60"), k: "combo", id: "avi/character", def: "owner", w: 280,
              o: opts([[qsTr("Заботливая собственница"), "owner"], [qsTr("Цундере"), "tsundere"], [qsTr("Яндере (понарошку)"), "yandere"], [qsTr("Озорная подколка"), "tease"]]) },
            { t: qsTr("Смягчение после жалобы"), h: qsTr("Растёт, когда ты говоришь, что тебе не нравится её поведение"), k: "seg", id: "avi/soften", def: "0",
              o: opts([[qsTr("нет"), "0"], [qsTr("чуть"), "1"], [qsTr("сильно"), "2"], [qsTr("очень"), "3"]]) } ] },

        aviact: { name: qsTr("Действия Ави"), about: qsTr("Что Ави может делать с компьютером — только с твоего разрешения"), rows: [
            { t: qsTr("Дёргать курсор мышки"), h: qsTr("Безобидная шалость: по просьбе или когда обиделась"), k: "toggle", id: "avi/act_cursor", def: "0" },
            { t: qsTr("Выключать компьютер"), h: qsTr("Только по просьбе и после «да»; программы сами спросят про несохранённое"), k: "toggle", id: "avi/act_shutdown", def: "0" } ] },

        ai: { name: qsTr("Нейросеть"), about: qsTr("Модель, скорость ответа, память"), headToggle: "!ai", rows: [
            { t: qsTr("Характер"), h: qsTr("Как Ави разговаривает"), k: "combo", id: "@personality", w: 260,
              o: opts([[qsTr("Строгая и холодная"), 0], [qsTr("По умолчанию (50 на 50)"), 1], [qsTr("Милая и верная"), 2], [qsTr("Свой характер (промт)"), 3]]) },
            { t: qsTr("Свой характер"), k: "text", id: "@customPrompt", ph: qsTr("например: отвечай как пират"), w: 320, show: ["@personality", 3] },
            { t: qsTr("Можно материться"), h: qsTr("По-дружески и к месту"), k: "toggle", id: "ai/swear", def: "0" },
            { t: qsTr("Свои указания"), k: "text", id: "ai/extra_prompt", ph: qsTr("например: отвечай с лёгким сарказмом"), w: 320 },
            { t: qsTr("Что помнить обо мне"), k: "text", id: "ai/about_me", ph: qsTr("например: люблю короткие ответы"), w: 320 },
            { t: qsTr("Скачать нейросеть"), h: qsTr("Модели работают на твоём компьютере, без интернета"), k: "store", wide: true },
            { t: qsTr("Нейросеть"), h: qsTr("Какая модель отвечает"), k: "combo", id: "!model", src: "models", w: 280, valueIsFile: true },
            { t: qsTr("Профиль ответов"), k: "combo", id: "!profile", src: "profiles", w: 240 },
            { t: qsTr("Отвечать через облако"), h: qsTr("OpenAI-совместимый API вместо своей модели"), k: "toggle", id: "ai/cloud", def: "0", more: true },
            { t: qsTr("Адрес API"), k: "text", id: "ai/cloud_url", ph: "https://api.openai.com/v1", w: 320, more: true, show: ["ai/cloud", "1"] },
            { t: qsTr("Ключ API"), k: "text", id: "ai/cloud_key", ph: "sk-…", pw: true, w: 320, more: true, show: ["ai/cloud", "1"] },
            { t: qsTr("Модель в облаке"), k: "text", id: "ai/cloud_model", w: 240, more: true, show: ["ai/cloud", "1"] },
            { t: qsTr("Проверить облако"), k: "button", b: qsTr("проверить"), act: "testCloud", status: "cloud", more: true, show: ["ai/cloud", "1"] },
            { t: qsTr("Освобождать память"), h: qsTr("Нейросеть, голос, распознавание и переводчик выгружаются, если ими не пользуются; на «Ави» поднимаются заранее"), k: "combo", id: "ai/idle_minutes", def: "5", more: true,
              o: opts([[qsTr("никогда"), "0"], [qsTr("через 5 минут"), "5"], [qsTr("через 10 минут"), "10"], [qsTr("через 30 минут"), "30"]]) },
            { t: qsTr("Точный режим для учёбы и кода"), h: qsTr("Меньше выдумок, ответ подлиннее"), k: "toggle", id: "ai/precise", def: "1", more: true },
            { t: qsTr("Во время игры"), h: qsTr("Когда на весь экран открыта игра"), k: "combo", id: "ai/game_mode", def: "1", more: true,
              o: opts([[qsTr("выгружать"), "0"], [qsTr("отвечать с процессора"), "1"], [qsTr("ничего не менять"), "2"]]) } ] },

        look: { name: qsTr("Внешний вид"), about: qsTr("Тема, любимый цвет, фон, шрифт, размер"), rows: [
            { t: qsTr("Тема"), k: "seg", id: "!mode", o: opts([[qsTr("тёмная"), 0], [qsTr("светлая"), 1], [(Qt.platform.os === "windows" ? qsTr("как в Windows") : qsTr("как в системе")), 2]]) },
            { t: qsTr("Любимый цвет"), k: "accent", id: "@accent" },
            { t: qsTr("Фон"), h: qsTr("Живой фон за интерфейсом"), k: "toggle", id: "look/backdrop_on", def: "1" },
            { t: qsTr("Какой фон"), k: "combo", id: "look/bg_style", def: "0", w: 260,
              o: opts([[qsTr("Графит и линия Ави"), "0"], [qsTr("Капли на стекле"), "10"], [qsTr("Свои обои"), "5"]]) },
            { t: qsTr("Обои"), h: qsTr("Из Wallpaper Engine: видео и сцены (у сцены — её главная картинка)"), k: "combo", id: "look/bg_file", def: "", src: "wallpapers", w: 320, show: ["look/bg_style", "5"] },
            { t: qsTr("Свой файл"), h: qsTr("Картинка, gif или видео с диска"), k: "button", b: qsTr("выбрать…"), act: "wallFile", show: ["look/bg_style", "5"] },
            { t: qsTr("Затемнить обои"), h: qsTr("Чтобы текст поверх читался"), k: "slider", id: "look/bg_dim", def: "35", min: 0, max: 80, fmt: "%1%", show: ["look/bg_style", "5"] },
            { t: qsTr("Шрифт"), k: "combo", id: "!font",
              o: opts([[qsTr("Как в Windows"), 0], ["Segoe UI", 1], ["Consolas", 2], ["Bahnschrift", 3], ["Calibri", 4], ["Trebuchet MS", 5], ["Verdana", 6],
                       ["Georgia", 7], ["Times New Roman", 8], ["Comfortaa", 11],
                       [qsTr("Почерк — каллиграфия"), 13, "Segoe Script"], [qsTr("Почерк — живой"), 10, "Segoe Print"],
                       [qsTr("Почерк — аккуратный"), 12, "Neucha"], [qsTr("Почерк — маркер"), 14, "Ink Free"]]) },
            { t: qsTr("Размер интерфейса"), k: "slider", id: "!fontScale", min: 80, max: 120, fmt: "%1%" },
            { t: qsTr("Все настройки вида"), h: qsTr("Скорость анимации, фон при бездействии, файл вида"), k: "page", page: "lookMore" } ] },

        lookMore: { name: qsTr("Все настройки вида"), about: qsTr("Анимация, бездействие, файл вида"), rows: [
            { t: qsTr("Скорость анимации"), k: "slider", id: "@backdropSpeed", min: 0, max: 200, fmt: "%1%" },
            { t: qsTr("Только фон при бездействии"), h: qsTr("Если долго не трогать — остаётся только фон"), k: "toggleSlider",
              id: "look/idle_backdrop", def: "1", id2: "look/idle_sec", def2: "10", min: 3, max: 120, fmt: qsTr("%1 с") },
            { t: qsTr("Внешний вид файлом"), h: qsTr("Сохранить или открыть файл .zavirialook"), k: "button", b: qsTr("сохранить"), act: "lookSave",
              b2: qsTr("открыть"), act2: "lookOpen", status: "look" } ] },

        widgets: { name: qsTr("Виджеты"), about: qsTr("Погода, музыка, нагрузка ПК"), rows: [
            { t: qsTr("Показывать виджеты"), k: "toggle", id: "widgets/show", def: "1" },
            { t: qsTr("Время"), k: "toggle", id: "widgets/clock", def: "1", compact: true },
            { t: qsTr("Погода"), k: "toggle", id: "@weatherWidget", compact: true },
            { t: qsTr("Заметки"), k: "toggle", id: "widgets/notes", def: "1", compact: true },
            { t: qsTr("Календарь"), k: "toggle", id: "widgets/calendar", def: "1", compact: true },
            { t: qsTr("Курсы валют"), k: "toggle", id: "rates/widget", def: "1", compact: true },
            { t: qsTr("Мониторинг системы"), k: "toggle", id: "widgets/system", def: "1", compact: true },
            { t: qsTr("Быстрые фразы"), k: "toggle", id: "@quickPhrases", compact: true },
            { t: qsTr("Город"), h: qsTr("Для погоды и курса валют"), k: "city" },
            { t: qsTr("Валюта курсов"), k: "combo", id: "rates/currency", def: "auto", more: true,
              o: opts([[qsTr("по городу из настроек"), "auto"], [qsTr("UZS — сум"), "UZS"], [qsTr("RUB — рубль"), "RUB"], [qsTr("KZT — тенге"), "KZT"],
                       [qsTr("BYN — белорусский рубль"), "BYN"], [qsTr("KGS — сом"), "KGS"], [qsTr("TJS — сомони"), "TJS"], [qsTr("UAH — гривна"), "UAH"],
                       [qsTr("AZN — манат"), "AZN"], [qsTr("AMD — драм"), "AMD"], [qsTr("GEL — лари"), "GEL"], [qsTr("TRY — лира"), "TRY"],
                       [qsTr("NOK — норвежская крона"), "NOK"], [qsTr("EUR — евро"), "EUR"], [qsTr("USD — доллар"), "USD"]]) } ] },

        phone: { name: qsTr("Телефон"), about: qsTr("Пульт и экран ПК в кармане"), rows: [
            { t: qsTr("Связь с телефоном"), h: qsTr("Приложение для телефона ещё в разработке"), k: "info", text: qsTr("в разработке") } ] },

        security: { name: qsTr("Связь и безопасность"), about: qsTr("Вход, устройства, пароли и доступ"), rows: [
            { t: qsTr("Телеграм-бот"), h: qsTr("Управляй компьютером с телефона"), k: "toggle", id: "telegram/enabled", def: "1" },
            { t: qsTr("Токен бота"), k: "text", id: "telegram/token", ph: qsTr("123456:ABC… от @BotFather"), pw: true, w: 300, more: true },
            { t: qsTr("Состояние бота"), k: "status", status: "telegram", more: true },
            { t: qsTr("Кому можно"), h: qsTr("ID или @ник через запятую"), k: "text", id: "telegram/owner", w: 260, more: true },
            { t: qsTr("Уведомления в телеграме"), k: "toggle", id: "telegram/greet", def: "1", more: true },
            { t: qsTr("Пульт в телеграме"), h: qsTr("Приложение в меню бота"), k: "toggle", id: "telegram/remote_desktop", def: "1" },
            { t: qsTr("Снимки экрана"), h: qsTr("Разрешить боту присылать снимок экрана"), k: "toggle", id: "privacy/screen", def: "1" },
            { t: qsTr("Блокировать при «Выключить»"), k: "toggle", id: "telegram/lock_on_standby", def: "0", more: true },
            { t: qsTr("Показывать активность в Discord"), h: qsTr("Статус «разговаривает с Ави»"), k: "toggle", id: "discord/enabled", def: "1" },
            { t: qsTr("Показывать музыку"), k: "toggle", id: "discord/show_music", def: "1", more: true, show: ["discord/enabled", "1"] },
            { t: qsTr("Показывать видео"), k: "toggle", id: "discord/show_video", def: "1", more: true, show: ["discord/enabled", "1"] },
            { t: qsTr("Обложка трека"), h: qsTr("Если плеер не даёт обложку, она ищется по названию в iTunes"), k: "toggle", id: "discord/show_cover", def: "1", more: true, show: ["discord/enabled", "1"] } ] },

        about: { name: qsTr("О приложении"), about: qsTr("Версия, обновления, журнал"), rows: [
            { t: qsTr("Версия"), k: "status", status: "update" },
            { t: qsTr("Автообновления"), h: qsTr("Сама ставит новую версию при запуске"), k: "toggle", id: "update/auto", def: "1" },
            { t: qsTr("Журнал"), h: qsTr("Что программа делала — пригодится при ошибке"), k: "button", b: qsTr("открыть"), act: "openLog", more: true },
            { t: qsTr("Откуда скачано"), h: qsTr("Официальные источники — только сайт и GitHub проекта"), k: "status", status: "source" },
            { t: qsTr("Официальный сайт"), k: "button", b: qsTr("открыть"), act: "openSite" },
            { t: qsTr("Поддержка"), h: qsTr("Что-то сломалось или есть вопрос — напиши нам"), k: "button", b: qsTr("написать"), act: "openSupport" },
            { t: qsTr("Настройки по умолчанию"), h: qsTr("Телеграм, Discord и контакты остаются"), k: "button", b: qsTr("сбросить"), act: "resetAll", danger: true, more: true },
            { t: qsTr("Полное удаление"), h: qsTr("Программа и все её данные с этого компьютера"), k: "button", b: qsTr("удалить"), act: "removeAll", danger: true, more: true,
              confirmTitle: qsTr("Вы уверены, что хотите удалить приложение?"), confirmYes: qsTr("Удалить всё"),
              confirm: qsTr("При удалении стираются <b>ВСЕ ДАННЫЕ</b>, связанные с этим приложением, с вашего устройства. Если данные не сохранены — они удалятся <b>ПОЛНОСТЬЮ</b>, и поддержка не сможет их вам вернуть.") } ] },

        island: { name: qsTr("Островок"), about: qsTr("Музыка, таймеры и загрузки у края экрана"), headToggle: "overlay/notch", rows: [
            { t: qsTr("Где"), k: "seg", id: "overlay/notch_along", def: "500", o: opts([[qsTr("слева"), "0"], [qsTr("по центру"), "500"], [qsTr("справа"), "1000"]]) },
            { t: qsTr("Размер"), k: "seg", id: "overlay/notch_scale", def: "100", o: opts([[qsTr("компактный"), "88"], [qsTr("обычный"), "100"], [qsTr("крупный"), "115"]]) },
            { t: qsTr("Край экрана"), k: "seg", id: "overlay/notch_edge", def: "0", o: opts([[qsTr("верх"), "0"], [qsTr("низ"), "1"], [qsTr("лево"), "2"], [qsTr("право"), "3"]]) },
            { t: qsTr("Отделить от края"), h: qsTr("Островок парит с небольшим зазором, все углы круглые"), k: "toggle", id: "overlay/notch_float", def: "0" },
            { t: qsTr("Автоскрытие"), h: qsTr("Наведи на край экрана — островок вернётся"), k: "combo", id: "overlay/notch_autohide", def: "0", w: 280,
              o: opts([[qsTr("Нет"), "0"], [qsTr("При перекрытии другим окном"), "1"], [qsTr("Своё время"), "2"]]) },
            { t: qsTr("Прятать через"), k: "slider", id: "overlay/notch_hide_sec", def: "5", min: 2, max: 60, fmt: qsTr("%1 с"), show: ["overlay/notch_autohide", "2"] },
            { t: qsTr("Глазки"), h: qsTr("Два огонька в маленьком островке"), k: "toggle", id: "overlay/notch_eyes", def: "1" },
            { t: qsTr("Форма глазок"), k: "combo", id: "overlay/notch_eye_shape", def: "0", show: ["overlay/notch_eyes", "1"],
              o: opts([[qsTr("овалы"), "0"], [qsTr("сердечки"), "1"], [qsTr("звёздочки"), "2"], [qsTr("улыбка ^^"), "3"], [qsTr("плюсики"), "4"], [qsTr("искры"), "5"], [qsTr("зажмурились ><"), "6"]]) },
            { t: qsTr("Загрузки"), h: qsTr("Ход загрузок из браузера"), k: "toggle", id: "overlay/notch_downloads", def: "1" },
            { t: qsTr("Устройства звука"), h: qsTr("Что подключилось и где сейчас играет звук"), k: "toggle", id: "overlay/notch_devices", def: "1" },
            { t: qsTr("Текст песен"), h: qsTr("Караоке по буквам рядом с плеером"), k: "toggle", id: "overlay/notch_lyrics", def: "1" },
            { t: qsTr("Строка песни в покое"), h: qsTr("Пока играет музыка — вместо часов в маленьком островке"), k: "toggle", id: "overlay/notch_idle_lyrics", def: "1", show: ["overlay/notch_lyrics", "1"] },
            { t: qsTr("Сдвиг текста песни"), h: qsTr("Если слова спешат — двигай вправо, отстают — влево"), k: "slider", id: "overlay/lyric_offset", def: "0", min: -1000, max: 1000, fmt: qsTr("%1 мс"), more: true, show: ["overlay/notch_lyrics", "1"] },
            { t: qsTr("Удаление файлов"), h: qsTr("Перетащи файл на островок — удалится насовсем"), k: "toggle", id: "overlay/notch_shelf", def: "1", compact: true },
            { t: qsTr("Раскладка в островке"), k: "toggle", id: "overlay/notch_layout", def: "1", compact: true },
            { t: qsTr("Зарядка"), k: "toggle", id: "overlay/notch_power", def: "1", compact: true },
            { t: qsTr("Секундомер"), k: "toggle", id: "overlay/notch_stopwatch", def: "1", compact: true } ] },

        pie: { name: qsTr("Круговое меню"), about: qsTr("Любимые программы вокруг курсора"), headToggle: "pie/enabled", rows: [
            { t: qsTr("Что в круговом меню"), h: qsTr("«+» — добавить, папка открывает свой круг, тащи — порядок"), k: "pie", wide: true },
            { t: qsTr("Чем открывать круговое меню"), k: "hotkey", id: "pie/trigger", def: "0|m|3", owner: 10 },
            { t: qsTr("Открывать коротким нажатием"), h: qsTr("Например, касание тачпада тремя пальцами"), k: "toggle", id: "pie/tap_open", def: "0" } ] },

        keys: { name: qsTr("Особые клавиши"), about: qsTr("Мышь поверх игры и свои сочетания для игр"), rows: [
            { t: qsTr("Мышь поверх игры"), h: qsTr("Зажми сочетание — игра отпустит курсор и раскроется островок: можно переключить трек без Alt+Tab"), k: "toggle", id: "keys/mouse", def: "1" },
            { t: qsTr("Сочетание для мыши"), h: qsTr("Держишь — мышь свободна, отпустил — снова в игре"), k: "hotkey", id: "keys/mouse_key", def: "1|k|192", owner: 20, show: ["keys/mouse", "1"] },
            { t: qsTr("Своё сочетание 1"), h: qsTr("Зажми — действие повторяется, пока держишь"), k: "hotkey", id: "keys/bind1_key", def: "", owner: 21 },
            { t: qsTr("Что делает сочетание 1"), k: "combo", id: "keys/bind1_do", def: "wheel_down", w: 240, o: acts },
            { t: qsTr("Где работает сочетание 1"), h: qsTr("Имя программы или игры, например «cs2» или «firefox». Пусто — везде"), k: "text", id: "keys/bind1_app", ph: qsTr("везде"), w: 200 },
            { t: qsTr("Своё сочетание 2"), h: qsTr("Зажми — действие повторяется, пока держишь"), k: "hotkey", id: "keys/bind2_key", def: "", owner: 22 },
            { t: qsTr("Что делает сочетание 2"), k: "combo", id: "keys/bind2_do", def: "wheel_down", w: 240, o: acts },
            { t: qsTr("Где работает сочетание 2"), h: qsTr("Имя программы или игры, например «cs2» или «firefox». Пусто — везде"), k: "text", id: "keys/bind2_app", ph: qsTr("везде"), w: 200 },
            { t: qsTr("Своё сочетание 3"), h: qsTr("Зажми — действие повторяется, пока держишь"), k: "hotkey", id: "keys/bind3_key", def: "", owner: 23 },
            { t: qsTr("Что делает сочетание 3"), k: "combo", id: "keys/bind3_do", def: "wheel_down", w: 240, o: acts },
            { t: qsTr("Где работает сочетание 3"), h: qsTr("Имя программы или игры, например «cs2» или «firefox». Пусто — везде"), k: "text", id: "keys/bind3_app", ph: qsTr("везде"), w: 200 },
            ...(Qt.platform.os === "linux" ? [{ t: qsTr("Доступ к клавиатуре и мыши"), h: qsTr("Нужен в Linux: Wayland не показывает программам чужие нажатия. Попросит пароль. Читать нажатия смогут программы, запущенные от твоего имени, пока ты за компьютером"), k: "button", b: qsTr("разрешить"), act: "inputAccess", status: "input", }] : []) ] },

        translate: { name: qsTr("Переводчик экрана"), about: qsTr("Выдели текст на экране — рядом появится перевод"), headToggle: "translate/enabled", rows: [
            { t: qsTr("Сочетание для перевода"), k: "hotkey", id: "translate/hotkey", def: "2|k|84", owner: 1 },
            { t: qsTr("Переводить на"), k: "combo", id: "translate/lang", def: "ru", src: "languages" },
            { t: qsTr("Как переводить"), k: "seg", id: "translate/engine", def: "fast", o: opts([[qsTr("быстро"), "fast"], [qsTr("нейросетью"), "ai"]]) },
            { t: qsTr("Попробовать"), k: "button", b: qsTr("перевести область"), act: "translateNow" } ] },

        search: { name: qsTr("Поиск по выделению"), about: qsTr("Выдели что угодно на экране — найду и отвечу на вопрос"), headToggle: "search/enabled", rows: [
            { t: qsTr("Сочетание для поиска"), k: "hotkey", id: "search/hotkey", def: "2|k|83", owner: 2 },
            { t: qsTr("Попробовать"), k: "button", b: qsTr("искать по выделению"), act: "searchNow" } ] },

        shot: Qt.platform.os === "windows"
            ? { name: qsTr("Снимок области"), about: qsTr("Ctrl+Alt — выдели часть экрана, снимок сразу в буфере обмена"), headToggle: "screenshot/chord", rows: [
            { t: qsTr("Сочетание"), h: qsTr("Нажми Ctrl и Alt вместе и отпусти, ничего больше не трогая"), k: "info", text: "Ctrl + Alt" },
            { t: qsTr("Куда попадает снимок"), h: qsTr("Вставь его куда угодно через Ctrl+V"), k: "info", text: qsTr("буфер обмена") },
            { t: qsTr("Попробовать"), k: "button", b: qsTr("снять область"), act: "shotNow" } ] }
            // в Linux «Ctrl и Alt без клавиши» поймать нельзя — обычное сочетание, по умолчанию Ctrl+Alt+S
            : { name: qsTr("Снимок области"), about: qsTr("Выдели часть экрана — снимок сразу в буфере обмена"), headToggle: "screenshot/chord", rows: [
            { t: qsTr("Сочетание для снимка"), k: "hotkey", id: "screenshot/hotkey", def: "3|k|83", owner: 3 },
            { t: qsTr("Куда попадает снимок"), h: qsTr("Вставь его куда угодно через Ctrl+V"), k: "info", text: qsTr("буфер обмена") },
            { t: qsTr("Попробовать"), k: "button", b: qsTr("снять область"), act: "shotNow" } ] },

        load: { name: qsTr("Окно нагрузки"), about: qsTr("FPS, процессор и память поверх игр"), headToggle: "overlay/res", rows: [
            { t: qsTr("Блоки"), h: qsTr("Каждый блок — своё окошко со своими показателями"), k: "res", wide: true },
            { t: qsTr("Сквозь мышь"), h: qsTr("Окно не мешает щелчкам — двигать нельзя"), k: "toggle", id: "overlay/pinned", def: "0" },
            { t: qsTr("Подробность"), k: "seg", id: "overlay/res_detail", def: "1", o: opts([[qsTr("базовый"), "0"], [qsTr("стандартный"), "1"], [qsTr("подробный"), "2"]]) },
            { t: qsTr("В строчку"), k: "toggle", id: "overlay/res_row", def: "0" },
            { t: qsTr("Размер"), k: "slider", id: "overlay/res_scale", def: "100", min: 70, max: 160, fmt: "%1%" },
            { t: qsTr("Прозрачность подложки"), h: qsTr("Цифры всегда остаются чёткими"), k: "slider", id: "overlay/opacity", def: "85", min: 20, max: 100, fmt: "%1%", more: true },
            { t: qsTr("Точный FPS"), h: qsTr("Windows спросит разрешение, потом нужно перезайти"), k: "button", b: qsTr("разрешить"), act: "fpsExact", status: "fps", more: true } ] }
    })

    // список вкладок: группы страниц; tools — карточки с выключателем
    readonly property var appGroups: [
        { caption: qsTr("Основное"), pages: ["voice", "ai", "avi", "aviact", "look", "widgets"] },
        { caption: qsTr("Связь"), pages: ["phone", "security"], half: true },
        { caption: qsTr("Ещё"), pages: ["general", "about"], half: true } ]
    readonly property var overlayGroups: [
        { caption: qsTr("Инструменты поверх других окон"), pages: ["island", "pie", "keys", "translate", "search", "shot"] },
        { caption: qsTr("Общее"), pages: ["load"], allToggle: true } ]
}
