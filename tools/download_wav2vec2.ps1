<#
.SYNOPSIS
    Downloads facebook/wav2vec2-xlsr-53-espeak-cv-ft (the original PyTorch files) for
    LanguageTrainer, pinned to one commit, and verifies every file's size and SHA-256.

.DESCRIPTION
    Files go to <OutDir> (default: <project>\models\wav2vec2-source), the input of
    export_wav2vec2.bat. Interrupted downloads resume (curl -C -) from <file>.part;
    a file is renamed into place only after its hash matches, so a file in OutDir is
    always complete. Files that are already there and correct are skipped.

    Works with Windows PowerShell 5.1 and PowerShell 7; uses curl.exe (part of
    Windows 10 1803 and later).

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File download_wav2vec2.ps1
    powershell -ExecutionPolicy Bypass -File download_wav2vec2.ps1 -OutDir D:\models\wav2vec2-source
#>
param(
    [string]$OutDir = "",
    [string]$BaseUrl = "https://huggingface.co",
    [string]$Repo = "facebook/wav2vec2-xlsr-53-espeak-cv-ft",
    [string]$Revision = "2c733782da5604684829819a5eb744c193fe9398",
    [string]$Token = $env:HF_TOKEN,        # only for gated or private repositories
    [string]$FileList = ""                 # JSON [{name,size,sha256}] instead of the list below
)

$ErrorActionPreference = "Stop"

# The files of commit 2c733782 with their sizes and SHA-256 (the same values as
# Core/Downloader/ModelCatalog.cpp).
$files = @(
    @{ name = "config.json";              size = 1856;       sha256 = "4609fb49b7e1d28aecb2840da1926c40bd915bc6f1120a940afacf7159bbfb13" },
    @{ name = "preprocessor_config.json"; size = 212;        sha256 = "a2254a5b58f72cd4de3632f8eee64f3f098b7c1402128d2f419e7d00ae13e335" },
    @{ name = "special_tokens_map.json";  size = 85;         sha256 = "bb7068de1150661a10b55f9e4b12a0e77af8bf91f5e45e1b58afaf1d0e17f675" },
    @{ name = "tokenizer_config.json";    size = 412;        sha256 = "d663833dacef7d29f563e23029d448fe41415dbe5e8e6d5a98b598a5258c18d8" },
    @{ name = "vocab.json";               size = 4637;       sha256 = "d732ab2456c0c017930001dc9af0b41b3b93d25b2eb9740bf9d925508d7d87d0" },
    @{ name = "pytorch_model.bin";        size = 1263535127; sha256 = "04366b6c8d24099ef313cf02f0e58d26f5dddfda16edbfc8eb2c713d94a9f551" }
)
if ($FileList -ne "") {
    $files = @()
    foreach ($entry in (Get-Content -Raw -Path $FileList | ConvertFrom-Json)) {
        $files += @{ name = $entry.name; size = [int64]$entry.size; sha256 = $entry.sha256 }
    }
}

if ($OutDir -eq "") {
    $OutDir = Join-Path (Split-Path -Parent $PSScriptRoot) "models\wav2vec2-source"
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

$onWindows = ($env:OS -eq "Windows_NT")
$curl = if ($onWindows) { "curl.exe" } else { "curl" }
if (-not (Get-Command $curl -ErrorAction SilentlyContinue)) {
    Write-Host "[error] $curl not found (it is part of Windows 10 1803 and later)." -ForegroundColor Red
    exit 1
}

function Get-Sha256([string]$path) {
    return (Get-FileHash -Algorithm SHA256 -LiteralPath $path).Hash.ToLowerInvariant()
}

function Test-Complete([string]$path, $file) {
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { return $false }
    if ((Get-Item -LiteralPath $path).Length -ne $file.size) { return $false }
    return ((Get-Sha256 $path) -eq $file.sha256)
}

$total = ($files | ForEach-Object { $_.size } | Measure-Object -Sum).Sum
Write-Host ("{0} @ {1}" -f $Repo, $Revision.Substring(0, 8))
Write-Host ("-> {0}  ({1:N1} MB)" -f $OutDir, ($total / 1MB))

$failed = 0
foreach ($file in $files) {
    $target = Join-Path $OutDir $file.name
    $part = "$target.part"
    $url = "$BaseUrl/$Repo/resolve/$Revision/$($file.name)"

    if (Test-Complete $target $file) {
        Write-Host ("  {0,-26} already complete" -f $file.name) -ForegroundColor DarkGray
        continue
    }
    if (Test-Path -LiteralPath $target) {
        Remove-Item -LiteralPath $target -Force   # wrong size or content
    }
    if ((Test-Path -LiteralPath $part) -and ((Get-Item -LiteralPath $part).Length -gt $file.size)) {
        Remove-Item -LiteralPath $part -Force     # longer than the file can be
    }

    Write-Host ("  {0,-26} {1:N1} MB" -f $file.name, ($file.size / 1MB))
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
            # 33: the server cannot resume; 22: HTTP error (416 when the .part does not fit).
            # Start this file over once, then give up.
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
    if ($hash -ne $file.sha256) {
        Remove-Item -LiteralPath $part -Force   # a resumed corrupt file would never recover
        Write-Host "    [error] SHA-256 is $hash, expected $($file.sha256); deleted, run again" -ForegroundColor Red
        $failed++
        continue
    }
    Move-Item -LiteralPath $part -Destination $target -Force
    Write-Host "    verified" -ForegroundColor Green
}

if ($failed -gt 0) {
    Write-Host "$failed file(s) failed. Run the script again: finished files are kept, partial ones resume." -ForegroundColor Red
    exit 1
}
Write-Host "All files are complete and verified in $OutDir" -ForegroundColor Green
Write-Host "Next: tools\export_wav2vec2.bat  (converts them to ONNX)"
exit 0
