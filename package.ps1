$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$tor = 'obj/tor-expert.tar.gz'
if (!(Test-Path $tor)) {
    curl.exe -fLS --retry 3 'https://dist.torproject.org/torbrowser/16.0.4/tor-expert-bundle-windows-x86_64-16.0.4.tar.gz' -o $tor
}
if ((Get-FileHash $tor).Hash -ne 'A604C095282582FB7A466A47C945715F0EA148CBE8BBFE71A070970C702DBBD9') {
    throw 'Tor bundle checksum mismatch'
}
New-Item -ItemType Directory -Force obj/dist | Out-Null
tar.exe -xf $tor -C obj/dist tor/tor.exe docs
if ($LASTEXITCODE) {throw 'Failed to extract Tor'}
Copy-Item Vetra.exe,README.md,preview.png,*-LICENSE.txt obj/dist -Force
Compress-Archive -Path obj/dist/* -DestinationPath Vetra-Windows-x64.zip -Force
