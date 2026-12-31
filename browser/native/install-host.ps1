# Register the HX-IDM native messaging host for the current user (Windows).
# Usage: .\install-host.ps1 -Exe C:\Apps\HX-IDM\hxidm.exe -ExtensionId <chrome-extension-id>
param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$ExtensionId)
$dir = Join-Path $env:LOCALAPPDATA "HX-IDM\native"
New-Item -ItemType Directory -Force $dir | Out-Null
$escaped = $Exe.Replace('\', '\\')
foreach ($kind in 'chromium', 'firefox') {
    $text = (Get-Content (Join-Path $PSScriptRoot "org.hx.idm.$kind.json.in") -Raw).Replace('@HXIDM_PATH@', $escaped).Replace('@EXTENSION_ID@', $ExtensionId)
    Set-Content -Encoding UTF8 (Join-Path $dir "org.hx.idm.$kind.json") $text
}
foreach ($key in 'HKCU:\Software\Google\Chrome\NativeMessagingHosts\org.hx.idm',
                 'HKCU:\Software\Microsoft\Edge\NativeMessagingHosts\org.hx.idm') {
    New-Item -Force $key | Set-ItemProperty -Name '(default)' -Value (Join-Path $dir 'org.hx.idm.chromium.json')
}
New-Item -Force 'HKCU:\Software\Mozilla\NativeMessagingHosts\org.hx.idm' |
    Set-ItemProperty -Name '(default)' -Value (Join-Path $dir 'org.hx.idm.firefox.json')
Write-Output "registered org.hx.idm -> $Exe"
