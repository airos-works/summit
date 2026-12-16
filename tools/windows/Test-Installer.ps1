# Verify the release filename, digest and Windows signing policy before running Setup.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$BuildDirectory,
    [Parameter(Mandatory)] [ValidatePattern('^0\.1\.[0-9]+\.[0-9]+$')] [string]$Version,
    [string]$SignTool
)
$ErrorActionPreference = 'Stop'
$name = "Summit-$Version-x64-Setup.exe"
$setup = Join-Path $BuildDirectory $name
$hash = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash.ToLowerInvariant()
if ((Get-Content -LiteralPath (Join-Path $BuildDirectory SHA256SUMS) -Raw).TrimEnd() -cne "$hash  $name") {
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

[pscustomobject]@{ Hash = $hash; Publisher = $publisher }
