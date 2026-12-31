<#
.SYNOPSIS
  dao 0.2.1 Windows Release build (dao + dao-code + dao-video), raw-byte skill sync, CTest gate, NTFS atomic install, and doctor check.
.DESCRIPTION
  Supports MSYS2 UCRT64 (Ninja / MinGW Makefiles), DM v3.5.4 probing (-DmRoot -> $env:DM_ROOT -> ../DM -> ../dm -> ../DM_simple,
  falling back to https://github.com/dm-mdz/dm.git tag v3.5.4), raw-byte sync of all 5 SG4 SKILL.md targets BEFORE CTest
  (eliminating SG4 deadlock), optional dao-code & dao-video build/install (existence-gated for single-flow OSS exports),
  safe NTFS rename-swap of running binaries, minimal vars.json bootstrap, git core.hooksPath setup, and dao check --all-flows / doctor.
#>
[CmdletBinding()]
param(
  [switch]$SkipBuild,
  [switch]$SkipTests,
  [switch]$SkipDaoCode,
  [switch]$SkipDaoCodeTests,
  [switch]$SkipDaoVideo,
  [switch]$SkipDaoVideoTests,
  [switch]$NoDoctor,
  [switch]$NoVars,
  [switch]$SkipHostSync,
  [string]$BossMajorApproval = "",
  [string]$BinDir = (Join-Path $env:USERPROFILE ".local\bin"),
  [string]$BuildDir = "",
  [string]$DaoCodeBuildDir = "",
  [string]$DaoVideoBuildDir = "",
  [string]$DmRoot = "",
  [string]$PrebuiltBin = "",
  [string]$PrebuiltSha256 = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$ScriptDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$RepoRoot = (Resolve-Path (Join-Path $ScriptDir "..")).Path
$SrcDir = Join-Path $RepoRoot "ti\qi\public\dao-c"
if ([string]::IsNullOrWhiteSpace($BuildDir)) {
  $BuildDir = Join-Path $SrcDir "build-release"
}
$DaoCodeSrcDir = Join-Path $RepoRoot "yong\code-flow\qi\public\dao-code"
if ([string]::IsNullOrWhiteSpace($DaoCodeBuildDir)) {
  $DaoCodeBuildDir = Join-Path $DaoCodeSrcDir "build-release"
}
$HasDaoCode = (-not $SkipDaoCode) -and (Test-Path -LiteralPath (Join-Path $DaoCodeSrcDir "CMakeLists.txt"))

$DaoVideoSrcDir = Join-Path $RepoRoot "yong\video-flow\qi\public\dao-video"
if ([string]::IsNullOrWhiteSpace($DaoVideoBuildDir)) {
  $DaoVideoBuildDir = Join-Path $DaoVideoSrcDir "build-release"
}
$HasDaoVideo = (-not $SkipDaoVideo) -and (Test-Path -LiteralPath (Join-Path $DaoVideoSrcDir "CMakeLists.txt"))

Write-Host "[dao install] Repo root: $RepoRoot"
Write-Host "[dao install] Target bin: $BinDir"

# 0. Verify mandatory baseline flow yong/code-flow
$CodeFlowDir = Join-Path $RepoRoot "yong\code-flow"
if (-not (Test-Path (Join-Path $CodeFlowDir "config.toml")) -or
    -not (Test-Path (Join-Path $CodeFlowDir "skill\code-flow\SKILL.md"))) {
  throw "[dao install] Missing baseline flow yong/code-flow (config.toml or skill/code-flow/SKILL.md)."
}
Write-Host "[dao install] Baseline flow ready: $CodeFlowDir"

# 0a. DAO-189 Gate 1b: Major-version main-line protection (MUST run BEFORE Step 0b -PrebuiltBin!)
function Get-DaoMajorFromBranch {
  param([string]$BranchName)
  if ([string]::IsNullOrWhiteSpace($BranchName)) { return 0 }
  $clean = $BranchName -replace '^(refs/heads/|refs/remotes/origin/|origin/)', ''
  if ($clean -match '(?:^|[-/._])v([0-9]+)(?:$|[-/._])') {
    return [int]$Matches[1]
  }
  return 0
}

function Get-DaoMajorFromConfig {
  param([string]$CfgPath)
  if (-not (Test-Path -LiteralPath $CfgPath -PathType Leaf)) { return 0 }
  $maj = 0
  $inRel = $false
  foreach ($rawLine in (Get-Content -LiteralPath $CfgPath -Encoding UTF8)) {
    $line = ($rawLine -replace '#.*$', '').Trim()
    if ([string]::IsNullOrWhiteSpace($line)) { continue }
    if ($line -match '^\[([^\]]+)\]$') {
      $inRel = ($Matches[1].Trim() -eq 'release')
      continue
    }
    if ($line -match '^card_format\s*=\s*["'']json["'']$') {
      if ($maj -lt 6) { $maj = 6 }
    }
    if ($inRel -and ($line -match '^major_line\s*=\s*([0-9]+)$')) {
      $val = [int]$Matches[1]
      if ($val -gt $maj) { $maj = $val }
    }
  }
  return $maj
}

function Get-DaoCmakeMajor {
  param([string]$CmakePath)
  if (-not (Test-Path -LiteralPath $CmakePath -PathType Leaf)) { return -1 }
  $txt = Get-Content -LiteralPath $CmakePath -Raw -Encoding UTF8
  if ($txt -match '(?s)project\s*\(\s*dao\b[^)]*\bVERSION\s+([0-9]+)\.') {
    return [int]$Matches[1]
  }
  return -1
}

function Get-DaoVersionFileMajor {
  param([string]$VerPath)
  if (-not (Test-Path -LiteralPath $VerPath -PathType Leaf)) { return -1 }
  $txt = (Get-Content -LiteralPath $VerPath -Raw -Encoding UTF8).Trim()
  if ($txt -match '^v?([0-9]+)\.') {
    return [int]$Matches[1]
  }
  return -1
}

function Resolve-PrimaryPolicyRoot {
  param([string]$FallbackRoot)
  if (Get-Command git -ErrorAction SilentlyContinue) {
    $wtLines = @(& git -C $FallbackRoot worktree list --porcelain 2>$null)
    if ($LASTEXITCODE -eq 0) {
      foreach ($ln in $wtLines) {
        if ($ln -match '^worktree\s+(.+)$') {
          return $Matches[1].Trim()
        }
      }
    }
  }
  return $FallbackRoot
}

function Read-HostBaseline {
  param([string]$Path)
  $res = @{ Major = 0; PolicyRoot = "" }
  if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $res }
  foreach ($rawLine in (Get-Content -LiteralPath $Path -Encoding UTF8)) {
    $line = ($rawLine -replace '#.*$', '').Trim()
    if ($line -match '^HOST_MAJOR=([0-9]+)$') {
      $res.Major = [int]$Matches[1]
    } elseif ($line -match '^HOST_POLICY_ROOT=(.+)$') {
      $res.PolicyRoot = $Matches[1].Trim()
    }
  }
  return $res
}

function Get-HostInstalledMajorFromBin {
  param([string]$DaoBin)
  if (-not (Test-Path -LiteralPath $DaoBin -PathType Leaf)) { return 0 }
  $PrevEap = $ErrorActionPreference
  try {
    $ErrorActionPreference = "Continue"
    & $DaoBin help route-render *> $null
    if ($LASTEXITCODE -eq 0) { return 6 }
    return 5
  } finally {
    $ErrorActionPreference = $PrevEap
  }
}

$TrustedDao = Join-Path $env:USERPROFILE ".local\bin\dao.exe"
$HasTrustedDao = Test-Path -LiteralPath $TrustedDao -PathType Leaf
$HostBaselineFile = Join-Path $env:USERPROFILE ".local\share\dao\host_baseline.env"
$HostBaseline = Read-HostBaseline -Path $HostBaselineFile

$PrimaryWt = Resolve-PrimaryPolicyRoot -FallbackRoot $RepoRoot
$NormRepoRoot = [System.IO.Path]::GetFullPath($RepoRoot).TrimEnd('\', '/')
$NormPrimaryWt = [System.IO.Path]::GetFullPath($PrimaryWt).TrimEnd('\', '/')
$IsLinkedWorktree = -not [string]::Equals($NormPrimaryWt, $NormRepoRoot, [System.StringComparison]::OrdinalIgnoreCase)

$CurBranch = ""
if (Get-Command git -ErrorAction SilentlyContinue) {
  $brOut = (& git -C $RepoRoot symbolic-ref --short HEAD 2>$null)
  if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($brOut)) {
    $CurBranch = ([string]$brOut).Trim()
  }
}

$PolicyRoot = ""
$HasIndependentPolicyRoot = $false
$TargetMajor = 0

if ($IsLinkedWorktree) {
  $PolicyRoot = $PrimaryWt
  $HasIndependentPolicyRoot = $true
  $PolicyBranch = ""
  if (Get-Command git -ErrorAction SilentlyContinue) {
    $pBrOut = (& git -C $PolicyRoot symbolic-ref --short HEAD 2>$null)
    if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($pBrOut)) {
      $PolicyBranch = ([string]$pBrOut).Trim()
    }
  }
  $TargetMajor = Get-DaoMajorFromConfig -CfgPath (Join-Path $PolicyRoot "ti\config.toml")
  if ($TargetMajor -le 0) { $TargetMajor = Get-DaoMajorFromBranch -BranchName $PolicyBranch }
  if ($TargetMajor -le 0) { $TargetMajor = 5 }
  if ($HasTrustedDao -and ($HostBaseline.Major -gt 0) -and ($HostBaseline.Major -lt $TargetMajor)) {
    $TargetMajor = $HostBaseline.Major
  }
} else {
  # Standalone non-worktree checkout: NEVER self-bootstrap target major from candidate repo!
  $CandPolicyRoots = @()
  if (-not [string]::IsNullOrWhiteSpace($env:DAO_HOST_POLICY_ROOT)) {
    $CandPolicyRoots += $env:DAO_HOST_POLICY_ROOT.Trim()
  }
  if (-not [string]::IsNullOrWhiteSpace($HostBaseline.PolicyRoot)) {
    $CandPolicyRoots += $HostBaseline.PolicyRoot
  }
  foreach ($cpr in $CandPolicyRoots) {
    if ((Test-Path -LiteralPath (Join-Path $cpr "ti\config.toml") -PathType Leaf)) {
      $normCpr = [System.IO.Path]::GetFullPath($cpr).TrimEnd('\', '/')
      if (-not [string]::Equals($normCpr, $NormRepoRoot, [System.StringComparison]::OrdinalIgnoreCase)) {
        $PolicyRoot = $cpr
        $HasIndependentPolicyRoot = $true
        break
      }
    }
  }
  if ($HostBaseline.Major -gt 0) {
    $TargetMajor = $HostBaseline.Major
  } elseif ($HasIndependentPolicyRoot) {
    $PolicyBranch = ""
    if (Get-Command git -ErrorAction SilentlyContinue) {
      $pBrOut = (& git -C $PolicyRoot symbolic-ref --short HEAD 2>$null)
      if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace($pBrOut)) {
        $PolicyBranch = ([string]$pBrOut).Trim()
      }
    }
    $TargetMajor = Get-DaoMajorFromConfig -CfgPath (Join-Path $PolicyRoot "ti\config.toml")
    if ($TargetMajor -le 0) { $TargetMajor = Get-DaoMajorFromBranch -BranchName $PolicyBranch }
    if ($TargetMajor -le 0) { $TargetMajor = 5 }
  } elseif ($HasTrustedDao) {
    $TargetMajor = Get-HostInstalledMajorFromBin -DaoBin $TrustedDao
  } else {
    $TargetMajor = 5
  }
}

$SrcMajor = Get-DaoMajorFromBranch -BranchName $CurBranch
$SrcCfgMajor = Get-DaoMajorFromConfig -CfgPath (Join-Path $RepoRoot "ti\config.toml")
if ($SrcCfgMajor -gt $SrcMajor) { $SrcMajor = $SrcCfgMajor }

$SrcCmakeMaj = Get-DaoCmakeMajor -CmakePath (Join-Path $RepoRoot "ti\qi\public\dao-c\CMakeLists.txt")
$SrcVerMaj = Get-DaoVersionFileMajor -VerPath (Join-Path $RepoRoot "VERSION")
if ($HasIndependentPolicyRoot) {
  $PolCmakeMaj = Get-DaoCmakeMajor -CmakePath (Join-Path $PolicyRoot "ti\qi\public\dao-c\CMakeLists.txt")
  if (($PolCmakeMaj -ge 0) -and ($SrcCmakeMaj -gt $PolCmakeMaj) -and ($SrcMajor -le $TargetMajor)) {
    $SrcMajor = $TargetMajor + 1
  }
  $PolVerMaj = Get-DaoVersionFileMajor -VerPath (Join-Path $PolicyRoot "VERSION")
  if (($PolVerMaj -ge 0) -and ($SrcVerMaj -gt $PolVerMaj) -and ($SrcMajor -le $TargetMajor)) {
    $SrcMajor = $TargetMajor + 1
  }
} else {
  if ((($SrcCmakeMaj -gt 0) -or ($SrcVerMaj -gt 0)) -and ($TargetMajor -le 5) -and ($SrcMajor -le $TargetMajor)) {
    $SrcMajor = $TargetMajor + 1
  }
}

$CandidateMajor = if ($SrcMajor -gt 0) { $SrcMajor } else { 5 }

$NormBinDir = [System.IO.Path]::GetFullPath($BinDir).TrimEnd('\', '/')
$IsDefaultHostBin = $false
$HostBinRoots = @((Join-Path $env:USERPROFILE ".local\bin"))
if (-not [string]::IsNullOrWhiteSpace($env:HOME)) {
  $HostBinRoots += (Join-Path $env:HOME ".local\bin")
}
foreach ($hbr in $HostBinRoots) {
  $normHbr = [System.IO.Path]::GetFullPath($hbr).TrimEnd('\', '/')
  if ([string]::Equals($NormBinDir, $normHbr, [System.StringComparison]::OrdinalIgnoreCase) -or
      $NormBinDir.StartsWith("$normHbr\", [System.StringComparison]::OrdinalIgnoreCase)) {
    $IsDefaultHostBin = $true
    break
  }
}

$IsHostProd = $IsDefaultHostBin -or (-not $SkipHostSync)
$IsNonMainMajor = ($SrcMajor -gt $TargetMajor)
if ($IsHostProd -and $IsNonMainMajor) {
  # Pin host-trusted binary ONLY; NEVER fall back to candidate repo/worktree or -PrebuiltBin!
  $ApprovalRef = if (-not [string]::IsNullOrWhiteSpace($BossMajorApproval)) {
    $BossMajorApproval.Trim()
  } elseif (-not [string]::IsNullOrWhiteSpace($env:DAO_BOSS_MAJOR_APPROVAL)) {
    $env:DAO_BOSS_MAJOR_APPROVAL.Trim()
  } else {
    ""
  }
  $DisplayPolicyRoot = if ($HasIndependentPolicyRoot) { $PolicyRoot } else { "<primary_v${TargetMajor}_repo>" }
  $FixHint = "Record Boss settled S-ID containing MAJOR_PROMOTE_APPROVAL:v$TargetMajor->v$SrcMajor in primary repo ($DisplayPolicyRoot) and pass -BossMajorApproval <S-ID> (with DAO_HOST_POLICY_ROOT set for standalone clones), or stage isolated with -BinDir <tmp> -SkipHostSync -NoVars -NoDoctor."
  if (-not $HasTrustedDao) {
    throw "[dao install] ERR_MAJOR_PROMOTION_UNAPPROVED: host-trusted binary missing at $TrustedDao (fail-closed; candidate/prebuilt binaries are untrusted for major v$SrcMajor -> v$TargetMajor host install).`n[dao install] fix_hint: $FixHint"
  }
  if (-not $HasIndependentPolicyRoot) {
    throw "[dao install] ERR_MAJOR_PROMOTION_UNAPPROVED: standalone cross-major clone (v$SrcMajor -> host v$TargetMajor) has no independent host policy-root (cannot self-verify Boss approval against candidate repo $RepoRoot).`n[dao install] fix_hint: $FixHint"
  }
  & $TrustedDao help major-gate-check *> $null
  if ($LASTEXITCODE -ne 0) {
    throw "[dao install] ERR_MAJOR_PROMOTION_UNAPPROVED: host-trusted binary $TrustedDao lacks 'major-gate-check' (fail-closed for major v$SrcMajor -> v$TargetMajor host install).`n[dao install] fix_hint: $FixHint"
  }
  $GateArgs = @(
    "major-gate-check",
    "--repo", $RepoRoot,
    "--policy-root", $PolicyRoot,
    "--mode", "install",
    "--target-branch", "dao-v$TargetMajor",
    "--target-major", "$TargetMajor",
    "--source-major", "$SrcMajor",
    "--host-prod"
  )
  if (-not [string]::IsNullOrWhiteSpace($CurBranch)) {
    $GateArgs += @("--source-branch", $CurBranch)
  }
  if (-not [string]::IsNullOrWhiteSpace($ApprovalRef)) {
    $GateArgs += @("--boss-major-approval", $ApprovalRef)
  }
  & $TrustedDao @GateArgs
  if ($LASTEXITCODE -ne 0) {
    throw "[dao install] ERR_MAJOR_PROMOTION_UNAPPROVED: blocked unapproved major-line host install (source v$SrcMajor -> target v$TargetMajor, policy_root=$PolicyRoot).`n[dao install] fix_hint: $FixHint"
  }
  Write-Host "[dao install] Major-version promotion gate PASSED (v$TargetMajor -> v$SrcMajor, approval=$ApprovalRef)."
} elseif ($IsNonMainMajor) {
  Write-Host "[dao install] Isolated staging mode (-BinDir=$BinDir, -SkipHostSync): skipping host-production major gate (0 host files will be modified)."
}

# 0b. Optional build-once SHA-256 verified prebuilt binary reuse
$HasPrebuiltBin = -not [string]::IsNullOrWhiteSpace($PrebuiltBin)
$HasPrebuiltSha = -not [string]::IsNullOrWhiteSpace($PrebuiltSha256)
$VerifiedPrebuiltBin = $null
if ($HasPrebuiltSha -and -not $HasPrebuiltBin) {
  throw "[dao install] -PrebuiltSha256 requires -PrebuiltBin."
}
if ($HasPrebuiltBin) {
  if (-not $HasPrebuiltSha) {
    throw "[dao install] -PrebuiltBin requires -PrebuiltSha256 (12..64 hex chars)."
  }
  $ExpectedSha = $PrebuiltSha256.Trim().ToLowerInvariant()
  if ($ExpectedSha -notmatch '^[0-9a-f]{12,64}$') {
    throw "[dao install] Invalid -PrebuiltSha256 '$PrebuiltSha256' (expected 12..64 hex chars)."
  }
  if (-not (Test-Path -LiteralPath $PrebuiltBin -PathType Leaf)) {
    throw "[dao install] Prebuilt binary not found: $PrebuiltBin"
  }
  $VerifiedPrebuiltBin = (Resolve-Path -LiteralPath $PrebuiltBin).Path
  $ActualSha = (Get-FileHash -LiteralPath $VerifiedPrebuiltBin -Algorithm SHA256).Hash.ToLowerInvariant()
  if (-not $ActualSha.StartsWith($ExpectedSha, [System.StringComparison]::Ordinal)) {
    throw "[dao install] Prebuilt binary SHA-256 mismatch for $VerifiedPrebuiltBin (expected prefix=$ExpectedSha, actual=$ActualSha)."
  }
  Write-Host "[dao install] Reusing verified prebuilt dao binary: $VerifiedPrebuiltBin (sha256=$($ActualSha.Substring(0, 12)))"
  $SkipBuild = $true
  $SkipTests = $true
}

# 1. Toolchain & PATH probing (uses SystemDrive / ProgramFiles env vars, zero hardcoded drive letters)
$PrependPaths = @()
if ($env:SystemDrive) {
  $PrependPaths += (Join-Path $env:SystemDrive "msys64\ucrt64\bin")
}
if ($env:ProgramFiles) {
  $PrependPaths += (Join-Path $env:ProgramFiles "CMake\bin")
}
foreach ($p in $PrependPaths) {
  if ((Test-Path $p) -and (($env:PATH -split ";") -notcontains $p)) {
    $env:PATH = "$p;$env:PATH"
  }
}

function Resolve-BuiltExe {
  param(
    [string]$Dir,
    [string]$ExeName = "dao.exe"
  )
  $cands = @(
    (Join-Path $Dir $ExeName),
    (Join-Path $Dir "Release\$ExeName")
  )
  foreach ($c in $cands) {
    if (Test-Path $c) {
      return (Resolve-Path $c).Path
    }
  }
  return $null
}

function Install-FileAtomic {
  param(
    [string]$SourcePath,
    [string]$DestPath
  )
  $DestDir = Split-Path -Parent $DestPath
  if (-not (Test-Path -LiteralPath $DestDir)) {
    New-Item -ItemType Directory -Path $DestDir -Force | Out-Null
  }
  $Leaf = Split-Path -Leaf $DestPath
  # Best-effort cleanup of stale .old.* backups from prior installs
  Get-ChildItem -Path $DestDir -Filter "$Leaf.old.*" -ErrorAction SilentlyContinue | ForEach-Object {
    try {
      Remove-Item -LiteralPath $_.FullName -Force -ErrorAction Stop
    } catch {
      # Still held by an older process; ignore cleanly
    }
  }

  $TmpPath = Join-Path $DestDir "$Leaf.tmp.$PID"
  $OldPath = Join-Path $DestDir "$Leaf.old.$PID"
  [System.IO.File]::Copy($SourcePath, $TmpPath, $true)

  $MovedOld = $false
  try {
    if (Test-Path -LiteralPath $DestPath) {
      if (Test-Path -LiteralPath $OldPath) {
        Remove-Item -LiteralPath $OldPath -Force -ErrorAction SilentlyContinue
      }
      [System.IO.File]::Move($DestPath, $OldPath)
      $MovedOld = $true
    }
    [System.IO.File]::Move($TmpPath, $DestPath)
    if ($MovedOld) {
      try {
        Remove-Item -LiteralPath $OldPath -Force -ErrorAction Stop
      } catch {
        Write-Host "[dao install] Note: previous $Leaf is still running; parked at $OldPath"
      }
    }
  } catch {
    if ($MovedOld -and (Test-Path -LiteralPath $OldPath) -and -not (Test-Path -LiteralPath $DestPath)) {
      try {
        [System.IO.File]::Move($OldPath, $DestPath)
      } catch {
        Write-Warning "[dao install] Rollback move failed for ${DestPath}: $($_.Exception.Message)"
      }
    }
    if (Test-Path -LiteralPath $TmpPath) {
      Remove-Item -LiteralPath $TmpPath -Force -ErrorAction SilentlyContinue
    }
    throw
  }
}

function Sync-SkillRaw {
  param(
    [Parameter(Mandatory = $true)][string]$SourcePath,
    [Parameter(Mandatory = $true)][string]$DestPath
  )
  $srcFull = [System.IO.Path]::GetFullPath($SourcePath)
  $dstFull = [System.IO.Path]::GetFullPath($DestPath)
  if (Test-Path -LiteralPath $dstFull) {
    $srcHash = (Get-FileHash -LiteralPath $srcFull -Algorithm SHA256).Hash
    $dstHash = (Get-FileHash -LiteralPath $dstFull -Algorithm SHA256).Hash
    if ($srcHash -eq $dstHash) {
      return
    }
  }
  Install-FileAtomic -SourcePath $srcFull -DestPath $dstFull
}

# 2. Build dao (and dao-code / dao-video if present) BEFORE running CTest
if (-not $SkipBuild) {
  if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
    throw "[dao install] cmake not found. Install CMake or add it to PATH."
  }
  $CcFound = $null
  foreach ($cc in @("gcc", "clang", "cl")) {
    if (Get-Command $cc -ErrorAction SilentlyContinue) {
      $CcFound = $cc
      break
    }
  }
  if (-not $CcFound) {
    throw "[dao install] No C11 compiler (gcc/clang/cl) found in PATH."
  }

  $GenArgs = @()
  if (Get-Command ninja -ErrorAction SilentlyContinue) {
    $GenArgs = @("-G", "Ninja")
  } elseif (Get-Command mingw32-make -ErrorAction SilentlyContinue) {
    $GenArgs = @("-G", "MinGW Makefiles")
  } elseif (Get-Command make -ErrorAction SilentlyContinue) {
    $GenArgs = @("-G", "Unix Makefiles")
  }

  # Probe DM_ROOT: -DmRoot -> $env:DM_ROOT -> ../DM -> ../dm -> ../DM_simple (prefer public/ext/CMakeLists.txt) -> DM_FETCH_GIT
  $DmGitRepo = if (-not [string]::IsNullOrWhiteSpace($env:DM_GIT_REPO)) { $env:DM_GIT_REPO } else { "https://github.com/dm-mdz/dm.git" }
  $DmGitTag = if (-not [string]::IsNullOrWhiteSpace($env:DM_GIT_TAG)) { $env:DM_GIT_TAG } else { "v3.5.4" }

  $DmArgs = @()
  $DmCandidates = @()
  if (-not [string]::IsNullOrWhiteSpace($DmRoot)) { $DmCandidates += $DmRoot }
  if (-not [string]::IsNullOrWhiteSpace($env:DM_ROOT)) { $DmCandidates += $env:DM_ROOT }
  $ParentDir = Split-Path -Parent $RepoRoot
  $DmCandidates += (Join-Path $ParentDir "DM")
  $DmCandidates += (Join-Path $ParentDir "dm")
  $DmCandidates += (Join-Path $ParentDir "DM_simple")

  $ResolvedDm = $null
  foreach ($cand in $DmCandidates) {
    if ($cand -and
        (Test-Path -LiteralPath (Join-Path $cand "public\ext\CMakeLists.txt")) -and
        (Test-Path -LiteralPath (Join-Path $cand "public\CMakeLists.txt"))) {
      $ResolvedDm = (Resolve-Path -LiteralPath $cand).Path
      break
    }
  }
  if (-not $ResolvedDm) {
    foreach ($cand in $DmCandidates) {
      if ($cand -and (Test-Path -LiteralPath (Join-Path $cand "public\CMakeLists.txt"))) {
        $ResolvedDm = (Resolve-Path -LiteralPath $cand).Path
        break
      }
    }
  }
  if ($ResolvedDm) {
    Write-Host "[dao install] Using local DM_ROOT: $ResolvedDm"
    $DmArgs = @("-DDM_ROOT=$ResolvedDm")
  } else {
    Write-Host "[dao install] Local DM v3.5.4 not found (probed ../DM, ../dm, ../DM_simple); enabling -DDM_FETCH_GIT=ON ($DmGitRepo tag $DmGitTag)"
    $DmArgs = @("-DDM_FETCH_GIT=ON", "-DDM_GIT_REPO=$DmGitRepo", "-DDM_GIT_TAG=$DmGitTag")
  }

  $BuildTestsFlag = if ($SkipTests) { "OFF" } else { "ON" }
  Write-Host "[dao install] Configuring dao Release build ($BuildDir)..."
  & cmake -S $SrcDir -B $BuildDir @GenArgs `
    "-DCMAKE_BUILD_TYPE=Release" `
    "-DDAO_BUILD_TESTS=$BuildTestsFlag" `
    @DmArgs
  if ($LASTEXITCODE -ne 0) {
    throw "[dao install] CMake configure failed for dao (exit=$LASTEXITCODE)."
  }

  Write-Host "[dao install] Building dao (Release)..."
  & cmake --build $BuildDir --config Release --parallel
  if ($LASTEXITCODE -ne 0) {
    throw "[dao install] CMake build failed for dao (exit=$LASTEXITCODE)."
  }

  if ($HasDaoCode) {
    $DaoCodeTestsFlag = if (-not $SkipTests -and -not $SkipDaoCodeTests) { "ON" } else { "OFF" }
    Write-Host "[dao install] Configuring dao-code Release build ($DaoCodeBuildDir)..."
    & cmake -S $DaoCodeSrcDir -B $DaoCodeBuildDir @GenArgs `
      "-DCMAKE_BUILD_TYPE=Release" `
      "-DDC_BUILD_TESTS=$DaoCodeTestsFlag" `
      @DmArgs
    if ($LASTEXITCODE -ne 0) {
      throw "[dao install] CMake configure failed for dao-code (exit=$LASTEXITCODE)."
    }

    Write-Host "[dao install] Building dao-code (Release)..."
    & cmake --build $DaoCodeBuildDir --config Release --parallel
    if ($LASTEXITCODE -ne 0) {
      throw "[dao install] CMake build failed for dao-code (exit=$LASTEXITCODE)."
    }
  }

  if ($HasDaoVideo) {
    $DaoVideoTestsFlag = if (-not $SkipTests -and -not $SkipDaoVideoTests) { "ON" } else { "OFF" }
    Write-Host "[dao install] Configuring dao-video Release build ($DaoVideoBuildDir)..."
    & cmake -S $DaoVideoSrcDir -B $DaoVideoBuildDir @GenArgs `
      "-DCMAKE_BUILD_TYPE=Release" `
      "-DDV_BUILD_TESTS=$DaoVideoTestsFlag" `
      @DmArgs
    if ($LASTEXITCODE -ne 0) {
      throw "[dao install] CMake configure failed for dao-video (exit=$LASTEXITCODE)."
    }

    Write-Host "[dao install] Building dao-video (Release)..."
    & cmake --build $DaoVideoBuildDir --config Release --parallel
    if ($LASTEXITCODE -ne 0) {
      throw "[dao install] CMake build failed for dao-video (exit=$LASTEXITCODE)."
    }
  }
}

if ($VerifiedPrebuiltBin) {
  $BuiltBin = $VerifiedPrebuiltBin
} else {
  $BuiltBin = Resolve-BuiltExe -Dir $BuildDir -ExeName "dao.exe"
}
if (-not $BuiltBin) {
  throw "[dao install] Built binary dao.exe not found under $BuildDir."
}
$BuiltDaoCode = $null
if ($HasDaoCode) {
  $BuiltDaoCode = Resolve-BuiltExe -Dir $DaoCodeBuildDir -ExeName "dao-code.exe"
  if (-not $BuiltDaoCode -and -not $SkipBuild) {
    throw "[dao install] Built binary dao-code.exe not found under $DaoCodeBuildDir."
  }
}
$BuiltDaoVideo = $null
if ($HasDaoVideo) {
  $BuiltDaoVideo = Resolve-BuiltExe -Dir $DaoVideoBuildDir -ExeName "dao-video.exe"
  if (-not $BuiltDaoVideo -and -not $SkipBuild) {
    throw "[dao install] Built binary dao-video.exe not found under $DaoVideoBuildDir."
  }
}

# 3. Raw-byte sync of all skill sets & all 5 SG4 host SKILL.md targets BEFORE CTest (prevents SG4 deadlock)
if ($SkipHostSync) {
  Write-Host "[dao install] Skipped host SKILL.md sync (-SkipHostSync)."
} else {
  $SkillSources = @(
    @{ Name = "dao";        Src = (Join-Path $RepoRoot "ti\skill\dao\SKILL.md") },
    @{ Name = "code-flow";  Src = (Join-Path $RepoRoot "yong\code-flow\skill\code-flow\SKILL.md") },
    @{ Name = "video-flow"; Src = (Join-Path $RepoRoot "yong\video-flow\skill\video-flow\SKILL.md") },
    @{ Name = "novel-flow"; Src = (Join-Path $RepoRoot "yong\novel-flow\skill\novel-flow\SKILL.md") },
    @{ Name = "theme-flow"; Src = (Join-Path $RepoRoot "yong\theme-flow\skill\theme-flow\SKILL.md") },
    @{ Name = "ops-flow";   Src = (Join-Path $RepoRoot "yong\ops-flow\skill\ops-flow\SKILL.md") }
  )

  $HomeBases = @($env:USERPROFILE)
  if (-not [string]::IsNullOrWhiteSpace($env:HOME)) {
    $normUserProfile = [System.IO.Path]::GetFullPath($env:USERPROFILE).TrimEnd('\', '/')
    $normHome = [System.IO.Path]::GetFullPath($env:HOME).TrimEnd('\', '/')
    if (-not [string]::Equals($normHome, $normUserProfile, [System.StringComparison]::OrdinalIgnoreCase)) {
      $HomeBases += $normHome
    }
  }

  $PrimarySkillRoots = @()
  foreach ($hb in $HomeBases) {
    $PrimarySkillRoots += (Join-Path $hb ".gemini\config\plugins\dao\skills")
    $PrimarySkillRoots += (Join-Path $hb ".codex\skills")
    $PrimarySkillRoots += (Join-Path $hb ".claude\skills")
  }

  foreach ($root in $PrimarySkillRoots) {
    foreach ($sk in $SkillSources) {
      if (Test-Path -LiteralPath $sk.Src) {
        $dstDir = Join-Path $root $sk.Name
        if (-not (Test-Path -LiteralPath $dstDir)) {
          New-Item -ItemType Directory -Path $dstDir -Force | Out-Null
        }
        Sync-SkillRaw -SourcePath $sk.Src -DestPath (Join-Path $dstDir "SKILL.md")
      }
    }
  }

  $DaoSkillSrc = Join-Path $RepoRoot "ti\skill\dao\SKILL.md"
  if (Test-Path -LiteralPath $DaoSkillSrc) {
    $OptionalDaoSkillDirs = @()
    foreach ($hb in $HomeBases) {
      $OptionalDaoSkillDirs += (Join-Path $hb ".gemini\antigravity\skills")
      $OptionalDaoSkillDirs += (Join-Path $hb ".config\opencode\skills")
      $OptionalDaoSkillDirs += (Join-Path $hb ".agents\skills")
    }
    $OptionalDaoSkillDirs += (Join-Path $RepoRoot ".agents\skills")
    foreach ($optRoot in $OptionalDaoSkillDirs) {
      $existingFile = Join-Path (Join-Path $optRoot "dao") "SKILL.md"
      if ((Test-Path -LiteralPath $optRoot) -or (Test-Path -LiteralPath $existingFile)) {
        $dstDir = Join-Path $optRoot "dao"
        if (-not (Test-Path -LiteralPath $dstDir)) {
          New-Item -ItemType Directory -Path $dstDir -Force | Out-Null
        }
        Sync-SkillRaw -SourcePath $DaoSkillSrc -DestPath (Join-Path $dstDir "SKILL.md")
      }
    }
  }
  Write-Host "[dao install] Synced SKILL.md (raw bytes) to all active host skill roots."
}

# 4. Run CTest gate AFTER syncing SKILL.md (SG4 safe) and BEFORE replacing installed binaries
# Isolate CTest & dao check from caller agent-host session probe / flow / BotFlow env vars
function Invoke-WithCleanDaoEnv {
  param(
    [Parameter(Mandatory = $true)][scriptblock]$Action,
    [switch]$IsolateHome
  )
  $FixedVars = @(
    "ANTIGRAVITY_CONVERSATION_ID", "ANTIGRAVITY_TRAJECTORY_ID", "ANTIGRAVITY_APP_DATA_DIR",
    "CODEX_THREAD_ID", "CODEX_SESSION_ID", "OPENCODE_SESSION_ID",
    "DAO_TRANSCRIPT_PATH", "DAO_FLOW", "DAO_ROOT", "DAO_ORCHESTRATOR",
    "DAO_HUB_URL", "DAO_HUB_TOKEN", "DAO_HUB_TOKEN_FILE", "DAO_LOCAL_DIR",
    "DAO_HOME_OVERRIDE"
  )
  $ClearVars = New-Object System.Collections.Generic.List[string]
  foreach ($fv in $FixedVars) {
    $ClearVars.Add($fv)
  }
  foreach ($entry in [Environment]::GetEnvironmentVariables("Process").GetEnumerator()) {
    $k = [string]$entry.Key
    if ($k.StartsWith("BOTFLOW_", [System.StringComparison]::OrdinalIgnoreCase)) {
      $ClearVars.Add($k)
    }
  }
  $SavedEnv = @{}
  foreach ($cv in $ClearVars) {
    $SavedEnv[$cv] = [Environment]::GetEnvironmentVariable($cv, "Process")
    [Environment]::SetEnvironmentVariable($cv, $null, "Process")
  }
  $CleanLocalDir = Join-Path ([System.IO.Path]::GetTempPath()) ("dao_clean_local_" + [Guid]::NewGuid().ToString("N"))
  New-Item -ItemType Directory -Path $CleanLocalDir -Force | Out-Null
  [Environment]::SetEnvironmentVariable("DAO_LOCAL_DIR", $CleanLocalDir, "Process")
  $CleanHomeDir = $null
  if ($IsolateHome) {
    $CleanHomeDir = Join-Path ([System.IO.Path]::GetTempPath()) ("dao_clean_home_" + [Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Path $CleanHomeDir -Force | Out-Null
    [Environment]::SetEnvironmentVariable("DAO_HOME_OVERRIDE", $CleanHomeDir, "Process")
  }
  try {
    & $Action
  } finally {
    foreach ($cv in $ClearVars) {
      [Environment]::SetEnvironmentVariable($cv, $SavedEnv[$cv], "Process")
    }
    Remove-Item -Path $CleanLocalDir -Recurse -Force -ErrorAction SilentlyContinue
    if ($CleanHomeDir) {
      Remove-Item -Path $CleanHomeDir -Recurse -Force -ErrorAction SilentlyContinue
    }
  }
}

if (-not $SkipBuild -and -not $SkipTests) {
  Invoke-WithCleanDaoEnv -IsolateHome {
    Write-Host "[dao install] Running dao CTest suite..."
    & ctest --test-dir $BuildDir --output-on-failure
    if ($LASTEXITCODE -ne 0) {
      throw "[dao install] dao CTest failed (exit=$LASTEXITCODE); aborting install."
    }
    if ($HasDaoCode -and -not $SkipDaoCodeTests) {
      Write-Host "[dao install] Running dao-code Windows-native CTest suite (4/4; POSIX suites gate on WSL2/Linux/macOS)..."
      & ctest --test-dir $DaoCodeBuildDir -E "^(test_code_gate|test_code_sync|test_code_w57)$" --output-on-failure
      if ($LASTEXITCODE -ne 0) {
        throw "[dao install] dao-code CTest failed (exit=$LASTEXITCODE); aborting install."
      }
    }
    if ($HasDaoVideo -and -not $SkipDaoVideoTests) {
      Write-Host "[dao install] Running dao-video CTest rules suite (test_vid_rules; test_vid_integ pending 0.2.1 ti/config.toml sandbox update)..."
      & ctest --test-dir $DaoVideoBuildDir -R "^test_vid_rules$" --output-on-failure
      if ($LASTEXITCODE -ne 0) {
        throw "[dao install] dao-video CTest failed (exit=$LASTEXITCODE); aborting install."
      }
    }
  }
}

# 5. NTFS atomic swap for running binaries/scripts
if (-not (Test-Path $BinDir)) {
  New-Item -ItemType Directory -Path $BinDir -Force | Out-Null
}

$InstalledDao = Join-Path $BinDir "dao.exe"
Install-FileAtomic -SourcePath $BuiltBin -DestPath $InstalledDao
Write-Host "[dao install] Atomically installed: $InstalledDao"

if ($BuiltDaoCode) {
  $InstalledDaoCode = Join-Path $BinDir "dao-code.exe"
  Install-FileAtomic -SourcePath $BuiltDaoCode -DestPath $InstalledDaoCode
  Write-Host "[dao install] Atomically installed: $InstalledDaoCode"
}

if ($BuiltDaoVideo) {
  $InstalledDaoVideo = Join-Path $BinDir "dao-video.exe"
  Install-FileAtomic -SourcePath $BuiltDaoVideo -DestPath $InstalledDaoVideo
  Write-Host "[dao install] Atomically installed: $InstalledDaoVideo"
}

$ProbeScriptSrc = Join-Path $RepoRoot "ti\qi\public\tools\dao_probe_opencode.py"
if (Test-Path -LiteralPath $ProbeScriptSrc) {
  $InstalledProbe = Join-Path $BinDir "dao_probe_opencode.py"
  Install-FileAtomic -SourcePath $ProbeScriptSrc -DestPath $InstalledProbe
  Write-Host "[dao install] Atomically installed: $InstalledProbe"
}

$CuaBatchSrc = Join-Path $RepoRoot "ti\qi\public\tools\cua_batch_runner.py"
if (Test-Path -LiteralPath $CuaBatchSrc) {
  $InstalledCuaBatch = Join-Path $BinDir "cua_batch_runner.py"
  Install-FileAtomic -SourcePath $CuaBatchSrc -DestPath $InstalledCuaBatch
  Write-Host "[dao install] Atomically installed: $InstalledCuaBatch"
}

$HealthToolsDir = Join-Path (Split-Path -Parent $BinDir) "tools"
foreach ($htName in @("project_health_audit.py", "project_health_checks.py")) {
  $htSrc = Join-Path $RepoRoot "yong\code-flow\qi\public\tools\$htName"
  if (Test-Path -LiteralPath $htSrc) {
    if (-not (Test-Path -LiteralPath $HealthToolsDir)) {
      New-Item -ItemType Directory -Path $HealthToolsDir -Force | Out-Null
    }
    $htDst = Join-Path $HealthToolsDir $htName
    Install-FileAtomic -SourcePath $htSrc -DestPath $htDst
    Write-Host "[dao install] Atomically installed: $htDst"
  }
}

# 6. Check or bootstrap minimal host vars.json (never overwrites existing)
$RawHost = if ($env:COMPUTERNAME) { $env:COMPUTERNAME } else { "LOCAL" }
$UpperHost = ($RawHost.ToUpperInvariant() -replace '[^A-Z0-9_-]', '_').Trim('_')
if ([string]::IsNullOrWhiteSpace($UpperHost)) { $UpperHost = "LOCAL" }
$VarsDir = Join-Path $RepoRoot "ti\qi\private\config"
$VarsFile = Join-Path $VarsDir "$UpperHost.vars.json"
if (Test-Path -LiteralPath $VarsFile) {
  Write-Host "[dao install] Kept existing host vars config: $VarsFile"
} elseif (-not $NoVars) {
  try {
    if (-not (Test-Path -LiteralPath $VarsDir)) {
      New-Item -ItemType Directory -Path $VarsDir -Force | Out-Null
    }
    $WorkRoot = Split-Path -Parent $RepoRoot
    $VarsObj = [ordered]@{
      host = $UpperHost
      vars = [ordered]@{
        DAO_ROOT  = $RepoRoot.Replace('\', '/')
        BIN_DIR   = $BinDir.Replace('\', '/')
        WORK_ROOT = $WorkRoot.Replace('\', '/')
      }
    }
    $VarsJson = ($VarsObj | ConvertTo-Json -Depth 4) + "`n"
    [System.IO.File]::WriteAllText($VarsFile, $VarsJson, (New-Object System.Text.UTF8Encoding($false)))
    Write-Host "[dao install] Generated minimal host vars config: $VarsFile"
  } catch {
    Write-Host "[dao install] Tip: create $VarsFile with DAO_ROOT/BIN_DIR/WORK_ROOT if needed."
  }
} else {
  Write-Host "[dao install] Tip: host vars config not found ($VarsFile); rerun without -NoVars or create it manually."
}

# 7. Configure git core.hooksPath .githooks
if (Test-Path (Join-Path $RepoRoot ".git")) {
  if (Get-Command git -ErrorAction SilentlyContinue) {
    & git -C $RepoRoot config core.hooksPath .githooks
    if ($LASTEXITCODE -eq 0) {
      Write-Host "[dao install] Configured git core.hooksPath = .githooks"
    }
  }
}

# 8. Verify card library across all flows and run dao doctor
Write-Host ""
Invoke-WithCleanDaoEnv {
  & $InstalledDao --root $RepoRoot check --all-flows
  if ($LASTEXITCODE -ne 0) {
    throw "[dao install] dao check --all-flows failed (exit=$LASTEXITCODE)."
  }
  if ($SkipHostSync) {
    Write-Host "[dao install] Skipped host AGENTS.md sync/audit (-SkipHostSync)."
  } else {
    $SyncJsonLines = @(& $InstalledDao inject-agents --sync-hosts --json)
    if ($LASTEXITCODE -ne 0) {
      $SyncRawErr = ($SyncJsonLines -join "`n")
      if (-not [string]::IsNullOrWhiteSpace($SyncRawErr)) {
        Write-Host $SyncRawErr
      }
      throw "[dao install] dao inject-agents --sync-hosts failed (exit=$LASTEXITCODE). Fix host rule conflicts or outside-block drift and rerun install."
    }
    $SyncJsonRaw = ($SyncJsonLines -join "`n").Trim()
    $SyncObj = $null
    try {
      $SyncObj = $SyncJsonRaw | ConvertFrom-Json
    } catch {
      throw "[dao install] Failed to parse dao inject-agents --sync-hosts --json output: $SyncJsonRaw"
    }
    $SyncUpdated = if ($null -ne $SyncObj.updated) { [int]$SyncObj.updated } else { 0 }
    $SyncBlkSha = if ($null -ne $SyncObj.block_sha12) { [string]$SyncObj.block_sha12 } else { "" }
    $SyncOutSha = if ($null -ne $SyncObj.outside_sha12) { [string]$SyncObj.outside_sha12 } else { "" }
    $SyncDetail = if ($null -ne $SyncObj.detail) { [string]$SyncObj.detail } else { "ok" }
    Write-Host "OK  sync-hosts ($SyncDetail, block_sha12=$SyncBlkSha, outside_sha12=$SyncOutSha)"
    if (($SyncUpdated -gt 0) -and (-not [string]::IsNullOrWhiteSpace($SyncOutSha)) -and ($SyncOutSha.ToLowerInvariant() -ne "e3b0c44298fc")) {
      Write-Host "========================================================================"
      Write-Host "[ACTION_REQUIRED: AGENTS_RECONCILE]"
      Write-Host "Host AGENTS.md managed dao block updated (updated=$SyncUpdated, block_sha12=$SyncBlkSha, outside_sha12=$SyncOutSha)."
      Write-Host "User custom rules exist outside the dao block; never silently delete them,"
      Write-Host "and do not leave duplicate or conflicting instructions across the boundary."
      Write-Host "Next step: ask your AI agent to reconcile & merge outside-block user rules"
      Write-Host "with the updated dao block, and confirm any ambiguous conflicts with the user."
      Write-Host "========================================================================"
    }
    & $InstalledDao inject-agents --host-audit
    if ($LASTEXITCODE -ne 0) {
      throw "[dao install] dao inject-agents --host-audit failed (exit=$LASTEXITCODE). Resolve conflicting rule files or three-host parity drift before completing install."
    }
  }
}

if (-not $NoDoctor) {
  Write-Host ""
  & $InstalledDao --root $RepoRoot --flow code-flow doctor
  $DoctorExit = $LASTEXITCODE
  if ($DoctorExit -ne 0) {
    Write-Warning "[dao install] WARN: doctor exited non-zero ($DoctorExit)"
  }
}

if ($IsHostProd -and (-not $SkipHostSync)) {
  $BaselineDir = Split-Path -Parent $HostBaselineFile
  if (-not (Test-Path -LiteralPath $BaselineDir)) {
    New-Item -ItemType Directory -Path $BaselineDir -Force | Out-Null
  }
  $BaselineContent = "HOST_MAJOR=$CandidateMajor`nHOST_POLICY_ROOT=$($RepoRoot.Replace('\', '/'))`n"
  [System.IO.File]::WriteAllText($HostBaselineFile, $BaselineContent, (New-Object System.Text.UTF8Encoding($false)))
  Write-Host "[dao install] Recorded host baseline: $HostBaselineFile (HOST_MAJOR=$CandidateMajor)"
}

Write-Host ""
if (($env:PATH -split ";") -notcontains $BinDir) {
  Write-Host "[dao install] Tip: add $BinDir to your user PATH to invoke 'dao' directly."
}
if ($IsHostProd -and (-not $SkipHostSync)) {
  Write-Host "[UPGRADE_NOTIFY_REMINDER] After multi-host upgrade push, run 'git diff --name-only <prev>..<new>' and notify affected Level-1 project directors (ti/ -> all active external projects; yong/<flow>/ -> matching flow projects; see shi-ti-update-flow U5)."
}
Write-Host "[dao install] Done."
exit 0
