# Uses the installed M5Stack toolchain only. No generated files or board access.
param([string]$M5Root = "$env:LOCALAPPDATA\Arduino15\packages\m5stack")
$ErrorActionPreference = 'Stop'
$core = "$M5Root\hardware\esp32\3.3.10"
$sdk = "$M5Root\tools\esp32s3-libs\3.3.10-cn"
$compiler = "$M5Root\tools\esp-x32\2601-cn\bin\xtensa-esp32s3-elf-g++.exe"
$flags = @(
    '-fsyntax-only', '-w', '-Os', "@$sdk/flags/cpp_flags", "@$sdk/flags/defines",
    '-DARDUINO=10607', '-DF_CPU=240000000L', '-DARDUINO_ARCH_ESP32', '-DESP32=ESP32',
    '-DARDUINO_M5STACK_CHAIN_CAPTAIN', '-DCORE_DEBUG_LEVEL=0', '-DBOARD_HAS_PSRAM',
    '-DARDUINO_RUNNING_CORE=1', '-DARDUINO_EVENT_RUNNING_CORE=1',
    '-DARDUINO_USB_MODE=1', '-DARDUINO_USB_CDC_ON_BOOT=1',
    '-iprefix', "$sdk/include/", "@$sdk/flags/includes", "-I$sdk/qio_opi/include",
    "-I$core/cores/esp32", "-I$core/variants/m5stack_chain_captain", "-I$core/libraries/BLE/src"
)
& $compiler @flags "$PSScriptRoot\ble_hid_mouse_test.cpp"
if ($LASTEXITCODE -ne 0) { throw 'BLE HID compile-time tests failed' }
Write-Output 'BLE HID compile-time tests passed (ESP32-S3, M5Stack 3.3.10).'
