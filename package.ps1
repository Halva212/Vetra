$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot
$tor = 'obj/tor-expert.tar.gz'
if (!(Test-Path $tor)) {
    curl.exe -fLS --retry 3 'https://dist.torproject.org/torbrowser/16.0.4/tor-expert-bundle-windows-x86_64-16.0.4.tar.gz' -o $tor
}
if ((Get-FileHash $tor).Hash -ne 'A604C095282582FB7A466A47C945715F0EA148CBE8BBFE71A070970C702DBBD9') {
    throw 'Tor bundle checksum mismatch'
}
$folder = 'obj/dist/Vetra'
New-Item -ItemType Directory -Force $folder | Out-Null
tar.exe -xf $tor -C $folder tor/tor.exe docs
if ($LASTEXITCODE) {throw 'Failed to extract Tor'}
Copy-Item Vetra.exe,README.md,preview.png,*-LICENSE.txt $folder -Force
Compress-Archive -Path $folder -DestinationPath Vetra-Windows-x64.zip -Force
