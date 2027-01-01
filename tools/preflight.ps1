# Read-only: refuses (exit 22) if any build/runner job is active (Windows or WSL) or space is below the buffer.
param([double]$MinFreeD = 8, [double]$MinFreeC = 6)
$names = 'cmake','ninja','cl','link','clang','clang-cl','lld-link','msbuild','cc1','cc1plus','ps2EntryRunner','opentdu*','arm-vita-eabi*'
$active = @(Get-Process -Name $names -ErrorAction SilentlyContinue | ForEach-Object { "$($_.ProcessName)#$($_.Id)" })
$active += @(wsl -d Ubuntu-TDU -- ps -eo comm= | Where-Object { $_ -match '^(cmake|ninja|make|cc1|cc1plus|ld|collect2|arm-vita)' })
$c = [IO.DriveInfo]::new('C:\').AvailableFreeSpace / 1GB; $d = [IO.DriveInfo]::new('D:\').AvailableFreeSpace / 1GB
'{0:N1} GiB free on C:, {1:N1} GiB free on D:' -f $c, $d
$fail = $false
if ($active.Count) { "Active jobs: $($active -join ', ')"; $fail = $true }
if ($c -lt $MinFreeC) { "C: below $MinFreeC GiB buffer"; $fail = $true }
if ($d -lt $MinFreeD) { "D: below $MinFreeD GiB buffer"; $fail = $true }
if ($fail) { 'PREFLIGHT: REFUSE'; exit 22 }
'PREFLIGHT: OK'; exit 0
