# Flowerstore — импорт заказа маркетплейса и выдача на кассе

Менеджер загружает заказ в веб-админке, кассир выдает его на кассе. Оба клиента
работают с одним API (`backend/`), состояние заказа хранится на сервере.

Источник правды по сценарию: `task/task.md`, данные: `task/marketplace-order.json`.

## Запуск

### Backend (Go + SQLite)

Требования: Go 1.26+, make.

```bash
make back-run                          # собрать в bin/ и запустить: :8080, БД bin/flowerstore.db
make back-run ADDR=:9090 DB=/tmp/x.db  # свои адрес и путь к БД
curl localhost:8080/healthz
```

### Web (Angular)

Требования: Node 22+, npm.

```bash
make web-run   # http://<host>:4200, слушает 0.0.0.0 — видно с другой машины
```

API находится сам: `http://<тот же хост>:8080`, переопределить — `?api=http://host:8080`.
Экран: выбор файла → «Загрузить заказ» это и есть отправка файла, список, «Обновить».

### касса (Qt) — позже

## API

| Метод | Путь | Ответ |
|---|---|---|
| `POST` | `/api/orders/import` | импорт файла `marketplace-order.json` как есть; `201` — все заказы новые, `200` — иначе |
| `GET` | `/api/orders` | список заказов |
| `GET` | `/api/orders/{id}` | один заказ (сверка состояния), `404` — нет такого |
| `POST` | `/api/orders/{id}/issue` | выдача, идемпотентна; `result: issued \| already_issued` |

Импорт отвечает одной формой:

```json
{"created": ["MP-1001"], "existed": [], "orders": [{"id": "MP-1001", "status": "NEW", ...}]}
```

Создание от дубля отличается кодом (`201` vs `200`) и массивами
`created`/`existed`. Статус заказа: `NEW` («Новый»), `ISSUED` («Выдан»).
Входной `status` из файла игнорируется: созданный заказ всегда `NEW`.

## Проверки (backend, без клиентов)

Автотесты (сценарий, гонка, идемпотентность, потеря ответа):

```bash
make back-test
```

Основной сценарий:

```bash
curl -X POST localhost:8080/api/orders/import -d @task/marketplace-order.json  # 201, created
curl localhost:8080/api/orders                                                 # 1 заказ, NEW
curl -X POST localhost:8080/api/orders/MP-1001/issue                            # 200, ISSUED
curl -X POST localhost:8080/api/orders/import -d @task/marketplace-order.json  # 200, existed, статус ISSUED
```

Два импорта одновременно на пустую базу (ответы: один `201`, второй `200`, в БД ровно 1 строка):

```bash
rm -f bin/flowerstore.db*
curl -X POST localhost:8080/api/orders/import -d @task/marketplace-order.json &
curl -X POST localhost:8080/api/orders/import -d @task/marketplace-order.json &
wait
curl localhost:8080/api/orders
```

Потеря ответа после сохраненной выдачи (для будущей сверки в кассе).
`?chaos_drop=1` сохраняет выдачу, но рвет соединение без ответа:

```bash
curl -v -X POST 'localhost:8080/api/orders/MP-1001/issue?chaos_drop=1'  # обрыв, ответа нет
curl localhost:8080/api/orders/MP-1001                                 # сверка: уже ISSUED
```

## Где обеспечиваются гарантии и почему держатся при параллельных запросах

Все гарантии — на сервере, клиенты только показывают ответ сервера.

* **Один заказ на внешний ID.** `orders.external_id` — `PRIMARY KEY`.
  Импорт — один атомарный `INSERT ... ON CONFLICT(external_id) DO NOTHING`,
  без предварительного `SELECT` в коде. Два запроса, пришедшие до создания
  записи, сериализуются в SQLite (WAL + `busy_timeout`), один вставляет строку,
  второй упирается в конфликт и читает уже созданную (`existed`).
  Проверка «есть ли такой?» в Go-коде так не сработала бы — между `SELECT`
  и `INSERT` пролез бы второй запрос.
* **Импорт не затирает выдачу.** Ветка конфликта — `DO NOTHING`, а не
  `DO UPDATE status='NEW'`. Поэтому импорт, пришедший одновременно с выдачей
  существующего заказа, его не трогает; итог после успешной выдачи — `ISSUED`.
* **Выдача сохраняется и идемпотентна.** Один атомарный
  `UPDATE ... SET status='ISSUED' WHERE external_id=? AND status='NEW'`
  (метка `issued_at` ставится только на первом переходе через `COALESCE`).
  Повторная команда читает ту же строку и возвращает тот же `ISSUED`
  (`result: already_issued`). Текущее состояние всегда можно перечитать
  через `GET /api/orders/{id}` — на этом построена сверка в кассе
  после потери ответа.

## Ограничения

* Выдача неизвестного ID — `404` (выдавать можно только импортированный заказ).
* Магазин один, отдельного справочника нет — по заданию достаточно.
* Позиции заказа хранятся JSON-текстом, отдельной таблицы нет — экранам
  нужны только состав и статус.
