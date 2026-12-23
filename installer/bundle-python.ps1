# Makes installer\python: a complete Python 3.11 with everything the Claude and analysis helpers need,
# for the installer to put next to the app (docs/phase21-redesign.md). Needs the internet.
$ErrorActionPreference = 'Stop'
$version = '3.11.9'
$here = $PSScriptRoot
$work = Join-Path $here 'python-download'
$python = Join-Path $here 'python'
if (Test-Path $python) { Remove-Item -Recurse -Force $python }
New-Item -ItemType Directory -Force $work | Out-Null

# The Python Software Foundation's own relocatable package.
$zip = Join-Path $work 'python.zip'
Invoke-WebRequest "https://www.nuget.org/api/v2/package/python/$version" -OutFile $zip
Expand-Archive $zip (Join-Path $work 'package') -Force
Move-Item (Join-Path $work 'package/tools') $python
Remove-Item -Recurse -Force $work

$exe = Join-Path $python 'python.exe'
& $exe -m ensurepip --upgrade
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
& $exe -m pip install --no-warn-script-location --disable-pip-version-check --no-cache-dir -r (Join-Path $here '../analysis/requirements.txt') -r (Join-Path $here '../sidecar/requirements.txt')
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

# Compiled ahead: Program Files isn't writable, so Python couldn't keep them later and each start would be slow.
Get-ChildItem $python -Recurse -Directory -Filter tests | Where-Object { $_.FullName -match 'site-packages' } | Remove-Item -Recurse -Force -ErrorAction SilentlyContinue
& $exe -m compileall -q -j 0 (Join-Path $python 'Lib')
$global:LASTEXITCODE = 0  # a package can ship a file that isn't meant to compile
"Python: {0:N0} MB" -f ((Get-ChildItem $python -Recurse -File | Measure-Object Length -Sum).Sum / 1MB)
