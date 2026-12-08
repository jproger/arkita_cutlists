$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
ctest --test-dir (Join-Path $root 'build/catalogue') --output-on-failure --no-tests=error
exit $LASTEXITCODE
