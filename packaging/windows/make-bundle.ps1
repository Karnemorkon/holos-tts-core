param(
    [Parameter(Mandatory = $true)][string]$Prefix,
    [string]$OrtBin = ""
)

$ErrorActionPreference = "Stop"
$Here = Split-Path -Parent $MyInvocation.MyCommand.Path

foreach ($exe in @("holos-server.exe", "holos-cli.exe", "holos-mcp.exe")) {
    if (-not (Test-Path (Join-Path $Prefix "bin\$exe"))) {
        throw "missing $Prefix\bin\$exe"
    }
}

Copy-Item "$Here\holos-tts.bat" $Prefix
Copy-Item "$Here\open-ui.ps1" $Prefix
Copy-Item "$Here\download-models.ps1" $Prefix
Copy-Item "$Here\README.txt" $Prefix
New-Item -ItemType Directory -Force -Path (Join-Path $Prefix "models"), (Join-Path $Prefix "speakers") | Out-Null

# Шаблон словника користувача (щоб файл пояснював, як додавати наголоси).
# Не перезаписуємо, якщо вже є (збереження правок при перезбиранні).
$userStress = Join-Path $Prefix "models\stress_user.txt"
if (-not (Test-Path $userStress)) {
    Copy-Item (Join-Path (Split-Path -Parent $Here) "stress_user.txt") $userStress
}

if ($OrtBin) {
    $dlls = @(Get-ChildItem -Path $OrtBin -Filter "onnxruntime*.dll" -ErrorAction SilentlyContinue)
    if (-not $dlls) { throw "onnxruntime dll not found in $OrtBin" }
    if (-not ($dlls | Where-Object { $_.Name -eq "onnxruntime.dll" })) {
        throw "onnxruntime.dll not found in $OrtBin"
    }
    $dlls | Copy-Item -Destination (Join-Path $Prefix "bin")
}

Write-Host "bundle ready: $Prefix"
