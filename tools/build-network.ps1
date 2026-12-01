<#
  CityPulse - build-network.ps1

  Generates backend/data/network.json from backend/data/network.source.json.

  For every road (graph edge) it asks the public OSRM demo server for the driving
  path between the two endpoint coordinates, so each edge carries real
  OpenStreetMap road geometry and a real road distance. Free-flow travel time is
  derived from the road's freeFlowSpeedKmh value in the source file.

  Run once whenever the source file changes (needs internet access):
    powershell -ExecutionPolicy Bypass -File tools\build-network.ps1

  Road data (c) OpenStreetMap contributors, ODbL. Routing geometry: OSRM project.
  The OSRM demo server allows light use only (max 1 request/second); this script
  respects that.
#>
param(
  [string]$OsrmUrl = "https://router.project-osrm.org",
  [double]$ToleranceDeg = 0.00004   # ~4.5 m Douglas-Peucker simplification
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$srcPath = Join-Path $root "backend\data\network.source.json"
$outPath = Join-Path $root "backend\data\network.json"

$src = Get-Content -Raw $srcPath | ConvertFrom-Json
$byId = @{}
foreach ($l in $src.locations) { $byId[$l.id] = $l }

function Get-PerpDistance($p, $a, $b) {
  $dx = $b[1] - $a[1]; $dy = $b[0] - $a[0]
  if ($dx -eq 0 -and $dy -eq 0) { return [math]::Sqrt([math]::Pow($p[1]-$a[1],2) + [math]::Pow($p[0]-$a[0],2)) }
  $t = (($p[1]-$a[1])*$dx + ($p[0]-$a[0])*$dy) / ($dx*$dx + $dy*$dy)
  $t = [math]::Max(0, [math]::Min(1, $t))
  $px = $a[1] + $t*$dx; $py = $a[0] + $t*$dy
  return [math]::Sqrt([math]::Pow($p[1]-$px,2) + [math]::Pow($p[0]-$py,2))
}

function Invoke-Simplify($pts, $tol) {
  if ($pts.Count -le 2) { return ,$pts }
  $keep = New-Object bool[] $pts.Count
  $keep[0] = $true; $keep[$pts.Count-1] = $true
  $stack = New-Object System.Collections.Stack
  $stack.Push(@(0, ($pts.Count-1)))
  while ($stack.Count -gt 0) {
    $range = $stack.Pop(); $s = $range[0]; $e = $range[1]
    $maxD = 0; $idx = -1
    for ($i = $s + 1; $i -lt $e; $i++) {
      $d = Get-PerpDistance $pts[$i] $pts[$s] $pts[$e]
      if ($d -gt $maxD) { $maxD = $d; $idx = $i }
    }
    if ($maxD -gt $tol -and $idx -gt 0) {
      $keep[$idx] = $true
      $stack.Push(@($s, $idx)); $stack.Push(@($idx, $e))
    }
  }
  $result = New-Object System.Collections.ArrayList
  for ($i = 0; $i -lt $pts.Count; $i++) { if ($keep[$i]) { [void]$result.Add($pts[$i]) } }
  return ,$result.ToArray()
}

$inv = [System.Globalization.CultureInfo]::InvariantCulture
$roadJson = New-Object System.Collections.ArrayList
$totalPts = 0

foreach ($road in $src.roads) {
  $a = $byId[$road.from]; $b = $byId[$road.to]
  if (-not $a -or -not $b) { throw "Road $($road.id) references unknown location" }
  $coords = "{0},{1};{2},{3}" -f $a.lng.ToString($inv), $a.lat.ToString($inv), $b.lng.ToString($inv), $b.lat.ToString($inv)
  $url = "$OsrmUrl/route/v1/driving/$coords" + "?overview=full&geometries=geojson"
  $res = Invoke-RestMethod -Uri $url -Headers @{ "User-Agent" = "CityPulse-student-project/1.0 build-network" }
  if ($res.code -ne "Ok") { throw "OSRM failed for $($road.id): $($res.code)" }

  $route = $res.routes[0]
  # GeoJSON is [lng, lat]; store as [lat, lng] to match Leaflet
  $pts = @($route.geometry.coordinates | ForEach-Object { ,@([math]::Round([double]$_[1], 5), [math]::Round([double]$_[0], 5)) })
  # Snap the ends exactly onto the graph nodes so consecutive edges join cleanly
  $pts = @(,@($a.lat, $a.lng)) + $pts + @(,@($b.lat, $b.lng))
  $simple = Invoke-Simplify $pts $ToleranceDeg
  $totalPts += $simple.Count

  $distKm = [math]::Round($route.distance / 1000.0, 1)
  $timeMin = [math]::Round($distKm / $road.freeFlowSpeedKmh * 60.0, 1)
  $geom = ($simple | ForEach-Object { "[" + $_[0].ToString($inv) + "," + $_[1].ToString($inv) + "]" }) -join ","

  $meta = [ordered]@{
    id = $road.id; name = $road.name; category = $road.category; from = $road.from; to = $road.to
    distanceKm = $distKm; baseSpeedKmh = $road.freeFlowSpeedKmh; baseTimeMinutes = $timeMin
    condition = $road.condition
  }
  $metaJson = (ConvertTo-Json -InputObject $meta -Compress)
  [void]$roadJson.Add($metaJson.TrimEnd("}") + ",""geometry"":[" + $geom + "]}")
  Write-Host ("{0,-10} {1,6} km  {2,5} min  {3,4} pts  {4}" -f $road.id, $distKm, $timeMin, $simple.Count, $road.name)
  Start-Sleep -Milliseconds 1100
}

$locJson = ConvertTo-Json -InputObject @($src.locations) -Depth 4 -Compress
$header = ConvertTo-Json -InputObject ([ordered]@{
  region = $src.region
  generatedAt = (Get-Date).ToUniversalTime().ToString("o")
  attribution = "Road geometry (c) OpenStreetMap contributors (ODbL), routed with OSRM"
}) -Compress
$json = $header.TrimEnd("}") + ",""locations"":" + $locJson + ",""roads"":[" + ($roadJson -join ",`n") + "]}"
[System.IO.File]::WriteAllText($outPath, $json, (New-Object System.Text.UTF8Encoding($false)))
Write-Host "Wrote $outPath ($($src.roads.Count) roads, $totalPts geometry points)"
