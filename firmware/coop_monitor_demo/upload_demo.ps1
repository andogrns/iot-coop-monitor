param(
    [Parameter(Mandatory)][string]$Port,
    [string]$ArduinoCli,
    [string]$Esptool,
    [string]$BuildDirectory,
    [switch]$EraseFlash
)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (!$ArduinoCli) {
    $candidate = Get-Command arduino-cli -ErrorAction SilentlyContinue
    $ArduinoCli = if ($candidate) { $candidate.Source } else {
        Join-Path $env:LOCALAPPDATA 'Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'
    }
}
if (!$Esptool) {
    $toolsPath = Join-Path $env:LOCALAPPDATA 'Arduino15\packages\esp32\tools\esptool_py'
    $candidate = Get-ChildItem -LiteralPath $toolsPath -Filter esptool.exe -Recurse -ErrorAction SilentlyContinue |
        Sort-Object FullName -Descending | Select-Object -First 1
    if ($candidate) { $Esptool = $candidate.FullName }
}
if (!(Test-Path -LiteralPath $ArduinoCli) -or !$Esptool -or !(Test-Path -LiteralPath $Esptool)) {
    throw 'Arduino CLI or esptool not found. Supply the executable paths explicitly.'
}
if (!$BuildDirectory) { $BuildDirectory = Join-Path $root 'outputs\demo\build' }

# Compile first so we never touch the board if compilation fails.
& (Join-Path $PSScriptRoot 'build_demo.ps1') -ArduinoCli $ArduinoCli -BuildDirectory $BuildDirectory

# Chip guard: --chip esp32 refuses to write to the field ESP32-C3 SuperMini.
$flashInfo = @(& $Esptool --chip esp32 --port $Port flash-id 2>&1)
if ($LASTEXITCODE -ne 0) {
    throw "A classic ESP32 DevKit was not verified on $Port. Upload stopped without writing firmware. (Never flash this sketch to the field ESP32-C3.)"
}
Write-Host "Verified classic ESP32 on $Port."

if ($EraseFlash) {
    Write-Host 'Erasing demo ESP32 flash (NVS + prior demo state)...'
    & $Esptool --chip esp32 --port $Port erase-flash
    if ($LASTEXITCODE -ne 0) { throw 'Flash erase failed.' }
}

& $ArduinoCli upload --fqbn 'esp32:esp32:esp32:PartitionScheme=no_ota,UploadSpeed=921600' `
    --port $Port --input-dir $BuildDirectory
if ($LASTEXITCODE -ne 0) { throw 'Demo firmware upload failed.' }
Write-Host 'Demo firmware uploaded to classic ESP32 DevKit.'
Write-Host "Next: run .\firmware\coop_monitor_demo\configure_demo_network.ps1 -Port $Port to provision Wi-Fi and coop-monitor-demo credentials."
