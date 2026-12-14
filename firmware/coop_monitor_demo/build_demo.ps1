param([string]$ArduinoCli, [string]$BuildDirectory)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
if (!$ArduinoCli) {
    $candidate = Get-Command arduino-cli -ErrorAction SilentlyContinue
    $ArduinoCli = if ($candidate) { $candidate.Source } else {
        Join-Path $env:LOCALAPPDATA 'Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe'
    }
}
if (!(Test-Path -LiteralPath $ArduinoCli)) { throw 'Arduino CLI not found. Supply -ArduinoCli with its full path.' }
if (!$BuildDirectory) { $BuildDirectory = Join-Path $root 'outputs\demo\build' }
$null = [IO.Directory]::CreateDirectory($BuildDirectory)
# Classic ESP32 DevKit (4 MB flash, no OTA -> 2 MiB app slot + NVS). Never targets the field ESP32-C3.
& $ArduinoCli compile --fqbn 'esp32:esp32:esp32:PartitionScheme=no_ota,UploadSpeed=921600' `
    --build-path $BuildDirectory $PSScriptRoot
if ($LASTEXITCODE -ne 0) { throw 'Classic ESP32 demo firmware compilation failed.' }
Write-Host "Demo build saved to $BuildDirectory. No device was uploaded."
