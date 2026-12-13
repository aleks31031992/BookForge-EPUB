param([Parameter(Mandatory=$true)][string]$InputFile,
      [Parameter(Mandatory=$true)][string]$OutputFile)
$ErrorActionPreference = 'Stop'
[IO.File]::WriteAllBytes($OutputFile, [Convert]::FromBase64String([IO.File]::ReadAllText($InputFile)))
