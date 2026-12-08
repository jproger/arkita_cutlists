$ErrorActionPreference = 'Stop'
if (!$env:ARKITA_QT_ROOT -or !(Test-Path -LiteralPath $env:ARKITA_QT_ROOT -PathType Container)) {
    throw 'Set ARKITA_QT_ROOT to the Qt 6.12.0 Windows x64 SDK.'
}
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build/catalogue'
cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$env:ARKITA_QT_ROOT"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $build
exit $LASTEXITCODE
