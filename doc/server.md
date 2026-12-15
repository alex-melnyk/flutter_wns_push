# Server side: sending a notification

Your server stores the channel URI that the app sends it, gets an OAuth token from Microsoft
Entra ID, and POSTs to the channel URI. Do this from a server only: the client secret must
never be in the app.

## 1. Get an access token (client credentials)

```http
POST https://login.microsoftonline.com/<tenant-id>/oauth2/v2.0/token
Content-Type: application/x-www-form-urlencoded

grant_type=client_credentials
&client_id=<client-id>
&client_secret=<client-secret>
&scope=https://wns.windows.com/.default
```

The JSON response has `access_token` and `expires_in` (seconds).

- Cache the token and reuse it until shortly before it expires (for example 5 minutes early).
  Do not request a token for every send.
- When WNS answers `401`, drop the cached token, fetch a new one and retry once.
- If this request fails, see [troubleshooting](troubleshooting.md): `AADSTS500011` means the
  wrong scope (use `https://wns.windows.com/.default`); `AADSTS7000215` means a wrong secret (often the
  Secret ID instead of the Value).

## 2. POST to the channel URI

The channel URI is a `https://*.notify.windows.com/...` address. Only send the token to hosts
that end in `.notify.windows.com`.

### Raw notification

Delivered to `onRawMessage` while the app runs. The body is opaque bytes, up to 5 KB.
The plugin gives the bytes to Dart decoded as UTF-8, so send UTF-8 text such as JSON.

```bash
curl -i -X POST "$CHANNEL_URI" \
  -H "Authorization: Bearer $ACCESS_TOKEN" \
  -H "X-WNS-Type: wns/raw" \
  -H "Content-Type: application/octet-stream" \
  --data-binary '{"type":"message","id":42}'
```

```powershell
Invoke-WebRequest -Method Post -Uri $channelUri `
  -Headers @{ Authorization = "Bearer $token"; 'X-WNS-Type' = 'wns/raw' } `
  -ContentType 'application/octet-stream' `
  -Body ([Text.Encoding]::UTF8.GetBytes('{"type":"message","id":42}'))
```

### Toast notification

Shown by Windows. In an unpackaged app the Windows App SDK shows it under the app's AppUserModelID
(the same one as local toasts, `getStatus().appUserModelId`), so it carries the name and icon
the plugin registered. A click reaches the plugin's toast activator: `onToastActivated` with the
`launch` value while the app runs, or `getInitialActivation()` when the click starts the closed
app. A toast push needs the Windows App Runtime on the PC, which receives it; showing the same
toast locally with `showToast` does not.

```bash
curl -i -X POST "$CHANNEL_URI" \
  -H "Authorization: Bearer $ACCESS_TOKEN" \
  -H "X-WNS-Type: wns/toast" \
  -H "Content-Type: text/xml" \
  --data-binary '<toast launch="conversation=42"><visual><binding template="ToastGeneric"><text>New message</text><text>Hello</text></binding></visual></toast>'
```

```powershell
$xml = '<toast launch="conversation=42"><visual><binding template="ToastGeneric"><text>New message</text><text>Hello</text></binding></visual></toast>'
Invoke-WebRequest -Method Post -Uri $channelUri `
  -Headers @{ Authorization = "Bearer $token"; 'X-WNS-Type' = 'wns/toast' } `
  -ContentType 'text/xml' -Body $xml
```

### Test sender script

[`tool/send-wns.ps1`](https://github.com/alex-melnyk/flutter_wns_push/blob/main/tool/send-wns.ps1)
does both steps. It reads the client secret from the `WNS_CLIENT_SECRET` environment variable,
prints neither the secret nor the token, and refuses channel URIs whose host is not
`*.notify.windows.com`.

```powershell
$env:WNS_CLIENT_SECRET = '<client secret value>'
.\tool\send-wns.ps1 -TenantId <tenant-id> -ClientId <client-id> `
    -ChannelUri '<channel uri>' -Type raw -Message '{"hello":"world"}'
.\tool\send-wns.ps1 -TenantId <tenant-id> -ClientId <client-id> `
    -ChannelUri '<channel uri>' -Type toast -Message 'Hello from WNS' `
    -ToastArguments 'conversation=42'
Remove-Item Env:WNS_CLIENT_SECRET
```

`-ToastArguments` sets the toast's `launch` value. The app gets it in `onToastActivated` when the
user clicks the toast.

## 3. Handle the response

A successful send is `200` with `X-WNS-Status: received`. That means WNS accepted it, not that
the device showed it. The headers `X-WNS-Error-Description` and `X-WNS-Debug-Trace` help in
support cases.

| Status | Meaning | What to do |
|---|---|---|
| 200 | Accepted by WNS. Check `X-WNS-Status` (`received`, `dropped`, `channelthrottled`). | Done. A `dropped` status means the device was not reachable for that type. |
| 400 | Bad request: wrong headers or malformed XML. | Fix the request. Do not retry as is. |
| 401 | The token is expired or invalid. | Fetch a new token and retry once. |
| 403 | The channel was made with the app registration's Object ID, or the token is from another app than the channel. | Create the channel with the Application (client) ID and get the token for the same app ([setup](setup.md)). Do not retry in a loop. |
| 404 | The channel URI is not valid. | Delete the channel. The app creates a new one. |
| 406 | The channel was throttled. | Slow down. Honor `Retry-After`. |
| 410 | The channel expired or was closed. | Delete the channel. The app creates a new one. |
| 413 | The body is too large (raw limit is 5 KB). | Send less. Send an id and let the app fetch the data. |
| 429 | Too many requests. | Back off. Honor `Retry-After`. |
| 5xx | WNS is not available. | Retry with exponential backoff. |

## Privacy

A toast shows on the lock screen and in the notification center, and WNS passes the payload
through Microsoft's service. Do not put sensitive data in toast text or in a push payload. Send
an id and let the app fetch the details after it starts or is opened.
