

$conf     = Join-Path $PSScriptRoot "local.conf"
$ruleName = "Mosquitto EcoNode"

$desktop = [Environment]::GetFolderPath("Desktop")
$mosquitto = @(
    (Join-Path $PSScriptRoot "mosquitto.exe"),
    "C:\Program Files\mosquitto\mosquitto.exe"
) + (Get-ChildItem -Path $desktop -Filter "mosquitto.exe" -Recurse -Depth 2 -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName) |
    Where-Object { $_ -and (Test-Path $_) } |
    Select-Object -First 1

if (-not $mosquitto) {
    Write-Host "Nao encontrei o mosquitto.exe automaticamente." -ForegroundColor Red
    Write-Host "Cola o caminho exato dele na linha abaixo ou mete este script na pasta do mosquitto!" -ForegroundColor Yellow
    exit 1
}

if (-not (Test-Path $conf)) {
    Write-Host "Nao encontrei o local.conf na mesma pasta que este script: $conf" -ForegroundColor Red
    exit 1
}

Write-Host "A usar Mosquitto em: $mosquitto" -ForegroundColor Green

$service = Get-Service -Name mosquitto -ErrorAction SilentlyContinue
if ($service -and $service.Status -eq "Running") {
    Stop-Service -Name mosquitto
    Write-Host "Mosquitto Windows service stopped"
}

if (-not (Get-NetFirewallRule -DisplayName $ruleName -ErrorAction SilentlyContinue)) {
    New-NetFirewallRule -DisplayName $ruleName -Direction Inbound -Protocol TCP -LocalPort 1883,9001 -Action Allow | Out-Null
    Write-Host "Firewall rule '$ruleName' created (TCP 1883, 9001)"
}

Write-Host ""
Write-Host "IPv4 addresses of this laptop:" -ForegroundColor Cyan
Get-NetIPAddress -AddressFamily IPv4 |
    Where-Object { $_.IPAddress -notlike "127.*" -and $_.IPAddress -notlike "169.254.*" } |
    Format-Table InterfaceAlias, IPAddress -AutoSize
Write-Host 'No config.json usa: "telemetry_uri": "mqtt://<IP_WIFI>:1883"  ou  "ws://<IP_WIFI>:9001"' -ForegroundColor Cyan
Write-Host ""

& $mosquitto -c $conf -v