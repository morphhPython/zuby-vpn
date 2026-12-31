<p align="center">
  <img src="docs/logo.png" width="140" alt="Зубы VPN">
</p>

<h1 align="center">Зубы VPN</h1>

<p align="center">
  <b>Тёмное жидкое стекло, реальный туннель.</b><br>
  Qt 6 / QML клиент вокруг движка <a href="https://github.com/SagerNet/sing-box">sing-box</a> 1.14.12<br>
  VLESS · VMess · Shadowsocks · Trojan · Hysteria2 · TUIC
</p>

<p align="center">
  <a href="https://github.com/morphhPython/zuby-vpn/actions/workflows/build.yml"><img src="https://github.com/morphhPython/zuby-vpn/actions/workflows/build.yml/badge.svg" alt="Build"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-66DBFF?style=flat-square" alt="MIT"></a>
  <img src="https://img.shields.io/badge/Qt-6.7%2B-A48BFF?style=flat-square&logo=qt&logoColor=white" alt="Qt 6.7+">
  <img src="https://img.shields.io/badge/sing--box-1.14.12-4AE3A8?style=flat-square" alt="sing-box 1.14.12">
  <img src="https://img.shields.io/badge/platform-Linux%20%7C%20Windows-F3F6FF?style=flat-square" alt="Linux | Windows">
  <img src="https://img.shields.io/badge/версия-1.1.1-FFC56E?style=flat-square" alt="v1.1.1">
</p>

<p align="center">
  <img src="docs/screenshots/main-proxy.png" width="900" alt="Главный экран">
</p>

---

## Что это

**Зубы VPN** — тонкий нативный клиент к `sing-box`: сам движок делает всю сетевую
работу, клиент управляет им через Clash API и рисует интерфейс на QML с
шейдерами жидкого стекла. Никакого Electron, никакого облака — один бинарник,
один JSON-конфиг, локальный control-API.

- **Реальный туннель.** TUN-интерфейс (`zuby0`) с auto-route или локальный
  mixed-прокси `127.0.0.1:2080` — переключатель в настройках.
- **Живые серверы из коробки.** Встроенный набор из **388 проверенных**
  конфигов (shadowsocks / vless / vmess / hysteria2), собранный двумя
  последовательными live-тестами (gstatic 204 + discord.com). Лежит в qrc,
  читается офлайн, удалить нельзя.
- **Умное автоподключение.** Пинг всех серверов ускорен (128 TCP + 32 delay
  параллельно); при нажатии «Подключить» клиент цепляется к первому живому
  серверу и добирает лучшего фоном, не заставляя ждать весь список.
- **Watchdog и failover.** Каждые 10 секунд активный сервер проверяется через
  Clash `/delay`; два промаха подряд — сервер помечается мёртвым, клиент сам
  уходит на лучший резервный, а если резервных нет — сразу запускает фоновый
  пинг и переключается на первый живой, не дожидаясь конца перебора. При
  падении движка — до трёх автоперезапусков за 90 секунд.
- **Живая лента серверов.** В приложении по умолчанию есть подписка
  «Живая лента · свежие серверы»: она тянет
  `feed/servers.txt` из этого репозитория и обновляется сама каждые 20 минут
  в фоне, без разрыва активного подключения (новый список применяется при
  следующем переподключении). Список не копится — туда попадают только
  серверы, которые прямо сейчас прошли проверку трафиком.
- **Сборщик ленты `zuby-feed`.** Отдельный headless-бинарь (Linux/Windows):
  тянет публичные подписки из `feed_sources.txt`, парсит их тем же
  `parseConfigUri`, отсекает по TCP, гоняет двойной Clash `/delay`-тест через
  `sing-box`, сортирует по задержке и коммитит живой список в
  `feed/servers.txt` через GitHub API. Крутится в цикле (по умолчанию раз в
  15 минут) на домашнем ноуте/сервере.
- **Живучий парсер.** Один битый outbound клал весь конфиг sing-box — теперь
  `parseConfigUri` нормализует `xtls-rprx-vision-udp443`, требует `pbk` для
  REALITY, отбрасывает неподдерживаемые flow/xhttp. Плюс каждый конфиг
  прогоняется через `sing-box check` до старта, битые выкидываются по одному.
- **Безопасность по умолчанию.** `engine.json` / `tun.json` — права `0600`;
  порты выбираются динамически (`pickPort`); clash-секрет случайный 32-hex на
  запуск; pid-файл в рабочей директории, а не в `/run`.
- **Неблокирующий UI.** `detectTun` и `stopTun` асинхронные, sudo-запросы не
  вешают event loop; Windows-аргументы `Start-Process` экранируются.
- **Жидкое стекло.** Свой `ShaderEffect`: линзовое преломление по кромке,
  хроматическая аберрация, верхний блик, бегущий блик, rim-light, зерно;
  фон — ночной индиго с медленными аврора-пятнами и каустикой.

## Скачать

Готовые сборки — в [Releases](https://github.com/morphhPython/zuby-vpn/releases).

| Файл | Что это | Как запускать |
|---|---|---|
| `zuby-vpn-1.1.1-x86_64.AppImage` | Linux, самодостаточный бинарник: Qt, QML-модули и `sing-box` внутри. Нужен только FUSE2/`--appimage-extract-and-run`. | `chmod +x zuby-vpn-1.1.1-x86_64.AppImage && ./zuby-vpn-1.1.1-x86_64.AppImage` |
| `zuby-vpn-1.1.1-linux-x86_64.tar.gz` | Linux, портативная папка: `zuby-vpn` + `zuby-feed` + `sing-box` + `.desktop` + иконка. Требует системный Qt 6.7+. | `tar -xzf … && ./zuby-vpn-1.1.1-linux-x86_64/zuby-vpn` |
| `zuby-vpn-1.1.1-windows-x64.zip` | Windows 10/11 x64: `zuby-vpn.exe`, `zuby-feed.exe`, Qt runtime, QML-модули, `bin\sing-box.exe`. | распаковать и запустить `zuby-vpn.exe` |

Сборки для Linux и Windows автоматически делает GitHub Actions (`.github/workflows/build.yml`)
на каждый тег `v*`: AppImage, tar.gz, Windows zip и `SHA256SUMS` прикрепляются к релизу.

Проверка контрольных сумм: `sha256sum -c SHA256SUMS` (файл лежит в релизе).

## Живая лента и сборщик серверов

Клиенты подписаны на `https://raw.githubusercontent.com/morphhPython/zuby-vpn/main/feed/servers.txt`.
Чтобы лента не зарастала мёртвыми серверами, её обновляет `zuby-feed` на
всегда включённой машине (ноутбук/домашний сервер):

```bash
# Linux
scripts/install-feed-linux.sh /path/to/zuby-vpn-folder ~/.config/zuby-feed/token

# Windows (PowerShell, из распакованного релиза)
powershell -ExecutionPolicy Bypass -File scripts\install-feed-windows.ps1
```

Токен GitHub (fine-grained, права `Contents: Read and write` на этот репозиторий)
кладётся в файл `token` (Linux: `~/.config/zuby-feed/token`,
Windows: `%USERPROFILE%\.zuby-feed\token`). Сборщик:

1. Качает все подписки из `feed_sources.txt`.
2. Парсит `vless/vmess/trojan/ss/hy2/tuic` тем же парсером, что и клиент.
3. Отсекает недоступные `host:port` быстрым TCP-префильтром.
4. Поднимает локальный `sing-box` с Clash API и гоняет `/delay` к
   `https://www.gstatic.com/generate_204` в два прохода (первый — живость,
   второй — стабильность и сортировка по задержке).
5. Пишет до 400 лучших серверов в `feed/servers.txt` и коммитит через GitHub
   Contents API (если содержимое не изменилось — коммита нет).

Ручной запуск:

```bash
./build/zuby-feed --sources feed_sources.txt --out feed/servers.txt \
  --publish --token-file ~/.config/zuby-feed/token --max 400 --concurrency 128
```

Для TUN на Linux нужен `sudo -n true` без пароля (обычно: `echo "$USER ALL=(ALL) NOPASSWD: /usr/bin/true" | sudo tee /etc/sudoers.d/zuby` или запуск от root).
Если TUN не нужен — включи в настройках «Прокси-режим»: локальный `127.0.0.1:2080` (или свободный порт), без root.

## Скриншоты

| Пинг и выбор сервера | TUN-туннель |
|---|---|
| ![Пинг](docs/screenshots/main-ping.png) | ![TUN](docs/screenshots/main-tun.png) |

## Быстрый старт

```bash
git clone https://github.com/<you>/zuby-vpn.git
cd zuby-vpn
scripts/fetch-singbox.sh            # скачает sing-box 1.14.12 в bin/sing-box
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/zuby-vpn
```

Требования: **Qt 6.7+** (`Core Gui Quick QuickControls2 Network WebSockets Svg ShaderTools`),
CMake 3.21+, компилятор C++20, Ninja (или Make). Для TUN на Linux — `sudo -n`
без пароля (или запуск от root); на Windows — UAC-запрос.

### Windows

```powershell
# скачать sing-box-windows-amd64.zip с github.com/SagerNet/sing-box/releases
# распаковать sing-box.exe в bin\sing-box.exe
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Бинарь движка ищется рядом с приложением (`bin/sing-box[.exe]`), в
`~/.config/zuby/zuby-vpn/bin/sing-box`, либо задаётся через переменную
`ZUBY_SINGBOX`.

## Сборка из исходников

| Что | Команда |
|---|---|
| Конфигурация | `cmake -S . -B build -G Ninja` |
| Сборка | `cmake --build build` |
| Тесты | `cd build && ctest --output-on-failure` |
| Тест на реальном пуле | `./build/zuby-test-parse assets` |
| Скриншот без диалога | `./build/zuby-vpn --shot out.png --shot-delay 4000` |
| Автоподключение при старте | `./build/zuby-vpn --auto-connect` |

Строгие флаги: `-Wall -Wextra -Wpedantic` (MSVC `/W4 /permissive- /utf-8`).
`zuby-test-parse` прогоняет 1276 проверок парсера, движкового конфига и
фильтра модели, плюс `sweep <dir>` по сырым дампам подписок.

## Архитектура

```
src/main.cpp              QGuiApplication, QML-загрузка, --shot/--auto-connect
src/appcontroller.{h,cpp} контроллер: подписки, пинг-пайплайн, автовыбор,
                          watchdog, reconnect, TUN/proxy переключение
src/engine.{h,cpp}        процесс sing-box: start/stop, checkConfig, Clash API,
                          delayTest, selectProxy, traffic, exit-IP probe
src/configparser.{h,cpp}  парсер vless/vmess/ss/trojan/hy2/tuic -> outbound JSON
src/singbox.{h,cpp}       сборка engine.json и tun.json (fragment, mux, DNS)
src/servermodel.{h,cpp}   QAbstractListModel + QSortFilterProxyModel (поиск/источник)
qml/                      Main.qml, LiquidGlass, GlassPanel, ZBtn, ZField, ZSwitch
shaders/                  glass.frag / bg.frag (+ vert) — жидкое стекло
assets/                   seed_servers.txt (388 URI), маскот-зуб
tests/test_parse.cpp      парсер + engine-config + model-filter
```

**Конфиг движка** (`~/.config/zuby/zuby-vpn/engine/engine.json`): все серверы
как отдельные outbound'ы `s0..sN`, селектор `PROXY`, `direct`, mixed-in на
`127.0.0.1:<port>`, Clash API на loopback с случайным секретом, `route.final =
PROXY`. `fragment` (для обычного TLS, не REALITY) и `mux` включаются опциями
сборки. Файл пишется атомарно с правами `0600`.

**TUN-конфиг** (`tun.json`): `tun`-inbound `zuby0` `172.19.0.1/30`,
`auto_route`, `stack: mixed` (gvisor на Windows), `hijack-dns` + `dns-direct`
1.1.1.1, `ipv4_only`, приватные адреса — `direct`.

**Пинг:** TCP-проба портов (128 потоков, таймаут 900 мс) → Clash
`/proxies/{tag}/delay?timeout=2600&url=https://www.gstatic.com/generate_204`
(32 параллельно). В TUN-режиме TCP-этап пропускается: сокеты процесса уходят в
тот же туннель и дают ложные нули — остаётся только `/delay` изнутри движка.

**Seed-набор:** `assets/seed_servers.txt` — 388 непустых строк-URI, собран
так: все конфиги из подписок проверяются через Clash `/delay` по gstatic 204,
живые повторяются ещё раз, в набор попадают только ответившие дважды.

## Известные ограничения

- **TUN + Mullvad.** Если поверх работающего `sing-box` TUN поднят ещё один
  VPN с собственным firewall (например, Mullvad), их правила режут DNS
  не-свой резолвер (10.64.0.1 через `zuby0` не проходит) — системный DNS
  перестаёт резолвить. Лечится: выключить второй VPN или использовать
  proxy-режим. Сам `zuby-vpn` в одиночку TUN+DNS работает.
- **Публичные бесплатные серверы живут недолго.** 388 штук проверены на момент
  сборки; часть умрёт. Watchdog уходит на резервные, а кнопка «Обновить» в
  подписках добирает свежие. Для стабильности лучше свой сервер или платный
  провайдер.
- **Проверка живости из-под другого exit.** Свип выполнялся из сети с доступным
  204/discord; в РФ-сегменте часть серверов может вести себя иначе.

## Лицензия

[MIT](LICENSE). Движок sing-box — [SagerNet/sing-box](https://github.com/SagerNet/sing-box),
лицензия GPL-3.0; бинарь не входит в репозиторий и скачивается скриптом.
