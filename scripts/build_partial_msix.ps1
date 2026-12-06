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

# Keep the independent package in sync with the app's Store package version.
[xml]$sourceManifest = Get-Content (Join-Path $root 'package\Package.appxmanifest') -Raw
[xml]$partialManifest = Get-Content $manifest -Raw
if ($partialManifest.Package.Identity.Version -ne $sourceManifest.Package.Identity.Version) {
    throw 'Update the version in package\PartialTrust.appxmanifest to match package\Package.appxmanifest.'
}

New-Item -ItemType Directory -Force -Path $build, $intermediate, $stage, (Split-Path -Parent $outputPath) | Out-Null
& msbuild $project /m /p:Configuration=Release /p:Platform=x64 "/p:OutDir=$build\" "/p:IntDir=$intermediate\" /verbosity:minimal /nologo
if ($LASTEXITCODE -ne 0) { throw 'MSBuild failed.' }
Copy-Item -LiteralPath (Join-Path $build 'miu.exe') -Destination (Join-Path $stage 'miu.exe') -Force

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
