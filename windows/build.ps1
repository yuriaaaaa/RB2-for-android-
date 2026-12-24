# Builds Raging Blast 2 for Windows x64, on Windows.
#
# Same game code as the Android port (android/rb2 codegen + android/native/overlay SDK
# overlays). The game is not part of this repository: pass your own default.xex.
#
#   powershell -ExecutionPolicy Bypass -File windows\build.ps1 -Xex D:\path\default.xex [-Jobs 6]
#
# Needs on PATH (use an "x64 Native Tools" prompt or vcvars64.bat first): clang 19 or newer,
# cmake 3.25+, ninja, git, bash (Git for Windows), plus the MSVC C++ tools and a Windows SDK.
# Clone with "git -c core.autocrlf=false clone": the scripts and patches need LF line ends.
param(
  [Parameter(Mandatory = $true)][string]$Xex,
  [int]$Jobs = [Environment]::ProcessorCount,
  [string]$Bash = "$env:ProgramFiles\Git\bin\bash.exe"
)
$ErrorActionPreference = 'Stop'
$Here = $PSScriptRoot
$Root = Split-Path $Here -Parent
$Sdk = "$Root\android\rexglue-sdk"
$Build = "$Here\build"
$Game = "$Root\android\rb2"
$Expected = 'd0291e647c33a5837a5d3521198ecb67a4e8d9bee80bbf691254a234e3ee989c'
function Run { & $args[0] @($args | Select-Object -Skip 1); if ($LASTEXITCODE) { throw "$($args[0]) failed ($LASTEXITCODE)" } }
function PatchOnce($repo, $patch) {
  # git writes to stderr when the check fails, which is the normal first-run case.
  $ErrorActionPreference = 'Continue'
  git -C $repo apply --reverse --check $patch 2>$null
  $applied = $LASTEXITCODE -eq 0
  $ErrorActionPreference = 'Stop'
  if (-not $applied) { Run git -C $repo apply $patch }
}

$hash = (Get-FileHash $Xex -Algorithm SHA256).Hash.ToLower()
if ($hash -ne $Expected) { throw "default.xex is $hash, not the build this port is made for ($Expected)" }
New-Item -ItemType Directory -Force "$Game\assets" | Out-Null
Copy-Item $Xex "$Game\assets\default.xex" -Force

Write-Host '==> SDK source, overlays and patches'
Run git -C $Root submodule update --init --depth 1 android/rexglue-sdk
Run git -C $Sdk submodule update --init --depth 1 --recursive
Push-Location $Root
Run $Bash android/scripts/apply_overlays.sh
Pop-Location
PatchOnce "$Sdk\thirdparty\simde" "$Here\simde-msvc-stream-pi.patch"
PatchOnce $Sdk "$Here\vblank-no-burst.patch"

$common = @('-S', $Here, '-B', $Build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
  '-DCMAKE_C_COMPILER=clang', '-DCMAKE_CXX_COMPILER=clang++',
  '-DCMAKE_C_FLAGS=-march=x86-64-v3', '-DCMAKE_CXX_FLAGS=-march=x86-64-v3')

Write-Host '==> Code generator and recompiling default.xex'
Run cmake @common -DRB2_SKIP_GAME=ON
Run cmake --build $Build --target rexglue --parallel $Jobs
if (-not (Test-Path "$Game\generated\default\sources.cmake")) {
  $cli = Get-ChildItem $Build, "$Sdk\out" -Recurse -Filter rexglue.exe -ErrorAction SilentlyContinue | Select-Object -First 1
  if (-not $cli) { throw 'rexglue.exe not found' }
  Push-Location $Game
  Run $cli.FullName codegen rb2_manifest.toml
  Pop-Location
}

Write-Host '==> Game'
Run cmake @common -DRB2_SKIP_GAME=OFF
Run cmake --build $Build --target RagingBlast2 rexgpu-xenos --parallel $Jobs

Write-Host '==> Package'
$Pkg = "$Here\out\RagingBlast2"
New-Item -ItemType Directory -Force "$Pkg\reshade\Shaders", "$Pkg\reshade\Textures", "$Pkg\logs" | Out-Null
foreach ($f in 'RagingBlast2.exe', 'rexruntime.dll', 'rexgpu-xenos.dll') {
  $src = Get-ChildItem $Build, "$Sdk\out" -Recurse -Filter $f -ErrorAction SilentlyContinue | Sort-Object LastWriteTime -Descending | Select-Object -First 1
  if (-not $src) { throw "$f not found in the build" }
  Copy-Item $src.FullName $Pkg -Force
}
Copy-Item "$Here\rb2.toml.in" "$Pkg\rb2.toml.template" -Force
Copy-Item "$Here\README-player.txt" "$Pkg\README.txt" -Force
Set-Content "$Pkg\reshade\ReShadePreset.ini" 'Techniques='
Write-Host "Done: $Pkg. Fill __ROOT__ and __DLC__ in rb2.toml.template and save it as rb2.toml;"
Write-Host 'put the extracted disc in game\ next to the exe, or its path in game_path.txt.'
Write-Host 'It contains code recompiled from your disc: keep it to yourself.'
