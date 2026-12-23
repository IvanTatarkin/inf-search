# Остановка обоих узлов распределённой БД (сначала реплика, потом основной узел).
$root = Split-Path $PSScriptRoot -Parent
$fso = New-Object -ComObject Scripting.FileSystemObject
$bin = $env:PGBIN
if (-not $bin) { $bin = "$env:LOCALAPPDATA\Programs\pg17\pgsql\bin" }
$bin = $fso.GetFolder($bin).ShortPath
$pg = $fso.GetFolder("$root\data\pg").ShortPath
foreach ($n in "replica", "primary") {
    cmd /c "`"$bin\pg_ctl.exe`" -D `"$pg\$n`" -m fast -w stop 2>&1"
}
