param(
    [string]$Toolkit = 'E:\Dev\fergo-fast-gcode-viewer\.tools\w64devkit',
    [ValidateSet('Debug','Release')]
    [string]$Configuration = 'Release'
)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$env:Path = "$Toolkit\bin;$env:Path"
if ($Configuration -eq 'Debug') {
    $out = 'bin\Debug'
    $flags = @('-O0','-g3','-DDESKNOTES_DEBUG')
} else {
    $out = 'bin'
    $flags = @('-Oz','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-s')
}
$flags += '-fstack-protector-strong'
New-Item -ItemType Directory -Force $out | Out-Null
& "$Toolkit\bin\windres.exe" resources/DeskNotes.rc -O coff -o "$out\DeskNotes.res.o"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& "$Toolkit\bin\g++.exe" main.cpp "$out\DeskNotes.res.o" -std=c++17 -DUNICODE -D_UNICODE -Wall -Wextra @flags -static -mwindows -municode -lgdi32 -lshell32 -lcomdlg32 -lole32 -luuid -o "$out\DeskNotes.exe"
exit $LASTEXITCODE
