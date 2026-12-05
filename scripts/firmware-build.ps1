param(
    [string]$IdfProfile,
    [string]$ProvisionFile,
    [string]$BuildDir = 'build/firmware',
    [string]$FlashPort
)
$ErrorActionPreference = 'Stop'
$projectDir = Split-Path -Parent $PSScriptRoot
if ($IdfProfile) { . $IdfProfile }
if (!$env:IDF_PATH -or !$env:IDF_PYTHON_ENV_PATH) {
    throw 'Activate ESP-IDF v6.1.1, or supply its PowerShell environment script with -IdfProfile.'
}
$python = Join-Path $env:IDF_PYTHON_ENV_PATH 'Scripts/python.exe'
$idf = Join-Path $env:IDF_PATH 'tools/idf.py'
$options = @('-C', $projectDir, '-B', $BuildDir)
if ($ProvisionFile) {
    $options += "-DANTENNA_PROVISION=$((Resolve-Path -LiteralPath $ProvisionFile).Path)"
}
if ($FlashPort) { $options += @('-p', $FlashPort, 'flash') }
else { $options += 'build' }
& $python $idf @options
exit $LASTEXITCODE
