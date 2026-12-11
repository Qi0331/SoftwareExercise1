$ErrorActionPreference = 'Stop'
$choices = @(Get-NetIPConfiguration | Where-Object {$_.IPv4DefaultGateway -and $_.IPv4Address} | ForEach-Object {$_.IPv4Address.IPAddress} | Select-Object -Unique)
if (!$choices.Count) { throw 'Connect the PC to Wi-Fi or a hotspot and retry.' }
$ip = $choices[0]
if ($choices.Count -gt 1) {
    $choices | ForEach-Object {Write-Host $_}
    $ip = Read-Host 'Choose the IPv4 address on the same Wi-Fi as your phone'
    if ($ip -notin $choices) {throw 'Unknown address'}
}
$dir = Join-Path $env:LOCALAPPDATA "CampusLibrary\tls-$ip"
New-Item -ItemType Directory -Force $dir | Out-Null
$key = Join-Path $dir 'key.pem'
$cert = Join-Path $dir 'cert.pem'
if (!(Test-Path $cert) -or !(Test-Path $key)) {
    & openssl req -config NUL -x509 -newkey rsa:2048 -nodes -days 365 -subj "/CN=Campus Library" -addext "subjectAltName=IP:$ip" -keyout $key -out $cert
    if ($LASTEXITCODE) { throw 'Certificate generation failed' }
}
& openssl x509 -in $cert -noout -fingerprint -sha256
& node (Join-Path $PSScriptRoot 'mobile\gateway.mjs') $ip $dir
exit $LASTEXITCODE
