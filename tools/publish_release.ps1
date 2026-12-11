<#
  Kerosene: publish one release on GitHub, with its notes and files. The release scripts (release_<version>.cmd) call
  it after the tag is pushed to GitHub; you can also run it by hand. Safe to run again: it makes what's missing and
  leaves what's already there.

    powershell -NoProfile -ExecutionPolicy Bypass -File tools\publish_release.ps1 `
      -Tag v0.10.2-alpha -Title "Kerosene 0.10.2-alpha" -NotesFile dist\RELEASE-0.10.2.md `
      -Assets "dist\Kerosene-0.10.2-alpha-victory-darner.zip;dist\Kerosene-0.10.2-alpha-larp.zip;dist\Kerosene-0.10.2-alpha-SHA256SUMS.txt"

  The SHA-256 list (release.bat makes it) must be attached too: update.bat only installs a release it can check.

  GitHub only: uses the GitHub CLI (gh, logged in). The tag must already be on GitHub (git push origin <tag>).
  Nothing is sent anywhere else: the mirror at git.kerosene.gg is yours to bring up to date by hand.

  Exit codes: 0 done; 1 the GitHub release failed.
#>
param(
  [Parameter(Mandatory = $true)][string]$Tag,
  [Parameter(Mandatory = $true)][string]$Title,
  [Parameter(Mandatory = $true)][string]$NotesFile,
  [Parameter(Mandatory = $true)][string]$Assets,          # paths separated by ;
  [string]$Repo = 'ACDevkit/Kerosene'                     # on GitHub
)

$ErrorActionPreference = 'Stop'

function Say([string]$msg) { Write-Host " $msg" }
function Fail([string]$msg) { Write-Host " $msg" -ForegroundColor Red }

# ---- Inputs --------------------------------------------------------------------------------------------------
$files = @($Assets.Split(';') | Where-Object { $_.Trim() } | ForEach-Object { (Resolve-Path -LiteralPath $_.Trim()).Path })
if (-not (Test-Path -LiteralPath $NotesFile)) { Fail "Missing the release notes: $NotesFile"; exit 1 }
$NotesFile = (Resolve-Path -LiteralPath $NotesFile).Path
$notes = [string][IO.File]::ReadAllText((Resolve-Path -LiteralPath $NotesFile).ProviderPath, [Text.Encoding]::UTF8)
if (-not $files.Count) { Fail 'No files to attach (-Assets).'; exit 1 }

# Windows PowerShell 5.1 turns a program's error output into a stopping error when it's redirected and
# $ErrorActionPreference is Stop, so every gh call runs through this, and is judged by its exit code.
function Run([scriptblock]$b) { $ErrorActionPreference = 'Continue'; & $b }

# ---- GitHub ----------------------------------------------------------------------------------
function Publish-GitHub {
  Say "GitHub ($Repo):"
  if (-not (Get-Command gh -ErrorAction SilentlyContinue)) { Fail '  The GitHub CLI (gh) is not installed: https://cli.github.com'; return $false }
  Run { & gh auth status *> $null }
  if ($LASTEXITCODE -ne 0) { Fail '  The GitHub CLI isn''t logged in. Run: gh auth login'; return $false }
  Run { & gh api "repos/$Repo/git/ref/tags/$Tag" *> $null }
  if ($LASTEXITCODE -ne 0) { Fail "  The tag $Tag isn't on GitHub. Push it first: git push origin $Tag"; return $false }

  Run { & gh release view $Tag -R $Repo *> $null }
  if ($LASTEXITCODE -ne 0) {
    Run { & gh release create $Tag -R $Repo --verify-tag --latest --title $Title --notes-file $NotesFile @files } | Out-Host
    if ($LASTEXITCODE -ne 0) { Fail '  Making the GitHub release failed (above).'; return $false }
    Say "  Made the release $Tag."
  } else {
    Say "  The release $Tag is already there: adding any missing files."
    $have = @(Run { & gh release view $Tag -R $Repo --json assets -q '.assets[].name' })
    $missing = @($files | Where-Object { $have -notcontains [IO.Path]::GetFileName($_) })
    if ($missing.Count) {
      Run { & gh release upload $Tag -R $Repo @missing } | Out-Host
      if ($LASTEXITCODE -ne 0) { Fail '  Uploading to the GitHub release failed (above).'; return $false }
    }
  }
  # Read it back: every file there, the same size as here.
  $sizes = @{}
  $view = (@(Run { & gh release view $Tag -R $Repo --json assets }) -join "`n") | ConvertFrom-Json
  foreach ($a in @($view.assets)) { $sizes[[string]$a.name] = [long]$a.size }
  foreach ($f in $files) {
    $name = [IO.Path]::GetFileName($f)
    if (-not $sizes.ContainsKey($name) -or $sizes[$name] -ne (Get-Item -LiteralPath $f).Length) { Fail "  $name isn't on the GitHub release at its full size."; return $false }
  }
  Say "  Done: https://github.com/$Repo/releases/tag/$Tag"
  return $true
}

# ---- Publish -------------------------------------------------------------------------------------------------
Write-Host ''
Write-Host " Publishing $Title ($Tag) with $($files.Count) file(s) on GitHub"
$ok = $false
try { $ok = Publish-GitHub } catch { Fail "  $($_.Exception.Message)" }
if (-not $ok) { Fail 'The GitHub release is not done.'; exit 1 }
exit 0
