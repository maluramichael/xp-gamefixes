# usagi (XP-Testrechner, 192.168.2.20) von beast aus steuern: Hülle um xpctl.
#   pwsh -File tools\usagi.ps1 <xpctl-Befehl> [Argumente]       z. B. ps, ui, shot --out x.png, cat <datei>
#   pwsh -File tools\usagi.ps1 start "<Verknüpfung.lnk>"         Spiel über seinen Desktop-Starter starten
# xpctl liegt im homelab-Repo, der Schlüssel unter ~/.config/xpctl/key. Alle Befehle: tools\usagi.ps1 --help
# Auf dem Mac stattdessen: XPCTL_HOST=192.168.2.20 ~/development/projects/xpctl/client/xpctl.py ...
# Kein param()-Block: mit [Parameter] wird das Skript "advanced" und PowerShell liest --out als -OutVariable
$Rest = [string[]]$args
$ErrorActionPreference = "Stop"
$env:XPCTL_HOST = "192.168.2.20"
$env:PYTHONIOENCODING = "utf-8"
$client = "D:\development\projects\homelab\xpctl\client\xpctl.py"
if (-not (Test-Path $client)) { throw "xpctl fehlt: $client" }

function Invoke-Xpctl([string[]]$Arguments) {
	& uv run --no-project python $client @Arguments
}

if ($Rest -and $Rest[0] -eq "start") {
	# Ziel, Argumente und Ordner aus der Verknüpfung lesen und genau so starten (Starter mountet das Image)
	$lnk = $Rest[1]
	$info = Invoke-Xpctl @("lnk", "show", $lnk) | Out-String
	$target = [regex]::Match($info, "Ziel:\s+(.+)").Groups[1].Value.Trim()
	$arguments = [regex]::Match($info, "Args:\s+(.+)").Groups[1].Value.Trim()
	$folder = [regex]::Match($info, "Ordner:\s+(.+)").Groups[1].Value.Trim()
	if (-not $target) { throw "Verknüpfung nicht lesbar: $lnk`n$info" }
	Invoke-Xpctl @("run", "--detach", "--cwd", $folder, "`"$target`" $arguments")
	exit $LASTEXITCODE
}
Invoke-Xpctl $Rest
exit $LASTEXITCODE
