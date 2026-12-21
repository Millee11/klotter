# Kräver: winget install MartinStorsjo.LLVM-MinGW.UCRT och winget install JRSoftware.InnoSetup
$ErrorActionPreference = 'Stop'
$clang = Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW*" -Recurse -Filter x86_64-w64-mingw32-clang++.exe | Select-Object -Last 1
$bin = $clang.DirectoryName
Push-Location $PSScriptRoot
try {
    & "$bin\x86_64-w64-mingw32-windres.exe" klotter.rc -O coff -o klotter.res
    if ($LASTEXITCODE) { throw 'windres misslyckades' }
    & $clang.FullName -std=c++20 -O2 -ffast-math -flto -Wall -Wno-misleading-indentation -DUNICODE -D_UNICODE -municode -mwindows -static -s klotter.cpp klotter.res -o klotter.exe -lgdi32 -lcomctl32 -lcomdlg32 -ldwmapi -lgdiplus -lole32 -lshell32 -luuid -ladvapi32
    if ($LASTEXITCODE) { throw 'Kompileringen misslyckades (kör Klotter fortfarande?)' }
    $t = Start-Process .\klotter.exe '--selftest' -Wait -PassThru
    if ($t.ExitCode) { throw "Självtestet föll på rad $($t.ExitCode)" }
    $iscc = "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $iscc) { throw 'Inno Setup saknas' }
    & $iscc /Q klotter.iss
    if ($LASTEXITCODE) { throw 'Installern kunde inte byggas' }
    "OK: klotter.exe $([int]((Get-Item klotter.exe).Length / 1KB)) kB"
} finally { Remove-Item klotter.res -ErrorAction SilentlyContinue; Pop-Location }
