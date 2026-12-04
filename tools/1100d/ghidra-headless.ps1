# Run Ghidra's headless analyzer on the 1100D project.
#   tools\1100d\ghidra-headless.ps1 -import ..\1100D_extras\ROM1.BIN -loader BinaryLoader -loader-baseAddr 0xFF000000 -processor ARM:LE:32:v5t
#   tools\1100d\ghidra-headless.ps1 -process ROM1.BIN -noanalysis -postScript Foo.java
# Arguments go to analyzeHeadless unchanged; project location and name are added here.
#
# XDG_CONFIG_HOME / XDG_CACHE_HOME move Ghidra's settings out of AppData\Roaming:
# started from the Claude desktop app, Roaming is redirected and Ghidra's OSGi
# framework (Felix) refuses to compile scripts.  Same as tools\m50 on m50-platform.
# Close the project in the Ghidra GUI first: a project open in the GUI is locked.
$ErrorActionPreference = 'Stop'
$ghidra  = $env:GHIDRA_INSTALL_DIR; if (-not $ghidra) { $ghidra = 'C:\Users\aniba\Tools\ghidra_12.2_PUBLIC' }
$project = $env:T3_GHIDRA_PROJECT_DIR; if (-not $project) { $project = 'C:\Users\aniba\Documents\Proyectos\1100D_ghidra' }
$env:XDG_CONFIG_HOME = Join-Path (Split-Path $ghidra) 'ghidra-headless\config'
$env:XDG_CACHE_HOME  = Join-Path (Split-Path $ghidra) 'ghidra-headless\cache'
New-Item -ItemType Directory -Force $env:XDG_CONFIG_HOME, $env:XDG_CACHE_HOME, $project | Out-Null
$scripts = Join-Path $PSScriptRoot 'ghidra_scripts'
& (Join-Path $ghidra 'support\analyzeHeadless.bat') $project T3_105 -scriptPath $scripts @args
exit $LASTEXITCODE
