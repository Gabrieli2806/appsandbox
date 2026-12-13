# Puts the G2806.Common packages where nuget.config looks for them (..\packages,
# beside the checkout), from the assets of this repository's "deps-g2806"
# release. On the owner's PC that folder is the shared local feed; on a CI
# runner it does not exist, so restore failed with NU1301.
#
# Writes found=true|false to $GITHUB_OUTPUT: without the assets the app cannot
# be built, and the workflows skip that step instead of failing.
param([string]$Tag = 'deps-g2806')
$ErrorActionPreference = 'Continue'

$feed = Join-Path (Split-Path $PWD -Parent) 'packages'
New-Item -ItemType Directory -Force $feed | Out-Null

$found = $false
try {
    gh release download $Tag --pattern 'G2806.*.nupkg' --dir $feed --clobber 2>&1 | Write-Host
    $found = $LASTEXITCODE -eq 0 -and @(Get-ChildItem $feed -Filter 'G2806.Common.*.nupkg').Count -gt 0
} catch {
    Write-Host $_
}
if ($found) {
    Get-ChildItem $feed | ForEach-Object { Write-Host "  $($_.Name)" }
} else {
    Write-Host "::warning::No G2806.Common package in the '$Tag' release of this repository; the app is not built. Upload G2806.Common.<version>.nupkg there (the version in app\AppSandbox\AppSandbox.csproj)."
}
"found=$($found.ToString().ToLowerInvariant())" >> $env:GITHUB_OUTPUT
# A missing package is a warning, not a failed step (Actions ends a pwsh step with gh's exit code).
exit 0
