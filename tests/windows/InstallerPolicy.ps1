# Exercise signed release policy even when the installer is an unsigned
# preview. Simulate Windows results in this script's scope only. The next
# CI step verifies the actual installer in a separate PowerShell process.
$ErrorActionPreference = 'Stop'
$dir = Join-Path ([IO.Path]::GetTempPath()) ("SummitSetup-" + [guid]::NewGuid())
$name = 'Summit-0.1.1.1-x64-Setup.exe'
$setup = Join-Path $dir $name
$manifest = Join-Path $dir SHA256SUMS
$policy = Join-Path $dir windows/Authenticode.json
$verifier = Join-Path $dir tools/windows/Test-Installer.ps1
$issuer = 'Example & Co.'
$cert = [pscustomobject]@{ RawData = [byte[]](1, 2, 3) }
$cert | Add-Member ScriptMethod GetNameInfo { return 'Example & Co.' }
$signature = [pscustomobject]@{
    Status = 'Valid'
    SignatureType = 'Authenticode'
    SignerCertificate = $cert
    TimeStamperCertificate = $cert
}
$toolResult = 0
$published = $false

function Get-AuthenticodeSignature([string]$LiteralPath) {
    if ($LiteralPath -ne $setup) { throw 'Checked a different file.' }
    return $signature
}

function minisign {
    if (($args[0..2] -join ' ') -cne '-V -Q -m' -or $args[3] -ne $manifest -or
        $args[4] -cne '-P' -or $args[5] -cne $publicKey) { throw 'Wrong manifest or key.' }
    Set-Variable -Name LASTEXITCODE -Scope 1 -Value $minisignResult
    return $trustedComment
}

function Invoke-TestSignTool {
    if ($args.Count -ne 5 -or ($args[0..3] -join ' ') -ne 'verify /pa /all /tw' -or $args[4] -ne $setup) {
        throw 'Unexpected verification arguments.'
    }
    Set-Variable -Name LASTEXITCODE -Scope 1 -Value $toolResult
}

function Write-Policy([string]$Mode = 'required', [string]$Publisher = $issuer, [string]$Pin = $fingerprint) {
    @{ mode = $Mode; publisher = $Publisher; certificateSha256 = $Pin } |
        ConvertTo-Json | Set-Content -LiteralPath $policy -Encoding UTF8
}

function Invoke-Verification {
    & $verifier -BuildDirectory $dir -Version '0.1.1.1' -SignTool Invoke-TestSignTool -Published:$published
}

function Assert-Rejected([string]$Reason) {
    try {
        $null = Invoke-Verification
    } catch {
        if ($_.Exception.Message -notmatch $Reason) { throw }
        return
    }
    throw "Installer should have been rejected ($Reason)."
}

New-Item -ItemType Directory -Path $dir | Out-Null
try {
    New-Item -ItemType Directory -Path (Split-Path $policy), (Split-Path $verifier) | Out-Null
    Copy-Item "$PSScriptRoot/../../tools/windows/Test-Installer.ps1" $verifier
    Set-Content -LiteralPath $setup -Value 'test fixture'
    $digest = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
    "$digest  $name`n" | Set-Content -LiteralPath $manifest -Encoding ASCII -NoNewline
    # SHA-256 of the simulated certificate's three bytes.
    $fingerprint = '039058c6f2c0cb492c533b0a4d14ef77cc0f78abccced5287d84a1a2011cfb81'
    Write-Policy
    $result = Invoke-Verification
    if ($result.Publisher -cne $issuer -or $result.Hash -cne $digest) { throw 'Wrong identity or digest.' }

    $header = Join-Path $dir src/core/ReleaseSignature.h
    New-Item -ItemType Directory -Path (Split-Path $header) | Out-Null
    $publicKey = 'RW' + 'a' * 54
    ('"' + $publicKey + '"') | Set-Content -LiteralPath $header
    $published = $true
    $trustedComment = 'summit release latest-windows 1234567890 0.1.1.1'
    $minisignResult = 1
    Assert-Rejected 'Invalid minisign'
    $minisignResult = 0
    $result = Invoke-Verification
    if (!$result.Timestamped -or $result.Authenticode -ne 'Valid') { throw 'Missing signature details.' }
    $trustedComment = 'summit release latest-windows 1234567890 0.1.1.2'
    Assert-Rejected 'signed comment'
    $trustedComment = 'summit release latest-linux 1234567890 0.1.1.1'
    Assert-Rejected 'signed comment'
    $published = $false
    Write-Policy -Publisher 'Other'
    Assert-Rejected 'publisher'
    Write-Policy -Pin ('e' * 64)
    Assert-Rejected 'certificate'
    Write-Policy
    $signature.SignatureType = 'Catalog'
    Assert-Rejected 'Invalid Authenticode'
    $signature.SignatureType = 'Authenticode'
    $signature.TimeStamperCertificate = $null
    Assert-Rejected 'timestamp'
    $signature.TimeStamperCertificate = $cert
    $signature.Status = 'UnknownError'
    Assert-Rejected 'Invalid Authenticode'
    $signature.Status = 'Valid'
    $toolResult = 2
    Assert-Rejected 'SignTool verification failed'
    $toolResult = 0
    Write-Policy -Mode 'unknown'
    Assert-Rejected 'Unknown Windows'
    Write-Policy -Mode 'unsigned'
    Assert-Rejected 'unsigned preview'
    $signature.Status = 'NotSigned'
    $result = Invoke-Verification
    if ($result.Publisher -cne '' -or $result.Hash -cne $digest) { throw 'Wrong unsigned result.' }
    Add-Content -LiteralPath $setup -Value 'changed'
    Assert-Rejected 'checksum'
    'Installer identity and digest checks passed.'
} finally {
    Remove-Item -LiteralPath $dir -Recurse -Force
}
