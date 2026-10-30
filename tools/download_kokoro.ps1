<#
.SYNOPSIS
    Downloads Kokoro-82M v1.0 in ONNX form (onnx-community/Kokoro-82M-v1.0-ONNX, Apache-2.0)
    for LanguageTrainer: the model and the English voices, verified by size and SHA-256.

.DESCRIPTION
    Files keep the repository layout under <OutDir> (default <project>\models\kokoro):
        onnx\model.onnx         the full-precision model (about 310 MB)
        voices\<voice>.bin      the 18 English voices the app offers (about 0.5 MB each)
        config.json             the model configuration (phoneme vocabulary)

    The default -Revision is the commit Core/Downloader/ModelCatalog.cpp pins ("kokoro-en");
    -Revision "" takes the repository's current commit instead. The commit, sizes and SHA-256
    of every file are written to <OutDir>\kokoro-pins.json (the values the catalogue pins). LFS files are checked against the hash Hugging
    Face reports. Interrupted downloads resume; a file is moved into place only when it is
    complete and verified.

    Works with Windows PowerShell 5.1 and PowerShell 7; uses curl.exe.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File download_kokoro.ps1
    powershell -ExecutionPolicy Bypass -File download_kokoro.ps1 -Revision <commit> -OutDir D:\models\kokoro
#>
param(
    [string]$OutDir = "",
    [string]$BaseUrl = "https://huggingface.co",
    [string]$Repo = "onnx-community/Kokoro-82M-v1.0-ONNX",
    [string]$Revision = "1939ad2a8e416c0acfeecc08a694d14ef25f2231",
    [string]$Token = $env:HF_TOKEN
)

$ErrorActionPreference = "Stop"

$voices = @("af_heart", "af_bella", "af_nicole", "af_sarah", "af_sky",
            "am_adam", "am_michael", "am_echo", "am_eric", "am_liam",
            "bf_emma", "bf_alice", "bf_isabella", "bf_lily",
            "bm_george", "bm_daniel", "bm_fable", "bm_lewis")
$wanted = @("onnx/model.onnx", "config.json") + ($voices | ForEach-Object { "voices/$_.bin" })

if ($OutDir -eq "") {
    $OutDir = Join-Path (Split-Path -Parent $PSScriptRoot) "models\kokoro"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

$onWindows = ($env:OS -eq "Windows_NT")
$curl = if ($onWindows) { "curl.exe" } else { "curl" }
if (-not (Get-Command $curl -ErrorAction SilentlyContinue)) {
    Write-Host "[error] $curl not found (it is part of Windows 10 1803 and later)." -ForegroundColor Red
    exit 1
}
$headers = @{}
if ($Token) { $headers["Authorization"] = "Bearer $Token" }

function Get-Sha256([string]$path) {
    return (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant()
}

# --- 1. the commit and the files' sizes and LFS hashes ------------------------------
if ($Revision -eq "") {
    $info = Invoke-RestMethod -Headers $headers -Uri "$BaseUrl/api/models/$Repo/revision/main"
    $Revision = $info.sha
}
Write-Host ("{0} @ {1}" -f $Repo, $Revision)
$listing = @{}
foreach ($folder in @("", "onnx", "voices")) {
    $uri = "$BaseUrl/api/models/$Repo/tree/$Revision"
    if ($folder -ne "") { $uri += "/$folder" }
    foreach ($item in (Invoke-RestMethod -Headers $headers -Uri $uri)) {
        if ($item.type -eq "file") { $listing[$item.path] = $item }
    }
}
$files = @()
foreach ($path in $wanted) {
    if (-not $listing.ContainsKey($path)) {
        Write-Host "[error] $path is not in $Repo @ $Revision" -ForegroundColor Red
        exit 1
    }
    $item = $listing[$path]
    $lfsHash = $null
    if ($item.lfs) { $lfsHash = $item.lfs.oid }
    $files += @{ path = $path; size = [int64]$item.size; lfs = $lfsHash }
}
$total = ($files | ForEach-Object { $_.size } | Measure-Object -Sum).Sum
Write-Host ("-> {0}  ({1:N1} MB)" -f $OutDir, ($total / 1MB))

# --- 2. download and verify -----------------------------------------------------------
$failed = 0
$pins = @()
foreach ($file in $files) {
    $target = Join-Path $OutDir ($file.path -replace "/", "\")
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
    $part = "$target.part"
    $url = "$BaseUrl/$Repo/resolve/$Revision/$($file.path)"

    $complete = (Test-Path -LiteralPath $target -PathType Leaf) -and ((Get-Item -LiteralPath $target).Length -eq $file.size)
    if ($complete -and $file.lfs) { $complete = ((Get-Sha256 $target) -eq $file.lfs) }
    if ($complete) {
        Write-Host ("  {0,-24} already complete" -f $file.path) -ForegroundColor DarkGray
        $pins += [ordered]@{ path = $file.path; size = $file.size; sha256 = (Get-Sha256 $target) }
        continue
    }
    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Force }
    if ((Test-Path -LiteralPath $part) -and ((Get-Item -LiteralPath $part).Length -gt $file.size)) {
        Remove-Item -LiteralPath $part -Force
    }

    Write-Host ("  {0,-24} {1:N1} MB" -f $file.path, ($file.size / 1MB))
    $arguments = @("-L", "--fail", "--retry", "5", "--retry-delay", "3", "--connect-timeout", "30",
                   "--speed-limit", "1", "--speed-time", "60", "-C", "-", "-o", $part)
    if ($Token) { $arguments += @("-H", "Authorization: Bearer $Token") }
    if ($file.size -lt 1MB) { $arguments += "-sS" } else { $arguments += "--progress-bar" }
    $arguments += $url

    $done = $false
    for ($attempt = 1; $attempt -le 3 -and -not $done; $attempt++) {
        & $curl @arguments
        $code = $LASTEXITCODE
        if ($code -eq 0) {
            $done = $true
        } elseif ($code -eq 33 -or $code -eq 22) {
            if (Test-Path -LiteralPath $part) { Remove-Item -LiteralPath $part -Force }
            if ($attempt -ge 2) { break }
        } else {
            Write-Host "    curl exit code $code, retrying (resumes)..." -ForegroundColor Yellow
            Start-Sleep -Seconds (5 * $attempt)
        }
    }
    if (-not $done) {
        Write-Host "    [error] download failed: $url" -ForegroundColor Red
        $failed++
        continue
    }
    $length = (Get-Item -LiteralPath $part).Length
    if ($length -ne $file.size) {
        Write-Host ("    [error] {0} bytes, expected {1}; run again to resume" -f $length, $file.size) -ForegroundColor Red
        $failed++
        continue
    }
    $hash = Get-Sha256 $part
    if ($file.lfs -and $hash -ne $file.lfs) {
        Remove-Item -LiteralPath $part -Force
        Write-Host "    [error] SHA-256 is $hash, expected $($file.lfs); deleted, run again" -ForegroundColor Red
        $failed++
        continue
    }
    Move-Item -LiteralPath $part -Destination $target -Force
    $pins += [ordered]@{ path = $file.path; size = $file.size; sha256 = $hash }
    Write-Host "    verified" -ForegroundColor Green
}

if ($failed -gt 0) {
    Write-Host "$failed file(s) failed. Run the script again: finished files are kept, partial ones resume." -ForegroundColor Red
    exit 1
}

# --- 3. the pins for the catalogue ----------------------------------------------------------
$pinFile = Join-Path $OutDir "kokoro-pins.json"
[ordered]@{ repo = $Repo; revision = $Revision; files = $pins } | ConvertTo-Json -Depth 4 | Set-Content -Encoding UTF8 -Path $pinFile
Write-Host "All files are complete and verified in $OutDir" -ForegroundColor Green
Write-Host "Pins written to $pinFile"
exit 0
