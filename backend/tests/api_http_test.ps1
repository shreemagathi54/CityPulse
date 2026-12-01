<#
  CityPulse - HTTP-level API tests against a RUNNING server.

  Checks real status codes, JSON envelopes, CORS behaviour, preflight, 404/405
  handling and static-file safety. Unit-level logic is covered by citypulse_tests.

  Usage (server must be running):
    powershell -ExecutionPolicy Bypass -File backend\tests\api_http_test.ps1 [-BaseUrl http://localhost:8080]
  Exit code 0 = all checks passed.
#>
param([string]$BaseUrl = "http://localhost:8080")

$ErrorActionPreference = "Stop"
$script:pass = 0; $script:fail = 0
$tmp = Join-Path ([System.IO.Path]::GetTempPath()) "citypulse-http-test"
New-Item -ItemType Directory -Force $tmp | Out-Null

function Check([bool]$ok, [string]$name, [string]$detail = "") {
  if ($ok) { $script:pass++; Write-Host "PASS  $name" }
  else { $script:fail++; Write-Host "FAIL  $name  $detail" -ForegroundColor Red }
}

# Calls the API with curl.exe; returns @{ Status; Json; Headers; Body }
function Call([string]$Method, [string]$Path, $Body = $null, [string]$Origin = "", [string]$ContentType = "application/json") {
  $bodyFile = Join-Path $tmp "body.out"; $hdrFile = Join-Path $tmp "headers.out"
  Remove-Item $bodyFile -ErrorAction SilentlyContinue
  $cargs = @("-s", "-X", $Method, "-o", $bodyFile, "-D", $hdrFile, "-w", "%{http_code}")
  if ($Origin) { $cargs += @("-H", "Origin: $Origin") }
  if ($null -ne $Body) {
    $inFile = Join-Path $tmp "body.in"
    $text = if ($Body -is [string]) { $Body } else { ConvertTo-Json -InputObject $Body -Depth 6 -Compress }
    [System.IO.File]::WriteAllText($inFile, $text, (New-Object System.Text.UTF8Encoding($false)))
    $cargs += @("-H", "Content-Type: $ContentType", "--data-binary", "@$inFile")
  }
  $status = [int](& curl.exe @cargs "$BaseUrl$Path")
  $raw = if (Test-Path $bodyFile) { [System.IO.File]::ReadAllText($bodyFile) } else { "" }
  $json = $null
  try { $json = $raw | ConvertFrom-Json } catch { }
  $headers = @{}
  foreach ($line in (Get-Content $hdrFile)) {
    if ($line -match '^([^:]+):\s*(.*)$') { $headers[$Matches[1].ToLower()] = $Matches[2].Trim() }
  }
  return @{ Status = $status; Json = $json; Headers = $headers; Body = $raw }
}

function IsError($r, [int]$status, [string]$code) {
  return $r.Status -eq $status -and $r.Json -and $r.Json.success -eq $false -and $r.Json.code -eq $code -and $r.Json.error
}

Write-Host "Testing $BaseUrl" -ForegroundColor Cyan

# ---- health / locations / roads
$r = Call GET "/api/health"
Check ($r.Status -eq 200 -and $r.Json.data.engine -eq "cpp" -and $r.Json.data.version) "GET /api/health" $r.Body
Check ($r.Headers["content-type"] -like "application/json*") "JSON content type"

$r = Call GET "/api/locations"
Check ($r.Status -eq 200 -and $r.Json.data.count -eq 34 -and $r.Json.data.locations[0].lat) "GET /api/locations"
$r = Call GET "/api/locations?name=Hope%20College"
Check ($r.Status -eq 200 -and $r.Json.data.location.id -eq "hope_college") "GET /api/locations?name= (hash lookup)"
Check (IsError (Call GET "/api/locations?name=atlantis") 404 "LOCATION_NOT_FOUND") "unknown location name -> 404"

$r = Call GET "/api/roads"
$road = $r.Json.data.roads | Where-Object { $_.id -eq "CBE-AVN-2" }
Check ($r.Status -eq 200 -and $r.Json.data.count -eq 47 -and $road.geometry.Count -gt 10 -and $road.baseSpeedKmh -gt 0 -and $road.category -and $road.congestion) "GET /api/roads (geometry, speed, category, congestion)"

# ---- routes
$r = Call POST "/api/route" @{ source = "gandhipuram"; destination = "peelamedu"; mode = "fastest"; vehicleType = "regular" }
$rec = $r.Json.data.recommended
Check ($r.Status -eq 200 -and $rec.pathIds[0] -eq "gandhipuram" -and $rec.roadIds.Count -ge 1 -and $rec.geometry.Count -gt 10 -and $rec.summary) "POST /api/route fastest"
$fast = Call POST "/api/route" @{ source = "Vadavalli"; destination = "Coimbatore Airport"; mode = "fastest" }
$short = Call POST "/api/route" @{ source = "vadavalli"; destination = "coimbatore_airport"; mode = "shortest" }
Check ($fast.Status -eq 200 -and $short.Status -eq 200 -and $short.Json.data.recommended.distanceKm -le $fast.Json.data.recommended.distanceKm) "shortest <= fastest distance (names accepted)"
$amb = Call POST "/api/route" @{ source = "gandhipuram"; destination = "singanallur"; mode = "fastest"; vehicleType = "ambulance" }
Check ($amb.Status -eq 200 -and $amb.Json.data.vehicleType -eq "ambulance" -and $amb.Json.data.costModel) "ambulance route"
Check (IsError (Call POST "/api/route" "{bad json") 400 "INVALID_JSON") "malformed JSON -> 400"
Check (IsError (Call POST "/api/route" @{ source = "gandhipuram" }) 400 "MISSING_FIELD") "missing field -> 400"
Check (IsError (Call POST "/api/route" @{ source = "gandhipuram"; destination = "gandhipuram" }) 400 "SAME_ENDPOINTS") "identical endpoints -> 400"
Check (IsError (Call POST "/api/route" @{ source = "gandhipuram"; destination = "atlantis" }) 404 "LOCATION_NOT_FOUND") "unknown location -> 404"

# ---- events
$r = Call GET "/api/events?limit=3"
Check ($r.Status -eq 200 -and $r.Json.data.events.Count -ge 1 -and $r.Json.data.events[0].timestamp -match '^\d{4}-\d\d-\d\dT') "GET /api/events?limit=3"
Check (IsError (Call GET "/api/events?limit=zero") 400 "INVALID_REQUEST") "bad limit -> 400"

# ---- removed endpoints
Check (IsError (Call POST "/api/traffic-scenario" @{ type = "close_road"; roadId = "CBE-AVN-3" }) 404 "NOT_FOUND") "traffic-scenario endpoint removed -> 404"
Check (IsError (Call POST "/api/simulation/reset" @{}) 404 "NOT_FOUND") "simulation/reset endpoint removed -> 404"
Check (IsError (Call GET "/api/signals") 404 "NOT_FOUND") "signals endpoint removed -> 404"

# ---- protocol behaviour
Check (IsError (Call GET "/api/route") 405 "METHOD_NOT_ALLOWED") "wrong method -> JSON 405"
Check (IsError (Call GET "/api/does-not-exist") 404 "NOT_FOUND") "unknown endpoint -> JSON 404"
$r = Call GET "/api/health" -Origin "http://localhost:5501"
Check ($r.Headers["access-control-allow-origin"] -eq "http://localhost:5501") "CORS: allowed origin echoed"
$r = Call GET "/api/health" -Origin "http://evil.example"
Check ((IsError $r 403 "ORIGIN_NOT_ALLOWED") -and -not $r.Headers.ContainsKey("access-control-allow-origin")) "CORS: unknown origin -> 403, no CORS header"
$r = Call POST "/api/route" @{ source = "gandhipuram"; destination = "peelamedu" } -Origin "http://evil.example"
Check (IsError $r 403 "ORIGIN_NOT_ALLOWED") "cross-site POST blocked before handler runs"
$r = Call POST "/api/route" '{"source":"gandhipuram","destination":"peelamedu"}' -ContentType "text/plain"
Check (IsError $r 415 "UNSUPPORTED_MEDIA_TYPE") "non-JSON POST -> 415"
$r = Call OPTIONS "/api/route" -Origin "http://127.0.0.1:5500"
Check ($r.Status -eq 204 -and $r.Headers["access-control-allow-origin"] -eq "http://127.0.0.1:5500" -and $r.Headers["access-control-allow-methods"] -like "*POST*" -and $r.Headers["access-control-allow-headers"] -like "*Content-Type*") "CORS preflight (allowed origin) -> 204 with CORS headers"
$r = Call OPTIONS "/api/route" -Origin "http://evil.example"
Check (-not $r.Headers.ContainsKey("access-control-allow-origin")) "CORS preflight (unknown origin) -> no CORS headers"

# ---- static files
$r = Call GET "/"
Check ($r.Status -eq 200 -and $r.Body -like "*CityPulse*") "GET / serves the frontend"
Check ((Call GET "/backend/data/network.json").Status -eq 404) "backend files are not served"
Check ((Call GET "/..%2fREADME.md").Status -ge 400) "path traversal rejected"

Write-Host ""
Write-Host "$($script:pass) passed, $($script:fail) failed"
exit $(if ($script:fail -eq 0) { 0 } else { 1 })
