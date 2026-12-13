[CmdletBinding()]
param(
    [string] $BuildDirectory = '',
    [string] $OutputDirectory = '',
    [string] $InnoCompiler = ''
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
if (!$BuildDirectory) { $BuildDirectory = Join-Path $repo 'app\bin\x64\Release' }
if (!$OutputDirectory) { $OutputDirectory = Join-Path $repo 'dist' }
$BuildDirectory = (Resolve-Path -LiteralPath $BuildDirectory).Path
$OutputDirectory = (New-Item -ItemType Directory -Force -Path $OutputDirectory).FullName

$header = Get-Content -Raw -LiteralPath (Join-Path $repo 'app\Version.h')
if ($header -notmatch 'Version\[\] = L"([0-9]+\.[0-9]+\.[0-9]+)"') { throw 'App version is missing' }
$version = $Matches[1]

if (!$InnoCompiler) {
    $compiler = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    $InnoCompiler = if ($compiler) { $compiler.Source } else { "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe" }
}
if (!(Test-Path -LiteralPath $InnoCompiler -PathType Leaf)) { throw 'Inno Setup 6 is required to package the app.' }

$required = @('MicaDiscordPhoenix.exe', 'Microsoft.UI.Xaml.dll', 'logo-animated.gif', 'launch_phoenix_mica.py', 'phoenix-style.js', 'phoenix-composition.wds')
foreach ($file in $required) {
    if (!(Test-Path -LiteralPath (Join-Path $BuildDirectory $file) -PathType Leaf)) { throw "Build output is missing $file" }
}

$stage = Join-Path $OutputDirectory ('stage-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
Get-ChildItem -LiteralPath $BuildDirectory -Exclude '*.pdb','*.ilk','python' |
    Copy-Item -Destination $stage -Recurse

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$visualStudio = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (!$visualStudio) { throw 'The Visual C++ redistributable files were not found.' }
$redistRoot = Join-Path $visualStudio 'VC\Redist\MSVC'
$redist = Get-ChildItem -LiteralPath $redistRoot -Directory |
    Where-Object Name -Match '^\d+(\.\d+)+$' |
    Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (!$redist) { throw 'The Visual C++ redistributable directory was not found.' }
$crt = Get-ChildItem -LiteralPath (Join-Path $redist.FullName 'x64') -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
if (!$crt) { throw 'The x64 Visual C++ runtime DLLs are missing.' }
Get-ChildItem -LiteralPath $crt.FullName -File -Filter '*.dll' | Copy-Item -Destination $stage

$pythonZip = Join-Path $OutputDirectory 'python-3.13.17-embed-amd64.zip'
$expected = '9E35319BFFEDAB8B36AD44D8F377CB4F1733BCEC257A0B6D04D94F01486DDB38'
if (!(Test-Path -LiteralPath $pythonZip)) {
    Invoke-WebRequest -Uri 'https://www.python.org/ftp/python/3.13.17/python-3.13.17-embed-amd64.zip' -OutFile $pythonZip
}
if ((Get-FileHash -LiteralPath $pythonZip -Algorithm SHA256).Hash -ne $expected) {
    throw "The embedded Python checksum is invalid. File: $pythonZip"
}
Expand-Archive -LiteralPath $pythonZip -DestinationPath (Join-Path $stage 'python')
& (Join-Path $stage 'python\python.exe') (Join-Path $stage 'launch_phoenix_mica.py') --help
if ($LASTEXITCODE) { throw 'Embedded Python could not start the renderer helper.' }

$setup = Join-Path $repo 'installer\MicaDiscordPhoenix.iss'
& $InnoCompiler '/Qp' "/DAppVersion=$version" "/DAppSource=$stage" "/O$OutputDirectory" $setup
if ($LASTEXITCODE) { throw 'Inno Setup compilation failed.' }

$asset = 'Mica-Discord-Phoenix-Setup-x64.exe'
$hash = Get-FileHash -LiteralPath (Join-Path $OutputDirectory $asset) -Algorithm SHA256
("{0}  {1}" -f $hash.Hash.ToLowerInvariant(), $asset) | Set-Content -LiteralPath (Join-Path $OutputDirectory "$asset.sha256") -Encoding ascii
$resolvedStage = (Resolve-Path -LiteralPath $stage).Path
if (!$resolvedStage.StartsWith($OutputDirectory.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'The staging directory is outside the output directory.'
}
Remove-Item -LiteralPath $resolvedStage -Recurse -Force
Write-Output "Built $asset for $version."
