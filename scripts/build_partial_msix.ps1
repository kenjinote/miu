[CmdletBinding()]
param(
    [string]$Certificate,
    [string]$CertificatePassword = 'password',
    [string]$Output = 'out\miu-partial-trust-x64.msix'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$manifest = Join-Path $root 'package\PartialTrust.appxmanifest'
$project = Join-Path $root 'miu.vcxproj'
$build = Join-Path $root 'out\partial-build'
$intermediate = Join-Path $root 'out\partial-obj'
$stage = Join-Path $root 'out\partial-msix-stage'
$outputPath = if ([IO.Path]::IsPathRooted($Output)) { $Output } else { Join-Path $root $Output }

# Keep the app version in sync while allowing a separate MSIX revision.
[xml]$sourceManifest = Get-Content (Join-Path $root 'package\Package.appxmanifest') -Raw
[xml]$partialManifest = Get-Content $manifest -Raw
$sourceVersion = [version]$sourceManifest.Package.Identity.Version
$partialVersion = [version]$partialManifest.Package.Identity.Version
if ($partialVersion.Major -ne $sourceVersion.Major -or
    $partialVersion.Minor -ne $sourceVersion.Minor -or
    $partialVersion.Build -ne $sourceVersion.Build) {
    throw 'Update the major, minor and build version in package\PartialTrust.appxmanifest to match package\Package.appxmanifest.'
}

New-Item -ItemType Directory -Force -Path $build, $intermediate, $stage, (Split-Path -Parent $outputPath) | Out-Null
& msbuild $project /m /p:Configuration=Release /p:Platform=x64 "/p:OutDir=$build\" "/p:IntDir=$intermediate\" /verbosity:minimal /nologo
if ($LASTEXITCODE -ne 0) { throw 'MSBuild failed.' }
Copy-Item -LiteralPath (Join-Path $build 'miu.exe') -Destination (Join-Path $stage 'miu.exe') -Force
$obsoleteCommandDll = Join-Path $stage 'MiuExplorerCommand.dll'
if (Test-Path -LiteralPath $obsoleteCommandDll) {
    Remove-Item -LiteralPath $obsoleteCommandDll -Force
}

$arguments = @('package', $stage, '--manifest', $manifest, '--output', $outputPath)
if ($Certificate) {
    $certificatePath = if ([IO.Path]::IsPathRooted($Certificate)) { $Certificate } else { Join-Path $root $Certificate }
    $arguments += @('--cert', $certificatePath, '--cert-password', $CertificatePassword)
} else {
    $arguments += '--no-sign'
}
& winapp @arguments
if ($LASTEXITCODE -ne 0) { throw 'MSIX packaging failed.' }
Write-Host "MSIX: $outputPath"
