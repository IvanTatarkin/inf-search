# Запуск распределённой БД: PostgreSQL 17, основной узел (порт 5440) + потоковая реплика (порт 5441).
# При первом запуске создаёт оба узла: initdb для основного, pg_basebackup для реплики.
# Запуск из корня проекта:  powershell -ExecutionPolicy Bypass -File pgcluster\start_cluster.ps1
#
# PostgreSQL под Windows не работает с не-ASCII путями (например, «Пользователь»),
# поэтому все пути переводятся в короткие имена 8.3 (C:\Users\73B5~1\...).
$root = Split-Path $PSScriptRoot -Parent
$fso = New-Object -ComObject Scripting.FileSystemObject
function Short($p) { New-Item -ItemType Directory -Force $p | Out-Null; return $fso.GetFolder($p).ShortPath }

$bin = $env:PGBIN
if (-not $bin) { $bin = "$env:LOCALAPPDATA\Programs\pg17\pgsql\bin" }
if (-not (Test-Path "$bin\postgres.exe")) { throw "PostgreSQL не найден в $bin (задайте переменную PGBIN)" }
$bin = $fso.GetFolder($bin).ShortPath
$pg = Short "$root\data\pg"
$primary = "$pg\primary"
$replica = "$pg\replica"
$env:PGUSER = "postgres"

function Is-Running($dir) {
    if (-not (Test-Path "$dir\postmaster.pid")) { return $false }
    cmd /c "`"$bin\pg_ctl.exe`" status -D `"$dir`" >nul 2>&1"
    return $LASTEXITCODE -eq 0
}

# ---- основной узел
if (-not (Test-Path "$primary\PG_VERSION")) {
    Write-Host "== initdb: основной узел"
    if (Test-Path $primary) { Remove-Item $primary -Recurse -Force }
    cmd /c "`"$bin\initdb.exe`" -D `"$primary`" -U postgres --auth=trust -E UTF8 --locale=C >`"$pg\initdb.log`" 2>&1"
    if ($LASTEXITCODE) { Get-Content "$pg\initdb.log"; throw "initdb завершился с ошибкой" }
    Add-Content "$primary\postgresql.conf" @"

# --- распределённая БД (ЛР2)
port = 5440
listen_addresses = '127.0.0.1'
wal_level = replica
max_wal_senders = 5
max_replication_slots = 5
hot_standby = on
"@
}
if (-not (Is-Running $primary)) {
    cmd /c "`"$bin\pg_ctl.exe`" -D `"$primary`" -l `"$pg\primary.log`" -w start >nul 2>&1"
    if ($LASTEXITCODE) { Get-Content "$pg\primary.log" -Tail 20; throw "основной узел не запустился" }
}
Write-Host "основной узел: 127.0.0.1:5440"
$has = & "$bin\psql.exe" -h 127.0.0.1 -p 5440 -d postgres -tAc "SELECT 1 FROM pg_database WHERE datname='ir'"
if (-not $has) { & "$bin\createdb.exe" -h 127.0.0.1 -p 5440 ir; Write-Host "создана база ir" }

# ---- реплика: копия основного узла + слот репликации, далее получает WAL потоком
if (-not (Test-Path "$replica\PG_VERSION")) {
    Write-Host "== pg_basebackup: реплика"
    if (Test-Path $replica) { Remove-Item $replica -Recurse -Force }
    cmd /c "`"$bin\pg_basebackup.exe`" -h 127.0.0.1 -p 5440 -D `"$replica`" -R -X stream -C -S replica1 2>&1"
    if ($LASTEXITCODE) { throw "pg_basebackup завершился с ошибкой" }
    Add-Content "$replica\postgresql.auto.conf" "port = 5441"
}
if (-not (Is-Running $replica)) {
    cmd /c "`"$bin\pg_ctl.exe`" -D `"$replica`" -l `"$pg\replica.log`" -w start >nul 2>&1"
    if ($LASTEXITCODE) { Get-Content "$pg\replica.log" -Tail 20; throw "реплика не запустилась" }
}
Write-Host "реплика:       127.0.0.1:5441"
& "$bin\psql.exe" -h 127.0.0.1 -p 5440 -d postgres -c "SELECT application_name, client_addr, state, sync_state FROM pg_stat_replication"
