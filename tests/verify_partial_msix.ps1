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
    $uap18 = 'http://schemas.microsoft.com/appx/manifest/uap/windows10/18'
    if ($apps[0].GetAttribute('TrustLevel', $uap18) -ne 'appContainer' -or
        $apps[0].GetAttribute('RuntimeBehavior', $uap18) -ne 'appSilo' -or
        $apps[0].GetAttribute('EntryPoint', $uap18) -ne 'Isolated.App' -or
        $apps[0].GetAttribute('EntryPoint') -ne 'Windows.FullTrustApplication') {
        throw 'The packaged application must run in an isolated app silo.'
    }
    $minVersion = [version]$manifest.Package.Dependencies.TargetDeviceFamily.MinVersion
    if ($minVersion -lt [version]'10.0.26100.0') {
        throw 'Win32 app isolation requires Windows 11 build 26100 or later.'
    }
    if ($manifest.SelectNodes('//*[local-name()="Capability" and @Name="runFullTrust"]').Count -ne 1) {
        throw 'The fallback full-trust entry point requires runFullTrust.'
    }
    if ($manifest.SelectNodes('//*[local-name()="Capability" and @Name="broadFileSystemAccess"]').Count) {
        throw 'The package requests broad file system access.'
    }
    Write-Host 'MSIX manifest: appSilo; required fallback capability present; signing key absent.'
} finally {
    $archive.Dispose()
}
