$ErrorActionPreference = 'Stop'
if (!$env:ARKITA_QT_ROOT -or !(Test-Path -LiteralPath $env:ARKITA_QT_ROOT -PathType Container)) {
    throw 'Set ARKITA_QT_ROOT to the Qt 6.12.0 Windows x64 SDK.'
}
$root = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build/catalogue'
cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_PREFIX_PATH=$env:ARKITA_QT_ROOT"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $build
if ($LASTEXITCODE) { exit $LASTEXITCODE }
$previousPath = $env:PATH
try {
    $env:PATH = "$(Join-Path $env:ARKITA_QT_ROOT 'bin');$previousPath"
    $report = Join-Path $build 'zlib-version.txt'
    $probe = Start-Process -FilePath (Join-Path $build 'ArkitaCutlists.exe') -ArgumentList '--zlib-version' `
        -WindowStyle Hidden -RedirectStandardOutput $report -Wait -PassThru
    $version = (Get-Content -LiteralPath $report -Raw)
    if ($probe.ExitCode -ne 0 -or !$version -or $version.Trim() -notmatch '^zlib provider \S+; headers [^;\r\n]+; runtime [^;\r\n]+$') {
        throw 'Could not verify the zlib version selected by the release build.'
    }
    Write-Output $version.Trim()
}
finally {
    $env:PATH = $previousPath
}
