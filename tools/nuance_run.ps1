# Launch Nuance with a program, let it run N seconds, then close it.
# usage: powershell -ExecutionPolicy Bypass -File nuance_run.ps1 <program.cof> [seconds] [-Nuance <exe>]
#   -Nuance defaults to Nuance.exe in the current folder (use the patched build for live audio).
param([Parameter(Mandatory=$true)][string]$Program, [int]$Seconds = 15,
      [string]$Nuance = (Join-Path (Get-Location) 'Nuance.exe'))
$p = Start-Process -FilePath $Nuance -ArgumentList ('"' + $Program + '"') -WorkingDirectory (Split-Path $Nuance) -PassThru -WindowStyle Minimized
Start-Sleep -Seconds $Seconds
if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force; "stopped after $Seconds s" } else { "Nuance exited early, code $($p.ExitCode)" }
