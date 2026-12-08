# p4xiao flash (PowerShell; same env quirks as build.ps1).
#   powershell -NoProfile -ExecutionPolicy Bypass -File flash.ps1 COM7          # flash all
#   powershell -NoProfile -ExecutionPolicy Bypass -File flash.ps1 COM7 monitor  # then serial log
param([Parameter(Mandatory=$true)][string]$Port, [string]$Extra = "")

Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
$env:IDF_TOOLS_PATH="C:\Espressif\tools"
$env:IDF_PYTHON_ENV_PATH="C:\Espressif\tools\python\v6.1.1\venv"
$env:IDF_PATH="C:\esp\v6.1.1\esp-idf"
$env:PATH="C:\Espressif\tools\python\v6.1.1\venv\Scripts;$env:PATH"

$B = "D:\hardware\p4xiao\build_xc34c"
# ESP32-P4 flash layout: bootloader at 0x2000 (NOT 0x0 -- the ROM probes there
# and a 0x0 image boots straight into "invalid header" hell).
# Partition map (partitions.csv): nvs 0x9000, phy 0xf000, factory 0x10000 (+0x800000),
# model 0x810000 (srmodels.bin -- esp-sr memory-maps the WakeNet model from here).
& python -m esptool --port $Port --baud 921600 --chip esp32p4 write-flash `
  0x2000   "$B\bootloader\bootloader.bin" `
  0x8000   "$B\partition_table\partition-table.bin" `
  0x10000  "$B\p4frame.bin" `
  0x810000 "$B\srmodels\srmodels.bin"
if ($LASTEXITCODE -ne 0) { exit 1 }

if ($Extra -eq "monitor") {
  & python -m serial.tools.miniterm $Port 115200
}
