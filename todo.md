# Polysploit — TODO / разбор полётов (14.12.2026)

## Состояние на 14.12

- Декомпилятор v2, структуры под Luau 0.640 клиента 2.0.29. Живая проверка: простые функции и
  циклы декомпилируются, файлы `.lua`/`.luau` пишутся в `workspace`.
- `pcall` — своя C-функция, живая проверка `pcall=true,5`.
- Выгрузка: `Unload` снимает хуки и гасит оверлей, модуль остаётся в памяти;
  `FreeLibrary` из инжектора убран. В игре ещё не проверено.
- Хуки `PolyWndProc` и `Present`/`WndProc` обёрнуты от исключений (краш `0xC000041D`).
- ENet: перехват `ws2_32` (`sendto`/`recvfrom`/`send`/`recv`), API `enetstart`/`enetget`/
  `enetclear`/`enetstop`/`enetsendraw`. Захват проверен, сервер `78.46.41.76:5003`/`5006`.
  Входящие пакеты не ловятся, тело зашифровано клиентом.
- Открыто: расшифровка ENet (хук внутри exe), проверка `enetsendraw` и выгрузки в игре.
- Якоря реверса: код ENet `0x14047F6CC`, строка обработчика методов `0x1451227F4`.
- Правка метатаблиц `NetMessage`/`NetworkEvent` роняет клиент — не делать.

---

# Разбор полётов (13.10.2026, вечер)

Цель: перечисление и дамп Lua-скриптов текущей сессии Polytoria **без реждойна**.
Финальный API — только стандартные имена: `getscripts()`, `decompile(x)`, `getscriptbytecode(x)`
(`x` = функция или инстанс скрипта). Нестандартное (`runmain`, `setscriptlog`, `getbytecode`) удалено.

## P0-1. ENUM-job падает за ~2 мс (ok=0) — текст ошибки НЕИЗВЕСТЕН

Последний прогон (`x64\Release\workspace\joblog.txt`):
```
[18:26:26.157] subclass ok hwnd=0x...1F0A6A
[18:26:26.159] remote: posted, waiting
[18:26:26.167] main: job start kind=0
[18:26:26.169] main: job end ok=0 rr=0
[18:26:26.169] remote: wait done ok=0
```
`rr=0` = без SEH-исключения, т.е. одна из строковых ошибок `RunMainJobImpl` (не краш внутри job).
Кандидаты: `FAIL newthread` / `FAIL load ...` / `FAIL resume|yield` / `FAIL xmove unavailable`.
Закрытие: в сборке 18:29 добавлена строка `main: job msg: ...` (первые 200 символов результата).
Следующий прогон `getscripts()` сам напечатает причину — взять её из joblog.

## P0-2. Тихий краш игры после прогона (18:26)

Без WER-события (последнее игровое — 17:02 `0xC0000409` в ucrtbase).
Кандидаты:
- Недобитый GC-UAF: remote-T теперь рутится (`LGameTopGuard`), но передача таблицы через
  `lua_xmove` + последующий возврат могли повредить кучу (барьеры xmove) — смерть отложенная.
- Ошибка в `RunMainJobImpl` оставила мусор (маловероятно — пути возврата чистые).
- Естественный краш клиента (были и вчера на старом DLL без нового кода).
- Сработка детура autoload на естественной загрузке (чтения Proto + декомпиляция в SEH).
Закрытие: смотреть `main: job msg` + повторить минимальный `getscripts` (без dump-цикла).
Если падает уже на нём — виноват ENUM/xmove; если только на dump-цикле — виноват instance-путь
(`.Source`/recompile).

## P1. Сабкласс слетает между вызовами — ПОКРЫТО

Окно пересоздалось прямо между прогонами (`0x240D6A` → `0x1F0A6A`), старый пост уходил в пустоту
(вечное `Executing...` + повисший remote-поток держал замок точек входа).
Покрыто: verify-before-post (`GetWindowLongPtrW`), таймаут ожидания 30 с с безопасным abandon
(job утекает байтами, замок отпускается штатным возвратом), маркеры `posted`/`wait done`/`TIMEOUT`
в joblog. Старый висяк лечится только unload → attach (замок старой маппинг-таблицы мёртв навсегда).

## Проверенные факты (не трогать)

- Помпа работает: subclass → post → старт/финиш job в главном потоке (3 мс).
- GUI-краш 16:41 (`Polysploitlib.dll_unloaded`, DEP) — исправлен гейтом `HostIsGameProcess`
  + удержанием референса модуля в воркере. Новых дампов GUI нет.
- Обход дерева из инжектированного потока = смерть (`0xC0000409` дважды: рекурсивный и budgeted
  на ReplicatedStorage). Никогда больше не читать дерево с remote-треда.
- Дедлок runmain (remote держал `g_luaLock` через ожидание, main его же брал) — исправлен:
  main-side замок не берёт, сериализация — удержанием на entry-point'ах.
- Игра грузит скрипты только через `luau_load` (`lua_load` в экспортах нет) — хук autoload на верной функции.

## Диагностика

- `x64\Release\workspace\joblog.txt` — `subclass ok` / `posted, waiting` / `job start kind=N`
  (`0`=enum, `1`=instance source) / `job end ok=N rr=N` / `job msg: ...` / `wait done` / `TIMEOUT`.
  `start` без `end` = смерть внутри job; `posted` без `start` = недопоставка (окно/помпа).
- Event Viewer → Журнал приложений, Id 1000: `0xC0000409` = fail-fast движка (гонка);
  `Polysploitlib.dll_unloaded` = use-after-free worker-треда (исправлено);
  отсутствие события + тихая смерть = VM-внутренности/GC.
- CrashDumps WER для игры не работают (перехват Crashpad/Sentry) — дампов нет, только события.

## Карта кода (Polysploitlib\dllmain.cpp)

- Pump: `PolyWndProc` / `FindGameWindow` / `EnsureSubclass` / `MainCallBegin` / `MainCallRun`
  / `RunMainJobImpl` (kind switch) / `RunMainJobSEH` (STOP/RESTART GC, без лока).
- API: `getscripts_func` (компиляция чанка in-game compiler + job), `decompile_func`,
  `getscriptbytecode_func` (function-путь + instance-путь через `JOB_INSTANCE_SOURCE`).
- Кросс-тред передача: `my_xmove` (таблица назад / инстанс туда), строки — копированием.
- Безопасность: `LGameTopGuard` (рут тредов), `LuaGuard` (сериализация entry-point'ов),
  SEH-обёртки (`get_closure_proto`, `call_luau_dump`, `call_internal_decompile`, `RunMainJobSEH`).
- Логгер: хук `luau_load` (MinHook) → `workspace\autoload\NNN_name.luau/.lua`, всегда вкл,
  кап 300 / 2 МБ, дедуп FNV-1a, свои чанки (`=s/=menu/=enum/=src`) отсекаются.
- `DrawingLib.cpp`: толерантность `MH_Initialize` к `ALREADY_INITIALIZED` (иначе оверлей
  ломается о наш хук и наоборот).

## Следующие шаги

1. Прогон `local s, err = getscripts() print(...)` + хвост joblog (там теперь `job msg`).
2. По тексту msg — точечный фикс (load/resume/xmove/newthread).
3. Если ENUM зелёный, а падает dump-цикл — виноват instance-путь, смотреть его.
4. Долгосрочно: `hookfunction` — стаб; кадровый хук под main-thread выполнение без окна.

## Хроника падений

| Время | Сигнатура | Статус |
|---|---|---|
| 12.10 18:54–19:05 (×3) | game, старый DLL | до наших изменений, причина — обходы дерева |
| 13.10 16:41:06 | GUI, `Polysploitlib.dll_unloaded`, DEP | исправлено (гейт + референс) |
| 13.10 16:41:10/13 | game, `0xC0000409` в Polytoria.dll | обход дерева с remote-треда |
| 13.10 17:02:13 | game, `0xC0000409` в ucrtbase+0xa527e | budgeted-обход ReplicatedStorage |
| 13.10 ~18:0x | game, тихо, без события | предположительно GC-UAF job-треда → частично покрыто рутингом |
| 13.10 18:26 | getscripts ок=0 за 2мс + тихий краш следом | ОТКРЫТО (P0-1, P0-2) |
