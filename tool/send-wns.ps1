<#
.SYNOPSIS
  Sends a test WNS notification (raw or toast) to a channel URI.

.DESCRIPTION
  1. Gets an OAuth access token from Microsoft Entra ID with the client
     credentials flow (scope https://wns.notify.windows.com/.default).
  2. POSTs the notification to the channel URI.

  The client secret is read from the WNS_CLIENT_SECRET environment variable.
  The script never prints the secret or the access token.

.EXAMPLE
  $env:WNS_CLIENT_SECRET = '<secret value>'
  .\tool\send-wns.ps1 -TenantId <tenant-guid> -ClientId <client-guid> `
      -ChannelUri 'https://...notify.windows.com/?token=...' -Type raw -Message 'hello'

.EXAMPLE
  .\tool\send-wns.ps1 -TenantId <tenant-guid> -ClientId <client-guid> `
      -ChannelUri $uri -Type toast -Message 'Hello from WNS'
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$TenantId,
  [Parameter(Mandatory = $true)][string]$ClientId,
  [Parameter(Mandatory = $true)][string]$ChannelUri,
  [ValidateSet('raw', 'toast')][string]$Type = 'raw',
  [string]$Message = 'Test message',
  # Value of the toast's launch attribute (returned to onToastActivated).
  [string]$ToastArguments = 'source=send-wns'
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Net.Http
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$secret = $env:WNS_CLIENT_SECRET
if ([string]::IsNullOrEmpty($secret)) {
  throw 'Set the WNS_CLIENT_SECRET environment variable to the app registration client secret.'
}

# Only send the token to a WNS host.
$target = [Uri]$ChannelUri
if ($target.Scheme -ne 'https' -or -not $target.Host.EndsWith('.notify.windows.com')) {
  throw "Channel URI host '$($target.Host)' is not a WNS host (*.notify.windows.com)."
}

$http = New-Object System.Net.Http.HttpClient

function Get-HeaderValue($response, [string]$name) {
  $values = $null
  if ($response.Headers.TryGetValues($name, [ref]$values)) { return ($values -join ', ') }
  return ''
}

# --- 1. Access token -------------------------------------------------------
$form = New-Object 'System.Collections.Generic.List[System.Collections.Generic.KeyValuePair[string,string]]'
$form.Add((New-Object 'System.Collections.Generic.KeyValuePair[string,string]' 'grant_type', 'client_credentials'))
$form.Add((New-Object 'System.Collections.Generic.KeyValuePair[string,string]' 'client_id', $ClientId))
$form.Add((New-Object 'System.Collections.Generic.KeyValuePair[string,string]' 'client_secret', $secret))
$form.Add((New-Object 'System.Collections.Generic.KeyValuePair[string,string]' 'scope', 'https://wns.notify.windows.com/.default'))
$tokenUrl = "https://login.microsoftonline.com/$TenantId/oauth2/v2.0/token"

$tokenResponse = $http.PostAsync($tokenUrl, ([System.Net.Http.FormUrlEncodedContent]::new($form))).GetAwaiter().GetResult()
$tokenBody = $tokenResponse.Content.ReadAsStringAsync().GetAwaiter().GetResult()
$secret = $null
if (-not $tokenResponse.IsSuccessStatusCode) {
  # Entra error bodies contain error codes and descriptions, never the secret.
  $err = $tokenBody | ConvertFrom-Json
  throw "Token request failed: HTTP $([int]$tokenResponse.StatusCode) $($err.error): $($err.error_description)"
}
$accessToken = ($tokenBody | ConvertFrom-Json).access_token
$tokenBody = $null
Write-Host "Token: OK (not shown)"

# --- 2. Notification -------------------------------------------------------
function ConvertTo-XmlText([string]$s) { [System.Security.SecurityElement]::Escape($s) }

if ($Type -eq 'raw') {
  $content = [System.Net.Http.ByteArrayContent]::new([Text.Encoding]::UTF8.GetBytes($Message))
  $content.Headers.ContentType = New-Object System.Net.Http.Headers.MediaTypeHeaderValue('application/octet-stream')
  $wnsType = 'wns/raw'
} else {
  if ($Message.TrimStart().StartsWith('<')) {
    $xml = $Message
  } else {
    $xml = '<toast launch="' + (ConvertTo-XmlText $ToastArguments) + '"><visual><binding template="ToastGeneric">' +
      '<text>WNS test</text><text>' + (ConvertTo-XmlText $Message) + '</text></binding></visual></toast>'
  }
  $content = New-Object System.Net.Http.StringContent($xml, [Text.Encoding]::UTF8, 'text/xml')
  $wnsType = 'wns/toast'
}

$request = New-Object System.Net.Http.HttpRequestMessage([System.Net.Http.HttpMethod]::Post, $target)
$request.Headers.Authorization = New-Object System.Net.Http.Headers.AuthenticationHeaderValue('Bearer', $accessToken)
$request.Headers.Add('X-WNS-Type', $wnsType)
$request.Content = $content

$response = $http.SendAsync($request).GetAwaiter().GetResult()
$accessToken = $null

Write-Host ("WNS: HTTP {0} {1}" -f [int]$response.StatusCode, $response.ReasonPhrase)
foreach ($h in 'X-WNS-Status', 'X-WNS-DeviceConnectionStatus', 'X-WNS-Msg-ID', 'X-WNS-Error-Description', 'X-WNS-Debug-Trace', 'WWW-Authenticate') {
  $v = Get-HeaderValue $response $h
  if ($v) { Write-Host "  ${h}: $v" }
}
if (-not $response.IsSuccessStatusCode) { exit 1 }
