# Baut alle Projekte für Windows XP SP3 (Release|Win32, MSBuild-Toolset v141_xp, Windows SDK 7.1A),
# führt die Tests aus (bin\*_tests.exe) und prüft danach jede Ausgabe mit check-xp-imports.ps1.
# Exitcode 0 nur, wenn alles grün ist.
#   -NoTest     Tests überspringen
#   -NoCheck    Importprüfung überspringen (nur zum Ausprobieren, nie vor dem Kopieren auf usagi)
#   -XpDlls     Ordner mit den XP-SP3-DLLs, Standard .local\xpdlls (siehe check-xp-imports.ps1)
# Braucht VS 2022 mit "MSVC v141 x86/x64 (14.16)" und "C++ Windows XP Support for VS 2017 (v141)".
param([switch]$NoTest, [switch]$NoCheck, [string]$XpDlls)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1
if (-not $msbuild) { throw "MSBuild nicht gefunden (vswhere)" }

# Commit für Log und LIESMICH: obj\gen\gamefixes_version.h (nur neu schreiben, wenn er sich ändert).
$commit = (git -C $root rev-parse --short HEAD).Trim()
if (git -C $root status --porcelain --untracked-files=no) { $commit += "-dirty" }
$gen = Join-Path $root "obj\gen"
New-Item -ItemType Directory -Force $gen | Out-Null
$header = "#pragma once`r`n#define GAMEFIXES_COMMIT `"$commit`"`r`n"
$headerPath = Join-Path $gen "gamefixes_version.h"
if (-not (Test-Path $headerPath) -or (Get-Content -Raw $headerPath) -ne $header) {
	[IO.File]::WriteAllText($headerPath, $header)
}
"Commit $commit"

$dirs = "core", "loader", "games", "tools" | ForEach-Object { Join-Path $root $_ } | Where-Object { Test-Path $_ }
$projects = Get-ChildItem -Path $dirs -Recurse -Filter *.vcxproj | Sort-Object FullName
if (-not $projects) { throw "Keine Projekte gefunden" }
foreach ($p in $projects) {
	"== $($p.FullName.Substring($root.Length + 1))"
	& $msbuild $p.FullName /nologo /v:minimal /m /p:Configuration=Release /p:Platform=Win32
	if ($LASTEXITCODE) { "Build fehlgeschlagen: $($p.Name)"; exit $LASTEXITCODE }
}

if (-not $NoTest) {
	$tests = Get-ChildItem (Join-Path $root "bin") -Filter *_tests.exe
	foreach ($t in $tests) {
		"== Test $($t.Name)"
		& $t.FullName
		if ($LASTEXITCODE) { "Test fehlgeschlagen: $($t.Name)"; exit 1 }
	}
}

if (-not $NoCheck) {
	"== XP-Importprüfung"
	$checkArgs = @{}
	if ($XpDlls) { $checkArgs.XpDlls = $XpDlls }
	& (Join-Path $PSScriptRoot "check-xp-imports.ps1") @checkArgs
	if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
"Alles grün."
exit 0
