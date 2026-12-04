<#
.SYNOPSIS
  Builds the App Sandbox MSIX: the WinUI app (app\AppSandbox) with the native
  build inside it, signed.

.DESCRIPTION
  -Stage is the folder with the native build: appsandbox_host.dll,
  appsandbox_core.dll, iso-patch.exe, resources\ and drivers\ (bin\Release
  after building AppSandbox.sln). The script writes the identity into
  app\AppSandbox\Package.appxmanifest for the build (and puts the file back
  afterwards), builds the project with the .NET SDK, which stamps the version
  (G2806.Common) and makes the package, and signs it.

  Versions: -Version always has four parts. A test build passes
  Major.Minor.Patch.Build and the package gets exactly that. With -Store the
  same input becomes Major.Minor.Build.0: the Store reserves the fourth part
  (it must be 0), and the build counter in the third part keeps every
  submission newer than the last. The Store also needs Major >= 1.

  Signing (the password never goes on signtool's command line; any
  certificate the script puts in Cert:\CurrentUser\My is removed again):
    -Thumbprint      a code-signing certificate already in Cert:\CurrentUser\My
                     (for example on a hardware token).
    -PfxPath         a .pfx file (with -PfxPassword); imported for the signing
                     and removed afterwards.
    neither          test builds: a self-signed test certificate (subject =
                     -Publisher); its .cer and Install-AppSandbox.ps1 are
                     written next to the package. -Store: left unsigned,
                     Partner Center signs Store packages itself.

  -Store also refuses the test identity defaults and a stage with test-signed
  drivers (drivers\*.cer): a Store package must come from the release stage
  with attestation-signed drivers, and use the identity, display name and
  publisher display name reserved in Partner Center.

.EXAMPLE
  .\packaging\msix\make-msix.ps1 -Stage bin\Release -Version 0.2.0.21 -OutDir out

.EXAMPLE
  .\packaging\msix\make-msix.ps1 -Store -Stage C:\stage -Version 1.0.0.215 -OutDir out `
      -Name 'Contoso.MyApp' -Publisher 'CN=1A2B3C4D-...' `
      -DisplayName 'My App' -PublisherDisplayName 'Contoso'
#>
param(
    [Parameter(Mandatory)] [string] $Stage,
    [Parameter(Mandatory)] [string] $Version,
    [Parameter(Mandatory)] [string] $OutDir,
    [string] $Name = 'AppSandbox.Test',
    [string] $Publisher = 'CN=App Sandbox Test',
    [string] $DisplayName = 'App Sandbox',
    [string] $PublisherDisplayName = 'App Sandbox',
    # The app project is x64 only for now; the native projects also build for ARM64.
    [ValidateSet('x64')] [string] $Arch = 'x64',
    [switch] $Store,
    [string] $Thumbprint,
    [string] $PfxPath,
    [string] $PfxPassword,
    [string] $TimestampUrl
)
$ErrorActionPreference = 'Stop'
$Arch = $Arch.ToLowerInvariant()       # the manifest schema only takes x64 / arm64
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$repo = Resolve-Path (Join-Path $here '..\..')

# ---- Version ----
if ($Version -notmatch '^\d+\.\d+\.\d+\.\d+$') { throw "Version must have four parts (a.b.c.d)" }
$parts = @($Version.Split('.') | ForEach-Object { [long]$_ })
if (@($parts | Where-Object { $_ -gt 65535 }).Count) { throw "Each part of the version must be 0..65535 ($Version)" }
if ($Store) {
    if ($parts[0] -lt 1) {
        throw "Store packages need a major version of at least 1 (AsbVersionMajor in Directory.Build.props); got $Version"
    }
    $Version = '{0}.{1}.{2}.0' -f $parts[0], $parts[1], $parts[3]
    Write-Host "Store package version: $Version"

    if ($Name -eq 'AppSandbox.Test' -or $Publisher -eq 'CN=App Sandbox Test') {
        throw "-Store needs -Name and -Publisher from Partner Center (Product identity), not the test defaults"
    }
    foreach ($p in 'DisplayName', 'PublisherDisplayName') {
        if (-not $PSBoundParameters.ContainsKey($p)) {
            throw "-Store needs -$p exactly as reserved in Partner Center"
        }
    }
    $testCer = @(Get-ChildItem -Path (Join-Path $Stage 'drivers') -Filter '*.cer' -File -ErrorAction SilentlyContinue)
    if ($testCer.Count) {
        throw "The stage has test-signed drivers ($($testCer.Name -join ', ')). Build the Store package from the release stage with attestation-signed drivers."
    }
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$OutDir = (Resolve-Path $OutDir).Path

# ---- Tools ----
# signtool from the Windows SDK when it is installed; otherwise the copy the
# build restores from NuGet (Microsoft.Windows.SDK.BuildTools).
function Find-SignTool {
    $roots = @((Join-Path ${env:ProgramFiles(x86)} 'Windows Kits\10\bin'),
               (Join-Path $env:USERPROFILE '.nuget\packages\microsoft.windows.sdk.buildtools'))
    $t = $roots | Where-Object { Test-Path -LiteralPath $_ } |
         ForEach-Object { Get-ChildItem -LiteralPath $_ -Recurse -Filter signtool.exe -ErrorAction SilentlyContinue } |
         Where-Object { $_.FullName -match '\\x64\\' } |
         Sort-Object FullName -Descending | Select-Object -First 1
    if (-not $t) { throw "signtool.exe not found (install the Windows SDK, or build the app once so NuGet restores it)" }
    $t.FullName
}

# Machine type of a PE file: 0x8664 = x64, 0xAA64 = ARM64.
function Get-PeMachine([string] $path) {
    $fs = [IO.File]::OpenRead($path)
    try {
        $br = New-Object IO.BinaryReader($fs)
        $fs.Position = 0x3C
        $fs.Position = $br.ReadInt32() + 4
        $br.ReadUInt16()
    } finally { $fs.Dispose() }
}

$Stage = (Resolve-Path $Stage).Path
$project = Join-Path $repo 'app\AppSandbox\AppSandbox.csproj'

# The shared build functions of the G2806 apps (Find-DotNet, Get-AppPackageInfo), from the restored package.
$dotnetOnPath = (Get-Command dotnet -ErrorAction Stop).Source
& $dotnetOnPath restore $project -v q | Out-Host
if ($LASTEXITCODE -ne 0) { throw "dotnet restore failed ($LASTEXITCODE)" }
$g2806Tools = (& $dotnetOnPath msbuild $project -getProperty:G2806ToolsDir | Out-String).Trim()
Import-Module (Join-Path $g2806Tools 'G2806.Build.psm1') -Force
$manifestPath = Join-Path $repo 'app\AppSandbox\Package.appxmanifest'
$manifestBefore = [IO.File]::ReadAllText($manifestPath)
$packages = Join-Path ([IO.Path]::GetTempPath()) ("asb-msix-" + [Guid]::NewGuid().ToString('N'))
$addedCerts = @()          # certificates this script added to Cert:\CurrentUser\My
try {
    # ---- The native build ----
    foreach ($f in 'appsandbox_host.dll', 'appsandbox_core.dll', 'iso-patch.exe',
                   'resources\appsandbox-agent.exe', 'drivers\AppSandboxVDD.inf') {
        if (-not (Test-Path (Join-Path $Stage $f))) { throw "$f not found in $Stage (build AppSandbox.sln first)" }
    }
    $machine = Get-PeMachine (Join-Path $Stage 'appsandbox_host.dll')
    if ($machine -ne 0x8664) {
        throw ("appsandbox_host.dll in {0} is machine 0x{1:X4}, which does not match -Arch {2}" -f $Stage, $machine, $Arch)
    }

    # ---- Manifest: identity, names and version of this build ----
    [xml] $manifest = $manifestBefore
    $manifest.Package.Identity.Name = $Name
    $manifest.Package.Identity.Publisher = $Publisher
    # The version is stamped by the build (G2806PackageVersion = AsbAppVersion, G2806.Common).
    $manifest.Package.Properties.DisplayName = $DisplayName
    $manifest.Package.Properties.PublisherDisplayName = $PublisherDisplayName
    $manifest.Package.Applications.Application.VisualElements.DisplayName = $DisplayName
    $settings = New-Object System.Xml.XmlWriterSettings
    $settings.Indent = $true
    $settings.Encoding = New-Object System.Text.UTF8Encoding($false)
    $writer = [System.Xml.XmlWriter]::Create($manifestPath, $settings)
    try { $manifest.Save($writer) } finally { $writer.Dispose() }

    # ---- Build: the .NET SDK compiles the app and makes the package ----
    # G2806.Build.psm1 comes with the G2806.Common package (local feed ..\packages): restore first, then ask
    # the project where its tools are. Find-DotNet refuses an SDK older than 11 (the app is net11.0).
    $dotnet = Find-DotNet
    & $dotnet build $project -c Release -p:Platform=x64 -p:RuntimeIdentifier=win-x64 `
        -p:GenerateAppxPackageOnBuild=true -p:AppxPackageSigningEnabled=false -p:AppxBundle=Never `
        "-p:AsbStage=$Stage" "-p:AsbAppVersion=$Version" "-p:AppxPackageDir=$packages\" -v:minimal -nologo | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "dotnet build failed ($LASTEXITCODE)" }
    $built = Get-ChildItem -LiteralPath $packages -Recurse -Filter '*.msix' | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $built) { throw "The build made no .msix under $packages" }
    $builtVersion = (Get-AppPackageInfo -Path $built.FullName).Version
    if ($builtVersion -ne $Version) { throw "The package has version $builtVersion, not $Version (the build did not stamp the manifest)" }

    $msix = Join-Path $OutDir ("AppSandbox-{0}-{1}.msix" -f $Version, $Arch)
    Copy-Item -LiteralPath $built.FullName -Destination $msix -Force
    $signtool = Find-SignTool

    # ---- Sign ----
    $cerOut = $null
    $signWith = $null      # thumbprint passed to signtool /sha1
    if ($Thumbprint) {
        $signWith = $Thumbprint
    } elseif ($PfxPath) {
        # Imported into the user store so signtool can use it by thumbprint
        # instead of taking the password on its command line.
        $before = @(Get-ChildItem Cert:\CurrentUser\My | ForEach-Object Thumbprint)
        $import = @{ FilePath = $PfxPath; CertStoreLocation = 'Cert:\CurrentUser\My' }
        if ($PfxPassword) { $import.Password = ConvertTo-SecureString $PfxPassword -AsPlainText -Force }
        $imported = @(Import-PfxCertificate @import)
        $addedCerts = @($imported | Where-Object { $before -notcontains $_.Thumbprint })
        $leaf = $imported | Where-Object HasPrivateKey | Select-Object -First 1
        if (-not $leaf) { throw "$PfxPath has no certificate with a private key" }
        $signWith = $leaf.Thumbprint
    } elseif (-not $Store) {
        # Test certificate. Its subject must equal the manifest Publisher.
        $testCert = New-SelfSignedCertificate -Type Custom -Subject $Publisher -KeyUsage DigitalSignature `
            -FriendlyName 'App Sandbox MSIX test signing' -CertStoreLocation 'Cert:\CurrentUser\My' `
            -TextExtension @('2.5.29.37={text}1.3.6.1.5.5.7.3.3', '2.5.29.19={text}') `
            -NotAfter (Get-Date).AddYears(2)
        $addedCerts = @($testCert)
        $cerOut = Join-Path $OutDir 'AppSandbox-MSIX-test.cer'
        Export-Certificate -Cert $testCert -FilePath $cerOut | Out-Null
        $signWith = $testCert.Thumbprint
    }
    if ($signWith) {
        $signArgs = @('sign', '/fd', 'SHA256', '/s', 'My', '/sha1', $signWith)
        if ($TimestampUrl) { $signArgs += @('/tr', $TimestampUrl, '/td', 'SHA256') }
        & $signtool @signArgs $msix | Out-Host
        if ($LASTEXITCODE -ne 0) { throw "SignTool failed ($LASTEXITCODE)" }
    } else {
        Write-Host "Store package left unsigned: Partner Center signs it."
    }

    # ---- Installer helper for test builds ----
    if ($cerOut) {
        $install = @'
#Requires -RunAsAdministrator
# Installs the App Sandbox MSIX test build. Run in an elevated PowerShell:
#   powershell -ExecutionPolicy Bypass -File .\Install-AppSandbox.ps1
# The package is installed for the user who runs this script.
$ErrorActionPreference = 'Stop'
$dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$cer = Join-Path $dir 'AppSandbox-MSIX-test.cer'
# This exact package: older builds unzipped into the same folder are ignored.
$msix = Join-Path $dir '__MSIX__'
if (-not (Test-Path $msix)) { throw "__MSIX__ is not next to this script." }
if (-not (Test-Path $cer)) { throw "AppSandbox-MSIX-test.cer is not next to this script." }
$new = (New-Object Security.Cryptography.X509Certificates.X509Certificate2 $cer).Thumbprint
if ((Get-AuthenticodeSignature $msix).SignerCertificate.Thumbprint -ne $new) {
    throw "AppSandbox-MSIX-test.cer does not belong to __MSIX__. Unzip the build into an empty folder."
}
# Updating a running app would end it, and ending it turns its VMs off.
if (Get-Process -Name AppSandbox -ErrorAction SilentlyContinue) {
    throw "App Sandbox is running (check the tray). Shut down your VMs and exit it, then run this script again."
}
# The test certificate must be trusted machine-wide for MSIX to install.
Import-Certificate -FilePath $cer -CertStoreLocation 'Cert:\LocalMachine\TrustedPeople' | Out-Null
try {
    Add-AppxPackage -Path $msix -ForceUpdateFromAnyVersion
} catch {
    if ("$_" -match '0x80073CFB') {
        Write-Host "A different package with this same version is installed. Remove it and run this script again:"
        Write-Host "  Get-AppxPackage __NAME__ | Remove-AppxPackage"
        Write-Host "VMs and settings in %ProgramData%\AppSandbox are kept."
    }
    throw
}
# Each test build has its own certificate: drop the ones from earlier builds.
Get-ChildItem Cert:\LocalMachine\TrustedPeople |
    Where-Object { $_.Subject -eq '__PUBLISHER__' -and $_.Thumbprint -ne $new } |
    Remove-Item -ErrorAction SilentlyContinue
Write-Host "App Sandbox installed. Start it from the Start menu."
'@
        $install = $install.Replace('__MSIX__', (Split-Path -Leaf $msix)).Replace('__PUBLISHER__', $Publisher).Replace('__NAME__', $Name)
        Set-Content -Path (Join-Path $OutDir 'Install-AppSandbox.ps1') -Value $install -Encoding UTF8
    }
    Write-Host "MSIX: $msix"
} finally {
    # Never leave a signing certificate (or its private key) behind.
    foreach ($c in $addedCerts) {
        $certPath = 'Cert:\CurrentUser\My\' + $c.Thumbprint
        if ($c.HasPrivateKey) {
            try { Remove-Item $certPath -DeleteKey -ErrorAction Stop; continue } catch { }
        }
        Remove-Item $certPath -ErrorAction SilentlyContinue
    }
    # The manifest in the repository keeps the test identity and its own version.
    [IO.File]::WriteAllText($manifestPath, $manifestBefore)
    if (Test-Path $packages) { Remove-Item -Recurse -Force $packages -ErrorAction SilentlyContinue }
}
