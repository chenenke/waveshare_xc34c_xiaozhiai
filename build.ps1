# p4frame build (PowerShell env per the espos HANDOVER §3; from Git Bash the
# MSYSTEM var leaks into children and IDF's python check rejects it).
#   powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 [board] [build-suffix]
#   e.g.  build.ps1 p4wifi6kit            -> build_p4wifi6kit\
#         build.ps1 osptek_c5 c5           -> build_c5\
param([string]$Board = "xc34c", [string]$Suffix = "")

Remove-Item Env:MSYSTEM -ErrorAction SilentlyContinue
$env:IDF_TOOLS_PATH="C:\Espressif\tools"
# idf_tools.py expects tools\python_env\idf6.1_py3.11_env (not created by this
# machine's installer layout); point it at the venv the PATH below uses.
$env:IDF_PYTHON_ENV_PATH="C:\Espressif\tools\python\v6.1.1\venv"
$env:IDF_PATH="C:\esp\v6.1.1\esp-idf"
$env:ESP_IDF_VERSION="6.1"
$env:IDF_CCACHE_ENABLE="1"
$env:PATH="C:\Espressif\tools\ccache\4.12.1\;C:\Espressif\tools\cmake\4.0.3\bin;C:\Espressif\tools\ninja\1.12.1\;C:\Espressif\tools\riscv32-esp-elf\esp-15.2.0_20251204\riscv32-esp-elf\bin;C:\Espressif\tools\python\v6.1.1\venv\Scripts;C:\Espressif\tools\idf-exe\1.0.3\;$env:PATH"

if ($Suffix -eq "") { $Suffix = $Board }
$BuildDir = "D:\hardware\p4xiao\build_$Suffix"

if (-not (Test-Path "$BuildDir\CMakeCache.txt")) {
  & cmake.exe -S D:\hardware\p4xiao -B $BuildDir -G Ninja `
    "-DCMAKE_TOOLCHAIN_FILE=C:/esp/v6.1.1/esp-idf/tools/cmake/toolchain-esp32p4.cmake" `
    -DIDF_TARGET=esp32p4 "-DESP386_TARGET=$Board"
  if ($LASTEXITCODE -ne 0) { exit 1 }
}
Set-Location $BuildDir
& ninja -j 4
exit $LASTEXITCODE
