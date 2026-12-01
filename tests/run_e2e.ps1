<#
  CityPulse - run the frontend-to-backend integration test (tests/e2e.html)
  in headless Chrome or Edge against a RUNNING C++ backend.

  Usage:
    powershell -ExecutionPolicy Bypass -File tests\run_e2e.ps1 [-BaseUrl http://localhost:8080]
  Exit code 0 = all checks passed. Only the browser process started here is stopped.
#>
param([string]$BaseUrl = "http://localhost:8080", [int]$DebugPort = 9339, [int]$TimeoutSec = 120)

$browser = @(
  "$env:ProgramFiles\Google\Chrome\Application\chrome.exe",
  "${env:ProgramFiles(x86)}\Google\Chrome\Application\chrome.exe",
  "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
  "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe"
) | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $browser) { Write-Host "Chrome or Edge not found." -ForegroundColor Red; exit 2 }

$profileDir = Join-Path ([System.IO.Path]::GetTempPath()) ("citypulse-e2e-" + [guid]::NewGuid().ToString("N"))
$proc = Start-Process -FilePath $browser -PassThru -WindowStyle Hidden -ArgumentList @(
  "--headless=new", "--disable-gpu", "--no-first-run", "--window-size=1700,1300",
  "--user-data-dir=$profileDir", "--remote-debugging-port=$DebugPort", "$BaseUrl/tests/e2e.html")

$title = $null
$deadline = (Get-Date).AddSeconds($TimeoutSec)
try {
  while ((Get-Date) -lt $deadline) {
    Start-Sleep -Seconds 1
    try {
      $pages = Invoke-RestMethod -Uri "http://127.0.0.1:$DebugPort/json" -TimeoutSec 2
      $page = $pages | Where-Object { $_.title -like "E2E DONE*" } | Select-Object -First 1
      if ($page) { $title = $page.title; break }
    } catch { }
  }
} finally {
  # Stop only the browser processes that use this run's temporary profile.
  Get-CimInstance Win32_Process -Filter "name='chrome.exe' OR name='msedge.exe'" |
    Where-Object { $_.CommandLine -like "*$profileDir*" } |
    ForEach-Object { try { Stop-Process -Id $_.ProcessId -Force -ErrorAction Stop } catch { } }
  Start-Sleep -Milliseconds 500
  Remove-Item -Recurse -Force $profileDir -ErrorAction SilentlyContinue
}

if (-not $title) { Write-Host "E2E test did not finish within $TimeoutSec s." -ForegroundColor Red; exit 1 }
$parts = $title -split " :: ", 2
Write-Host $parts[0]
if ($parts.Count -gt 1 -and $parts[1]) { $parts[1] -split " ;; " | ForEach-Object { Write-Host $_ -ForegroundColor Red } }
exit $(if ($title -match "fail=0") { 0 } else { 1 })
