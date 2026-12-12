# Builds the Linux x86_64 export templates in WSL (see build_linux.sh) and copies them to bin/.
#
# Usage: powershell -File hero_tools\build_linux.ps1 [-Targets template_release,template_debug] [-Jobs N]
#            [-KeyFrom <project>\.godot\export_credentials.cfg] [-Install]
#
# -KeyFrom works as in build_pgo.ps1: the key only goes through the environment of this process to WSL.
# -Install also copies the templates to the 4.8 engine folder.

param(
	[string[]]$Targets = @("template_release", "template_debug"),
	[int]$Jobs = 8,
	[string]$Distro = "Ubuntu-22.04",
	[string]$KeyFrom = "",
	[switch]$Install
)

$repo = Split-Path $PSScriptRoot -Parent
$Targets = $Targets | ForEach-Object { $_ -split "," } | Where-Object { $_ }
$env:WSL_UTF8 = "1"
if ($KeyFrom) {
	$keys = @(Select-String -Path $KeyFrom -Pattern '^script_encryption_key="([0-9a-fA-F]{64})"' |
		ForEach-Object { $_.Matches[0].Groups[1].Value.ToLower() } | Select-Object -Unique)
	if ($keys.Count -ne 1) { throw "expected one valid encryption key shared by the presets, found $($keys.Count)" }
	$env:SCRIPT_AES256_ENCRYPTION_KEY = $keys[0]
	$env:WSLENV = "SCRIPT_AES256_ENCRYPTION_KEY/u"
	"building with the encryption key of the export presets"
}

function ConvertTo-WslPath($path) { "/mnt/" + $path.Substring(0, 1).ToLower() + $path.Substring(2).Replace("\", "/") }
$accesskit = Join-Path $env:LOCALAPPDATA "GodotDeps48\Godot\build_deps\accesskit"
& wsl.exe -d $Distro -u root -- bash (ConvertTo-WslPath "$PSScriptRoot\build_linux.sh") `
	(ConvertTo-WslPath $repo) (ConvertTo-WslPath $accesskit) $Jobs @Targets
if ($LASTEXITCODE -ne 0) { "linux build failed ($LASTEXITCODE)"; exit 1 }

if ($Install) {
	$dst = "C:\Software\Godot\Godot\Godot 4.8.0 - Hero Shooter\templates"
	foreach ($target in $Targets) {
		Copy-Item "$repo\bin\godot.linuxbsd.$target.x86_64.llvm" "$dst\$($target -replace '^template_', 'linux_').x86_64" -Force
	}
	"installed into $dst"
}
