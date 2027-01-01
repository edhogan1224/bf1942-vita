# The one entry point for builds: preflight, then libraries ('deps') , the port ('vita') or the PC simulator and unit tests ('pc').
# -JoinFile (with 'vita'): a test build that reads ux0:data/bf1942/join.txt and joins that server; never one to give out.
param([ValidateSet('deps','vita','pc')][string]$Step = 'vita', [string]$Target = '', [switch]$JoinFile, [string]$DataDir = '')
# -DataDir ux0:data/<name> (with 'vita'): a test build with its files in another folder; never one to give out.
if ($DataDir -and $Step -eq 'vita') { $Target = "datadir=$DataDir $Target" }
if ($JoinFile -and $Step -eq 'vita') { $Target = "joinfile $Target" }
& "$PSScriptRoot\preflight.ps1"; if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$log = "D:\BF1942-Vita\out\sessions\$Step.log"
cmd /c "wsl -d Ubuntu-TDU -- bash /mnt/d/BF1942-Vita/tools/build-$Step.sh $Target > `"$log`" 2>&1"
"build exit $LASTEXITCODE, log $log"; exit $LASTEXITCODE
