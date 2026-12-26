# Puts the download together: dist\Snowfall-Windows-v<version>.zip and its SHA-256. First build.bat.
param([string]$Version = '1.0.1')
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$stage = Join-Path $here 'build\pack'
if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
$licences = "$stage\Snowfall\licenses"
New-Item -ItemType Directory -Force $licences, "$here\dist" | Out-Null
Copy-Item "$here\build\Snowfall.asi" $stage
Copy-Item "$here\LICENSE" "$licences\LICENSE.txt"
Copy-Item "$here\CREDITS.md" "$licences\CREDITS.txt"
Copy-Item "$here\sdk\LICENSE-loader.txt" "$licences\LICENSE-loader.txt"
Copy-Item "$here\third_party\minhook\LICENSE.txt" "$licences\LICENSE-minhook.txt"
Copy-Item "$here\INSTALL.md" "$stage\INSTALL.txt"
$zip = "$here\dist\Snowfall-Windows-v$Version.zip"
if (Test-Path $zip) { Remove-Item $zip }
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($zip, 'Create')
foreach ($f in Get-ChildItem $stage -Recurse -File) {
    $name = $f.FullName.Substring($stage.Length + 1).Replace('\', '/')
    [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $f.FullName, $name, 'Optimal')
}
$archive.Dispose()
$hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
[IO.File]::WriteAllText("$zip.sha256", "$hash  $(Split-Path $zip -Leaf)`n")
"$zip  $([math]::Round((Get-Item $zip).Length / 1KB)) KB  $hash"
