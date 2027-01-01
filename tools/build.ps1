# The one entry point for builds: preflight, then libraries ('deps') , the port ('vita') or the PC simulator and unit tests ('pc').
param([ValidateSet('deps','vita','pc')][string]$Step = 'vita', [string]$Target = '')
& "$PSScriptRoot\preflight.ps1"; if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$log = "D:\BF1942-Vita\out\sessions\$Step.log"
cmd /c "wsl -d Ubuntu-TDU -- bash /mnt/d/BF1942-Vita/tools/build-$Step.sh $Target > `"$log`" 2>&1"
"build exit $LASTEXITCODE, log $log"; exit $LASTEXITCODE
