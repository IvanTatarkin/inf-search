# Сборка программ и прогон автотестов (Windows PowerShell).
# Запуск из корня проекта:  powershell -ExecutionPolicy Bypass -File build_and_test.ps1
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot

# g++ из WinGet лежит в C:\Users\Пользователь\... Кириллица в пути ломает ld
# («cannot find -lmingwex: Illegal byte sequence»), поэтому компилятор вызывается
# по короткому имени 8.3 (C:\Users\73B5~1\...).
$gpp = Get-Command g++ -ErrorAction SilentlyContinue
if (-not $gpp) {
    $found = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages" -Recurse -Filter g++.exe -ErrorAction SilentlyContinue |
             Select-Object -First 1
    if (-not $found) { throw "g++ не найден. Установите: winget install BrechtSanders.WinLibs.POSIX.UCRT" }
    $gppPath = $found.FullName
} else {
    $gppPath = $gpp.Source
}
$fso = New-Object -ComObject Scripting.FileSystemObject
$gxx = $fso.GetFile($gppPath).ShortPath
$env:PATH = "$(Split-Path $gxx);$env:PATH"

New-Item -ItemType Directory -Force bin | Out-Null
Write-Host "== сборка"
& $gxx -O2 -std=c++17 -Wall -Wextra -static -o bin\tokenizer.exe tokenizer\tokenizer.cpp
if ($LASTEXITCODE) { throw "ошибка сборки tokenizer" }
& $gxx -O2 -std=c++17 -Wall -Wextra -static -o bin\termfreq.exe zipf\termfreq.cpp
if ($LASTEXITCODE) { throw "ошибка сборки termfreq" }
& $gxx -O2 -std=c++17 -Wall -Wextra -static -o bin\indexer.exe index\indexer.cpp
if ($LASTEXITCODE) { throw "ошибка сборки indexer" }
& $gxx -O2 -std=c++17 -Wall -Wextra -static -o bin\search.exe search\search.cpp
if ($LASTEXITCODE) { throw "ошибка сборки search" }
# тесты ЛР3, ЛР4, ЛР5, ЛР7, ЛР8 на C++
foreach ($t in "test_tokenizer_cli", "test_tokenizer", "test_termfreq_cli", "test_termfreq", "test_stemmer", "test_indexer_cli", "test_search_cli") {
    & $gxx -O2 -std=c++17 -Wall -Wextra -static -o "bin\$t.exe" "tests\cpp\$t.cpp"
    if ($LASTEXITCODE) { throw "ошибка сборки тестов $t" }
}

Write-Host "== распределённая БД (PostgreSQL: основной узел + реплика)"
& powershell -ExecutionPolicy Bypass -File "$PSScriptRoot\pgcluster\start_cluster.ps1" | Out-Null

Write-Host "== автотесты"
$env:PYTHONIOENCODING = "utf-8"
$py = if (Get-Command py -ErrorAction SilentlyContinue) { "py" } else { "python" }
& $py tests\run_tests.py      # результат также пишется в tests\results.txt
exit $LASTEXITCODE
