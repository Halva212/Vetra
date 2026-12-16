param([int]$Build=3, [string]$Tag='v0.2.0', [string]$Output='channel.json')
$ErrorActionPreference='Stop'
Set-Location $PSScriptRoot
$key=[System.Security.Cryptography.CngKey]::Open('Vetra.Release.Signing.v1')
try {
    $public=[Convert]::ToBase64String($key.Export([System.Security.Cryptography.CngKeyBlobFormat]::GenericPublicBlob))
    if (!(Get-Content update_key.hpp -Raw).Contains($public)) { throw 'Signing key mismatch' }
    $rsa=[System.Security.Cryptography.RSACng]::new($key)
    $payload=[ordered]@{
        build=$Build
        tag=$Tag
        sha256=(Get-FileHash Vetra-Windows-x64.zip -Algorithm SHA256).Hash.ToLowerInvariant()
    } | ConvertTo-Json -Compress
    $bytes=[Text.Encoding]::UTF8.GetBytes($payload)
    $sig=$rsa.SignData($bytes,[System.Security.Cryptography.HashAlgorithmName]::SHA256,[System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
    [ordered]@{payload=[Convert]::ToBase64String($bytes);signature=[Convert]::ToBase64String($sig)} |
        ConvertTo-Json | Set-Content $Output -Encoding ascii
} finally {
    if ($rsa){$rsa.Dispose()}
    $key.Dispose()
}
