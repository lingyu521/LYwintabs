# Compile and verify the selected source tree before calling package_windows.py.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]*$')][string]$BuildTag,
    [string]$Source = (Split-Path -Parent $PSScriptRoot),
    [string]$Iscc,
    [string]$MSBuild,
    [string]$DiagnosticsConfig
)
$ErrorActionPreference = 'Stop'
$Source = (Resolve-Path -LiteralPath $Source).Path
if (!$Iscc) { $Iscc = (Get-Command 'ISCC.exe').Source }
if (!$MSBuild) {
    $vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'The Visual Studio x64 toolchain was not found.' }
    $MSBuild = Join-Path $vs 'MSBuild\Current\Bin\amd64\MSBuild.exe'
}
$release = Join-Path $Source 'out\explorer\x64\Release'
$installer = Join-Path $PSScriptRoot 'package_windows.py'
$version = & python -X utf8 -B (Join-Path $Source 'scripts\windows_version.py')
if ($LASTEXITCODE -ne 0) { throw 'Windows version mismatch.' }
$revision = ''
if (Test-Path -LiteralPath (Join-Path $Source '.git')) {
    $pending = & git --no-optional-locks -C $Source status --porcelain --untracked-files=all
    if ($LASTEXITCODE -eq 0 -and !$pending) { $revision = & git -C $Source rev-parse HEAD }
}

& python -X utf8 -B (Join-Path $Source 'scripts\test_explorer.py')
if ($LASTEXITCODE -ne 0) { throw 'Native fixture checks failed.' }

foreach ($component in 'Explorer', 'Launcher') {
    & $MSBuild "$Source\explorer\LYwintabs.$component.vcxproj" /t:Rebuild /m /nologo /v:minimal /p:Configuration=Release /p:Platform=x64
    if ($LASTEXITCODE -ne 0) { throw "Build failed for $component." }
}
# Publish in a new directory to avoid including files from another build.
$payload = Join-Path $Source "out\obj\publish-$BuildTag"
if (Test-Path -LiteralPath $payload) { throw "Build tag already used. Choose a new build tag." }
$includeRevision = if ($revision) { 'true' } else { 'false' }
& dotnet publish "$Source\transfer\LYwintabs.Transfer.csproj" -c Release -r win-x64 --self-contained -o $payload "-p:IncludeSourceRevisionInInformationalVersion=$includeRevision"
if ($LASTEXITCODE -ne 0) { throw 'Transfer publish failed.' }
$runtime = Get-Content -LiteralPath "$payload\LYwintabs.Transfer.runtimeconfig.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$assets = Get-Content -LiteralPath "$Source\transfer\obj\project.assets.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$frameworks = $runtime.runtimeOptions.includedFrameworks
foreach ($name in 'Microsoft.NETCore.App','Microsoft.WindowsDesktop.App','Microsoft.AspNetCore.App') {
    if ($name -notin $frameworks.name) { throw "Missing runtime pack $name." }
}
foreach ($framework in $frameworks) {
    $id = $framework.name.ToLowerInvariant()
    $package = "$id.runtime.win-x64\$($framework.version)"
    $base = $assets.packageFolders.PSObject.Properties.Name | ForEach-Object { Join-Path $_ $package } |
        Where-Object { Test-Path -LiteralPath $_ -PathType Container } | Select-Object -First 1
    if (!$base) { throw "Missing runtime pack $package." }
    $notices = Get-ChildItem -LiteralPath $base -File | Where-Object { $_.Name -in 'LICENSE', 'LICENSE.txt', 'THIRD-PARTY-NOTICES.txt' }
    if (!($notices | Where-Object { $_.Name -like 'LICENSE*' })) { throw "Missing license for $package." }
    $dir = New-Item -Path "$payload\Licenses\$($id.Substring('microsoft.'.Length))" -ItemType Directory -Force
    foreach ($notice in $notices) { Copy-Item -LiteralPath $notice.FullName -Destination $dir.FullName }
}
$plugin = "$release\LYwintabs.Explorer.dll"
$launcher = "$release\LYwintabs.Launcher.exe"
foreach ($binary in $plugin, $launcher, "$payload\LYwintabs.Transfer.dll") {
    $info = (Get-Item -LiteralPath $binary).VersionInfo
    if ($info.ProductVersion.Split('+')[0] -ne $version) { throw "Unexpected version on $binary." }
    $fileName = Split-Path -Leaf $binary
    if ($binary -eq "$payload\LYwintabs.Transfer.dll" -and $revision -and $info.ProductVersion -ne "$version+$revision") {
        throw 'Transfer source revision does not match this checkout.'
    }
    Write-Output "$fileName $($info.ProductVersion) $((Get-FileHash -LiteralPath $binary -Algorithm SHA256).Hash)"
}
$options = @('--build-tag', $BuildTag, '--source', $Source, '--iscc', $Iscc, '--plugin', $plugin,
             '--launcher', $launcher, '--transfer', $payload)
if ($DiagnosticsConfig) { $options += @('--diagnostics-config', $DiagnosticsConfig) }
& python -X utf8 -B $installer @options
if ($LASTEXITCODE -ne 0) { throw 'Failed to produce the installer.' }
