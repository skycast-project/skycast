#!/usr/bin/env python3
"""Генерирует src/bus_stops_yar.h — таблицу остановок Ярославля для работы без роутера.

Источник: https://api.yarobl.dtpax.ru/api/client/v1/stations
Запуск:  python tools/gen_bus_stops.py
"""
import json
import os
import urllib.request

URL = "https://api.yarobl.dtpax.ru/api/client/v1/stations"
HEADERS = {"User-Agent": "okhttp/4.12.0", "Accept": "application/json"}
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                   "src", "bus_stops_yar.h")


def fetch():
    req = urllib.request.Request(URL, headers=HEADERS)
    with urllib.request.urlopen(req, timeout=60) as r:
        return json.loads(r.read().decode("utf-8", "ignore"))


def main():
    data = fetch()
    yar = [s for s in data if s.get("location_id") == 19 and (s.get("name") or "").strip()]
    yar.sort(key=lambda s: s["name"].lower())

    lines = [
        "// Автоматически сгенерировано tools/gen_bus_stops.py",
        "// Остановки Ярославля (location_id = 19): id + название. Нужно для работы без роутера.",
        "#pragma once",
        "#include <stdint.h>",
        "",
        "struct BusStopRef { uint32_t id; const char* name; };",
        "",
        "static const BusStopRef kBusStopsYar[] PROGMEM = {",
    ]
    for s in yar:
        name = s["name"].strip().replace('"', '\\"')
        lines.append('  {%d, "%s"},' % (int(s["station_id"]), name))
    lines += [
        "};",
        "",
        "static const uint16_t kBusStopsYarCount = %d;" % len(yar),
        "",
    ]
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print("остановок: %d, файл: %s (%d байт)" % (len(yar), OUT, os.path.getsize(OUT)))


if __name__ == "__main__":
    main()
