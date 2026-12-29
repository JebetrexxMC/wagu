# NetWire 1.5 - ZeroTier One for Windows PCs: install ZeroTier One and join the MP ZeroTier LAN.
# Run in PowerShell as Administrator:
#   irm https://mpsamp-open.github.io/net/zerotier/zerotier-win.ps1 | iex
# Another network:  $env:ZEROTIER_NETWORK = "<16 hex>"; irm ... | iex
# The installer is the official ZeroTier One MSI (1.16.x, the same file as in the MP v5.02.98 release);
# it is only run if Windows says it is signed by ZeroTier.
$ErrorActionPreference = "Stop"
$Net = if ($env:ZEROTIER_NETWORK) { $env:ZEROTIER_NETWORK } else { "4c0878bbe8b51ed6" }
if ($Net -notmatch '^[0-9a-fA-F]{16}$') { throw "network id must be 16 hex characters" }
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) { throw "Open PowerShell with 'Run as administrator' and run this again." }

$ZtDir = Join-Path $env:ProgramData "ZeroTier\One"
function ZtExe { foreach ($n in "zerotier-one_x64.exe", "zerotier-one_x86.exe", "zerotier-one_arm64.exe") { $p = Join-Path $ZtDir $n; if (Test-Path $p) { return $p } }; $null }

if (-not (ZtExe)) {
  $msi = Join-Path $env:TEMP "ZeroTier One.msi"
  Write-Host "Downloading ZeroTier One..."
  [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
  Invoke-WebRequest -UseBasicParsing "https://download.zerotier.com/dist/ZeroTier%20One.msi" -OutFile $msi
  $sig = Get-AuthenticodeSignature $msi
  if ($sig.Status -ne "Valid" -or $sig.SignerCertificate.Subject -notmatch "ZeroTier") { throw "installer signature check failed ($($sig.Status)) - not installing" }
  # 1.16.x MSI in the MP release v5.02.98: 42514072b0fe44b8f66e0395bcd23a0b1d1642c28ed00831f1527b2f41b14670
  Write-Host "SHA-256: $((Get-FileHash $msi -Algorithm SHA256).Hash.ToLower())"
  Write-Host "Installing (quiet)..."
  $p = Start-Process msiexec.exe -ArgumentList "/i `"$msi`" /qn /norestart" -Wait -PassThru
  if ($p.ExitCode -ne 0 -and $p.ExitCode -ne 3010) { throw "msiexec failed: $($p.ExitCode)" }
}
$zt = ZtExe; if (-not $zt) { throw "ZeroTier One is not installed (no zerotier-one exe in $ZtDir)" }
for ($i = 0; $i -lt 20; $i++) { if ((& $zt -q info 2>$null) -match "ONLINE|OFFLINE|TUNNELED") { break }; Start-Sleep 1 }

& $zt -q join $Net | Out-Null
Write-Host "Node $((& $zt -q info) -split ' ' | Select-Object -Index 2) joined $Net"
Write-Host "Ask the MP team to approve it (my.zerotier.com -> Members), or approve it yourself if it is your network."
for ($i = 0; $i -lt 60; $i++) {
  $ip = (& $zt -q get $Net ip4 2>$null | Select-Object -First 1)
  if ($ip -and $ip -ne "-") {
    Write-Host "ZeroTier IP: $ip"
    Write-Host "Join servers on the MP ZeroTier LAN by their ZeroTier IP, e.g. 10.147.x.x:7777 in the open.mp launcher."
    Write-Host "Hosting? Allow the game in Windows Firewall for the ZeroTier network (Private)."
    return
  }
  Start-Sleep 2
}
Write-Host "No IP yet (not approved?). Check later in the ZeroTier tray icon or: & '$zt' -q listnetworks"
