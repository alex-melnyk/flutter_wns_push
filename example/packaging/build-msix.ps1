<#
.SYNOPSIS
  Packs the example app as an MSIX (packaged mode), optionally signs and installs it.

.DESCRIPTION
  Uses AppxManifest.xml from this folder (framework dependency on the Windows App
  Runtime 1.8, toast and push COM activators). The msix pub package cannot
  declare those, so the manifest is written by hand.

  Needs the Windows 10/11 SDK (makeappx.exe, signtool.exe) and a built example
  (flutter build windows). The signing certificate is a self-signed test
  certificate; Install trusts it for this PC (needs an elevated PowerShell).

.EXAMPLE
  cd example
  flutter build windows --release
  .\packaging\build-msix.ps1 -PushClsid '<remote id GUID>' -Sign -Install
#>
[CmdletBinding()]
param(
  [ValidateSet('Debug', 'Release')][string]$Configuration = 'Release',
  # The remote ID for createChannel: the class id of the push activator.
  [string]$PushClsid = '00000000-0000-0000-0000-000000000001',
  [string]$ToastClsid = '2f8ab32e-7a2d-4a49-9d0f-5f0f3a0c1e11',
  [string]$IdentityName = 'Example.FlutterWnsPush',
  [string]$Publisher = 'CN=Example Dev',
  [string]$Version = '1.0.0.0',
  [string]$OutputDir,
  [switch]$Sign,
  [switch]$Install
)
$ErrorActionPreference = 'Stop'

$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$exampleDir = Split-Path -Parent $here
if (-not $OutputDir) { $OutputDir = Join-Path $exampleDir 'build\msix' }
$buildDir = Join-Path $exampleDir "build\windows\x64\runner\$Configuration"
if (-not (Test-Path (Join-Path $buildDir 'flutter_wns_push_example.exe'))) {
  throw "Build the example first: flutter build windows --$($Configuration.ToLower()) (looked in $buildDir)"
}

function Find-SdkTool([string]$name) {
  $cmd = Get-Command $name -ErrorAction SilentlyContinue
  if ($cmd) { return $cmd.Source }
  $root = "${env:ProgramFiles(x86)}\Windows Kits\10\bin"
  $found = Get-ChildItem $root -Recurse -Filter $name -ErrorAction SilentlyContinue |
    Where-Object { $_.FullName -match '\\x64\\' } | Sort-Object FullName -Descending | Select-Object -First 1
  if (-not $found) { throw "$name not found. Install the Windows 10/11 SDK." }
  return $found.FullName
}
$makeappx = Find-SdkTool 'makeappx.exe'

# Layout: the build output plus Assets and the manifest.
$layout = Join-Path $OutputDir 'layout'
if (Test-Path $layout) { Remove-Item $layout -Recurse -Force }
New-Item -ItemType Directory -Force (Join-Path $layout 'Assets') | Out-Null
Copy-Item (Join-Path $buildDir '*') $layout -Recurse -Force

Add-Type -AssemblyName System.Drawing
foreach ($logo in @(@('StoreLogo', 50), @('Square44x44Logo', 44), @('Square150x150Logo', 150))) {
  $bmp = New-Object System.Drawing.Bitmap $logo[1], $logo[1]
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.Clear([System.Drawing.Color]::FromArgb(255, 33, 150, 243))
  $g.Dispose()
  $bmp.Save((Join-Path $layout "Assets\$($logo[0]).png"), [System.Drawing.Imaging.ImageFormat]::Png)
  $bmp.Dispose()
}

$manifest = Get-Content (Join-Path $here 'AppxManifest.xml') -Raw
$manifest = $manifest.Replace('@IDENTITY_NAME@', $IdentityName).Replace('@PUBLISHER@', $Publisher).
  Replace('@VERSION@', $Version).Replace('@TOAST_CLSID@', $ToastClsid).Replace('@PUSH_CLSID@', $PushClsid)
Set-Content (Join-Path $layout 'AppxManifest.xml') $manifest -Encoding UTF8

$msix = Join-Path $OutputDir 'flutter_wns_push_example.msix'
if (Test-Path $msix) { Remove-Item $msix -Force }
& $makeappx pack /d $layout /p $msix /o
if ($LASTEXITCODE -ne 0) { throw "makeappx failed ($LASTEXITCODE)" }
Write-Host "Packed $msix"

if ($Sign -or $Install) {
  $signtool = Find-SdkTool 'signtool.exe'
  $cert = Get-ChildItem Cert:\CurrentUser\My | Where-Object { $_.Subject -eq $Publisher } | Select-Object -First 1
  if (-not $cert) {
    $cert = New-SelfSignedCertificate -Type Custom -Subject $Publisher -KeyUsage DigitalSignature `
      -FriendlyName 'flutter_wns_push example (test)' -CertStoreLocation Cert:\CurrentUser\My `
      -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}')
  }
  & $signtool sign /fd SHA256 /sha1 $cert.Thumbprint $msix
  if ($LASTEXITCODE -ne 0) { throw "signtool failed ($LASTEXITCODE)" }
  Write-Host "Signed with test certificate $($cert.Thumbprint)"
  if ($Install) {
    $cer = Join-Path $OutputDir 'test-cert.cer'
    Export-Certificate -Cert $cert -FilePath $cer | Out-Null
    Import-Certificate -FilePath $cer -CertStoreLocation Cert:\LocalMachine\TrustedPeople | Out-Null
    Add-AppxPackage -Path $msix
    Write-Host 'Installed. Start it from the Start menu: Flutter WNS Push example.'
  }
}
