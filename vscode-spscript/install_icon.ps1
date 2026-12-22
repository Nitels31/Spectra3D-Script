# Installs the Spectra3D Script extension icon into the VS Code extensions folder.
# Place your icon.ico next to this script (or set -IconPath) and run:
#   .\install_icon.ps1
#   .\install_icon.ps1 -IconPath C:\path\to\icon.ico
# Then run "Developer: Reload Window" in VS Code.

param(
    [string]$IconPath = "$PSScriptRoot\icon.ico",
    [string]$ExtensionDir = "C:\Users\Acer\.vscode\extensions\spectra3d.spscript-0.1.0"
)

if (-not (Test-Path -LiteralPath $IconPath)) {
    Write-Error "Icon not found: $IconPath"
    exit 1
}

if (-not (Test-Path -LiteralPath $ExtensionDir)) {
    Write-Error "Extension folder not found: $ExtensionDir"
    exit 1
}

Copy-Item -LiteralPath $IconPath -Destination (Join-Path $ExtensionDir "icon.ico") -Force
Write-Host "Icon installed to $ExtensionDir/icon.ico"
Write-Host "Reload VS Code window (Developer: Reload Window) to see the icon."
