# Stellt ein Paket zusammen: Loader, Plugins mit INI, LIESMICH.txt. Prüft jede DLL/ASI gegen XP SP3
# und packt alles als ZIP. Ergebnis: build\package\<Name>\ (Ordnerstruktur wie im Spielordner) und <Name>.zip.
#   -Name     Paketname, z. B. nfsu-dumper
#   -Plugins  Plugin-Namen ohne Endung, aus bin\ (je .asi und, falls vorhanden, .ini)
#   -Loader   Proxy-Name des Loaders, Standard dinput8
#   -Readme   Textdatei, wird zu LIESMICH.txt (Kopf mit Commit, Datum, Ziel-Exe-md5 wird vorangestellt)
#   -ExeMd5   md5 der Ziel-Exe, für den Kopf
# Verlangt einen sauberen Arbeitsbaum und Binärdateien aus genau diesem Commit (erst tools\build-xp.ps1).
# Hochladen nach vault macht dieses Skript nicht.
param(
	[Parameter(Mandatory)][string]$Name,
	[Parameter(Mandatory)][string[]]$Plugins,
	[string]$Loader = "dinput8",
	[Parameter(Mandatory)][string]$Readme,
	[string]$ExeMd5 = "unbekannt",
	[switch]$AllowDirty
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$bin = Join-Path $root "bin"

$commit = (git -C $root rev-parse --short HEAD).Trim()
if (-not $AllowDirty -and (git -C $root status --porcelain)) { throw "Arbeitsbaum nicht sauber, erst committen" }
$header = Join-Path $root "obj\gen\gamefixes_version.h"
if (-not (Test-Path $header) -or (Get-Content -Raw $header) -notmatch "GAMEFIXES_COMMIT `"$commit`"") {
	throw "bin\ ist nicht aus Commit $commit gebaut, erst tools\build-xp.ps1"
}

$out = Join-Path $root "build\package\$Name"
if (Test-Path $out) { Remove-Item -Recurse -Force $out }
New-Item -ItemType Directory -Force (Join-Path $out "scripts") | Out-Null

$files = @()
Copy-Item (Join-Path $bin "$Loader.dll") $out
$files += Join-Path $out "$Loader.dll"
foreach ($p in $Plugins) {
	Copy-Item (Join-Path $bin "$p.asi") (Join-Path $out "scripts")
	$files += Join-Path $out "scripts\$p.asi"
	$ini = Join-Path $bin "$p.ini"
	if (Test-Path $ini) { Copy-Item $ini (Join-Path $out "scripts") }
}

& (Join-Path $PSScriptRoot "check-xp-imports.ps1") -Files $files
if ($LASTEXITCODE) { throw "XP-Prüfung fehlgeschlagen, kein Paket" }

# LIESMICH.txt: UTF-8 mit BOM und CRLF, so zeigt Notepad auf XP die Umlaute richtig.
$text = @(
	"xp-gamefixes Paket $Name"
	"Commit: $commit (https://github.com/maluramichael/xp-gamefixes/commit/$commit)"
	"Gebaut: $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
	"Ziel-Exe md5: $ExeMd5"
	"Inhalt: $Loader.dll (Loader), " + (($Plugins | ForEach-Object { "scripts\$_.asi" }) -join ", ")
	""
) -join "`r`n"
$text += ((Get-Content -Raw -Encoding utf8 $Readme) -replace "`r?`n", "`r`n")
[IO.File]::WriteAllText((Join-Path $out "LIESMICH.txt"), $text, (New-Object Text.UTF8Encoding $true))

$zip = Join-Path $root "build\package\$Name.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Compress-Archive -Path (Join-Path $out "*") -DestinationPath $zip
"Paket: $out"
"ZIP:   $zip"
Get-ChildItem -Recurse -File $out | ForEach-Object { "  {0}  {1}" -f $_.FullName.Substring($out.Length + 1), (Get-FileHash -Algorithm MD5 $_.FullName).Hash.ToLower() }
