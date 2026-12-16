param([switch]$VaultTest,[switch]$ShortcutTest,[switch]$IntegrationTest)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force obj | Out-Null
function FetchFile($url,$file,$sha) {
    if (!(Test-Path $file)) { curl.exe -fSL --retry 3 $url -o $file }
    if ((Get-FileHash $file).Hash -ne $sha){throw "Invalid checksum $file"}
}
FetchFile https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/1.0.2903.40/microsoft.web.webview2.1.0.2903.40.nupkg obj/sdk.zip EF128016DD1E51C59178C827ED5B8AA3322C57AFA8675D930F8109505542AD74
FetchFile https://raw.githubusercontent.com/nlohmann/json/v3.11.3/single_include/nlohmann/json.hpp obj/json.hpp 9BEA4C8066EF4A1C206B2BE5A36302F8926F7FDC6087AF5D20B417D0CF103EA6
tar.exe -xf obj/sdk.zip -C obj build/native
$vs = & "$([Environment]::GetFolderPath('ProgramFilesX86'))\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$vs){throw 'Install Visual Studio Desktop development with C++'}
if ($IntegrationTest) {
    cmd.exe /d /c "call ""$vs\VC\Auxiliary\Build\vcvars64.bat"" && cl /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Iobj /Foobj\test_integration.obj /Feobj\test_integration.exe test_integration.cpp winsqlite3.lib advapi32.lib shell32.lib user32.lib && obj\test_integration.exe signature"
    if ($LASTEXITCODE){throw 'Integration test failed'}
    return
}
if ($ShortcutTest) {
    cmd.exe /d /c "call ""$vs\VC\Auxiliary\Build\vcvars64.bat"" && cl /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Foobj\test_shortcut.obj /Feobj\test_shortcut.exe test_shortcut.cpp ole32.lib user32.lib shell32.lib && obj\test_shortcut.exe"
    if ($LASTEXITCODE){throw 'Shortcut test failed'}
    return
}
if ($VaultTest) {
    cmd.exe /d /c "call ""$vs\VC\Auxiliary\Build\vcvars64.bat"" && cl /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Iobj /Foobj\test_vault.obj /Feobj\test_vault.exe test_vault.cpp winsqlite3.lib && obj\test_vault.exe"
    if ($LASTEXITCODE){throw 'Vault test failed'}
    return
}
cmd.exe /d /c "call ""$vs\VC\Auxiliary\Build\vcvars64.bat"" && rc /nologo /fo obj\ui.res ui.rc && cl /nologo /std:c++20 /utf-8 /EHsc /O2 /MT /DUNICODE /D_UNICODE /Iobj /Iobj\build\native\include /Foobj\ main.cpp obj\ui.res /link /out:Vetra.exe /SUBSYSTEM:WINDOWS obj\build\native\x64\WebView2LoaderStatic.lib user32.lib ole32.lib shlwapi.lib shell32.lib version.lib advapi32.lib winsqlite3.lib dwmapi.lib gdi32.lib oleaut32.lib psapi.lib"
if ($LASTEXITCODE){throw 'Build failed'}

