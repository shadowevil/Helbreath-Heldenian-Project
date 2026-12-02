# Build hba_smoke through hba.props (Debug and Release) and run it on an archive; then the same on Linux in WSL.
# Usage: run_smoke.ps1 <archive.hba>. Exit 0 when every build and run passes.
param([Parameter(Mandatory = $true)][string]$Archive)
$ErrorActionPreference = 'Stop'
$env:MSBUILDDISABLENODEREUSE = '1'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = (Resolve-Path "$here\..\..\..\..").Path
$out = "$root\.claude\scratch\pm\hh0616\smoke"
$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find "MSBuild\**\Bin\MSBuild.exe" | Select-Object -First 1
$fail = 0
foreach ($c in 'Debug', 'Release') {
	& $msbuild "$here\hba_smoke.vcxproj" /p:Configuration=$c /p:Platform=x64 /nologo /v:minimal /nodeReuse:false
	if ($LASTEXITCODE) { Write-Output "windows $c build exit $LASTEXITCODE"; $fail = 1; continue }
	& "$out\$c\hba_smoke.exe" $Archive
	Write-Output "windows $c run exit $LASTEXITCODE"
	if ($LASTEXITCODE) { $fail = 1 }
}
$wsl = { param($p) '/mnt/' + $p.Substring(0, 1).ToLower() + $p.Substring(2).Replace('\', '/') }
$src = & $wsl "$here\hba_smoke.cpp"
$lib = & $wsl "$root\sources\dependencies\external\hba"
$bin = & $wsl $out
$arc = & $wsl (Resolve-Path $Archive).Path
foreach ($pair in @(@('release', '', '-O2'), @('debug', 'd', '-g'))) {
	$cfg, $sfx, $opt = $pair
	wsl -e bash -c "g++ -std=c++20 $opt -Wall -I$lib/include $src $lib/lib/linux/x64/libhba$sfx.a $lib/lib/linux/x64/libzstd$sfx.a -lcrypto -pthread -o $bin/hba_smoke_$cfg && $bin/hba_smoke_$cfg $arc"
	Write-Output "linux $cfg exit $LASTEXITCODE"
	if ($LASTEXITCODE) { $fail = 1 }
}
exit $fail
