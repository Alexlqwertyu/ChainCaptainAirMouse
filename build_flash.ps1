# Compile only by default. Flashing requires -Flash -Port COMn and confirmation.
[CmdletBinding(PositionalBinding = $false, SupportsShouldProcess = $true, ConfirmImpact = 'High')]
param(
  [switch]$Flash,
  [ValidatePattern('\ACOM[1-9][0-9]*\z')]
  [string]$Port
)

$ErrorActionPreference = "Stop"

$Cli = "D:\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
$Sketch = $PSScriptRoot
$Fqbn = "m5stack:esp32:m5stack_chain_captain:PSRAM=opi,USBMode=hwcdc,CDCOnBoot=cdc,PartitionScheme=default_8MB,UploadSpeed=921600,EraseFlash=none"

if ($Flash.IsPresent -ne $PSBoundParameters.ContainsKey('Port')) {
  throw "Use -Flash and -Port COMn together, or omit both to compile only."
}
if (-not (Test-Path -LiteralPath $Cli -PathType Leaf)) {
  throw "Arduino CLI not found: $Cli"
}

function Get-TargetInstance([string]$ExpectedPort) {
  # This USB ID is shared by other ESP32 boards. Never pick the first match.
  $devices = @(Get-PnpDevice -PresentOnly -Class Ports | Where-Object {
    $_.InstanceId -match '^USB\\VID_303A&PID_1001(?:&MI_[0-9A-F]{2})?\\'
  })
  if ($devices.Count -ne 1) {
    throw "Expected exactly one USB 303A:1001 serial device; found $($devices.Count). Connect only the intended board."
  }
  $device = $devices[0]
  if ($device.Status -ne 'OK' -or $device.FriendlyName -notmatch "\($ExpectedPort\)$") {
    throw "Expected a healthy USB 303A:1001 device on $ExpectedPort; found '$($device.FriendlyName)' ($($device.Status))."
  }
  return $device.InstanceId
}

# Leave the previous build/ untouched. Never flash from a shared cache.
$BuildPath = Join-Path ([IO.Path]::GetTempPath()) 'ChainCaptainAirMouse-build'
if ($Flash) {
  $Port = $Port.ToUpperInvariant()
  $Instance = Get-TargetInstance $Port
  if (-not $PSCmdlet.ShouldProcess("$Port ($Instance)", 'Replace firmware and partition table with Chain Captain Air Mouse')) {
    Write-Host "Upload skipped."
    return
  }
  $BuildPath = "$BuildPath-$([guid]::NewGuid().ToString('N'))"
}

try {
  Write-Host "Compiling: $Fqbn (16MB)"
  & $Cli compile --fqbn $Fqbn --build-property build.flash_size=16MB --build-path $BuildPath $Sketch
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  if (-not $Flash) {
    Write-Host "Compiled only: $BuildPath"
    return
  }

  if ((Get-TargetInstance $Port) -ne $Instance) {
    throw "USB device changed during the build. Upload cancelled."
  }

  & $Cli upload --port $Port --protocol serial --fqbn $Fqbn --input-dir $BuildPath $Sketch
  if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
  Write-Host "Upload completed on $Port. Check the board display for startup."
} finally {
  if ($Flash -and (Test-Path -LiteralPath $BuildPath)) {
    Remove-Item -LiteralPath $BuildPath -Recurse -Force -Confirm:$false
  }
}
