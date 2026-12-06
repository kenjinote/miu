[CmdletBinding()]
param([string]$Package = (Join-Path $PSScriptRoot '..\out\miu-partial-trust-x64.msix'))

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::OpenRead((Resolve-Path -LiteralPath $Package).Path)
try {
    $manifestEntry = $archive.GetEntry('AppxManifest.xml')
    if (-not $manifestEntry -or -not $archive.GetEntry('miu.exe') -or -not $archive.GetEntry('AppxSignature.p7x')) {
        throw 'The package is missing the manifest, executable, or signature.'
    }
    if (@($archive.Entries | Where-Object { $_.FullName -match '(?i)\.(pfx|p12)$' }).Count) {
        throw 'A private signing key must not be included in the package.'
    }
    $reader = [IO.StreamReader]::new($manifestEntry.Open())
    try { [xml]$manifest = $reader.ReadToEnd() } finally { $reader.Dispose() }
    $ns = [Xml.XmlNamespaceManager]::new($manifest.NameTable)
    $ns.AddNamespace('appx', 'http://schemas.microsoft.com/appx/manifest/foundation/windows10')
    $apps = @($manifest.SelectNodes('/appx:Package/appx:Applications/appx:Application', $ns))
    if ($apps.Count -ne 1) { throw 'Expected exactly one application.' }
    $uap10 = 'http://schemas.microsoft.com/appx/manifest/uap/windows10/10'
    if ($apps[0].GetAttribute('TrustLevel', $uap10) -ne 'appContainer' -or
        $apps[0].GetAttribute('RuntimeBehavior', $uap10) -ne 'packagedClassicApp') {
        throw 'The packaged application must run as a classic app in AppContainer.'
    }
    if ($manifest.SelectNodes('//*[local-name()="Capability" and @Name="runFullTrust"]').Count) {
        throw 'The package requests runFullTrust.'
    }
    Write-Host 'MSIX manifest: AppContainer; runFullTrust absent; signing key absent.'
} finally {
    $archive.Dispose()
}
