# Verify the release filename, digest and Windows signing policy before running Setup.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$BuildDirectory,
    [Parameter(Mandatory)] [ValidatePattern('^0\.1\.[0-9]+\.[0-9]+$')] [string]$Version,
    [switch]$Published,
    [string]$SignTool
)
$ErrorActionPreference = 'Stop'
$name = "Summit-$Version-x64-Setup.exe"
$setup = Join-Path $BuildDirectory $name
$manifest = Join-Path $BuildDirectory SHA256SUMS
# CI tests Setup before the release manifest is signed. For a public
# download, require the signature and the Windows release's trusted comment.
if ($Published) {
    $header = Get-Content -LiteralPath "$PSScriptRoot\..\..\src\core\ReleaseSignature.h" -Raw
    $verified = $false
    foreach ($match in [regex]::Matches($header, '"(RW[A-Za-z0-9+/]{54})"')) {
        $comment = & minisign -V -Q -m $manifest -P $match.Groups[1].Value
        if ($LASTEXITCODE -eq 0) {
            $verified = $true
            break
        }
    }
    if (!$verified) { throw 'Invalid minisign signature on SHA256SUMS.' }
    if ($comment -isnot [string] -or $comment -cnotmatch ('^summit release latest-windows [0-9a-f]{10} ' + [regex]::Escape($Version) + '$')) {
        throw 'Unexpected Windows release or version in the signed comment.'
    }
}
$hash = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
if ((Get-Content -LiteralPath $manifest -Raw) -cne "$hash  $name`n") {
    throw 'Unexpected setup checksum or version.'
}

$policy = Get-Content -LiteralPath "$PSScriptRoot\..\..\windows\Authenticode.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$signature = Get-AuthenticodeSignature -LiteralPath $setup
$publisher = ''
if ($policy.mode -ceq 'unsigned') {
    if ($signature.Status -ne 'NotSigned') { throw 'Expected the unsigned preview installer.' }
} elseif ($policy.mode -ceq 'required') {
    if ($signature.Status -ne 'Valid' -or $signature.SignatureType -ne 'Authenticode') {
        throw "Invalid Authenticode signature ($($signature.Status))."
    }
    if (!$signature.TimeStamperCertificate) { throw 'Missing Authenticode timestamp.' }
    $cert = $signature.SignerCertificate
    $publisher = $cert.GetNameInfo('SimpleName', $false)
    if (!$publisher -or $publisher -cne $policy.publisher) { throw 'Unexpected Windows publisher.' }
    $algorithm = [Security.Cryptography.SHA256]::Create()
    try {
        $pin = [BitConverter]::ToString($algorithm.ComputeHash($cert.RawData)).Replace('-', '').ToLowerInvariant()
    } finally {
        $algorithm.Dispose()
    }
    if ($pin -cne $policy.certificateSha256) { throw 'Unexpected Windows signing certificate.' }

    if (!$SignTool) {
        $kits = Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'
        $SignTool = Get-ChildItem "$kits\10.*\x64\signtool.exe" -File |
            Sort-Object { [version]$_.Directory.Parent.Name } -Descending |
            Select-Object -First 1 -ExpandProperty FullName
    }
    if (!$SignTool) { throw 'Install SignTool from the Windows SDK.' }
    # Verify every embedded signature under the Authenticode policy.
    # /tw reports a missing timestamp as a warning. Reject warnings too.
    & $SignTool verify /pa /all /tw $setup | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "SignTool verification failed ($LASTEXITCODE)." }
} else {
    throw 'Unknown Windows signing policy.'
}

[pscustomobject]@{
    Hash = $hash
    Publisher = $publisher
    Authenticode = $signature.Status
    Timestamped = [bool]$signature.TimeStamperCertificate
}
