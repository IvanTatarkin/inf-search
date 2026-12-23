"""Пересоздаёт маленькую демо-базу ir_demo (в том же кластере) для живого показа робота.

Запуск:  py demo/reset_demo.py
Затем:   py crawler.py demo/config_demo.yaml      — прервать Ctrl+C и запустить снова
         py demo/status.py demo/config_demo.yaml  — посмотреть, что в базе
"""
import os
import sys

import yaml

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
os.chdir(ROOT)
import db  # noqa: E402

cfg = yaml.safe_load(open("config.yaml", encoding="utf-8"))["db"]
admin = db.connect(cfg["dsn"].replace("dbname=ir", "dbname=postgres"))
admin.execute("DROP DATABASE IF EXISTS ir_demo WITH (FORCE)")
admin.execute("CREATE DATABASE ir_demo")
c = db.connect(cfg["dsn"].replace("dbname=ir", "dbname=ir_demo"))
c.executescript(db.SCHEMA)
print("база ir_demo пересоздана (пустая); она реплицируется на реплику, как и основная")
