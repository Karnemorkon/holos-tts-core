# Download the default HolosTTS model set (multi-stage holos-onnx bundle,
# ~0.7 GB; INT8 lilstressor-uk + INT8 lilnormalizer-uk v11) from Hugging Face.
# Already present files are skipped, but INT8 SHA-256 digests from config.json
# are always verified. Use -WithLilnormalizerParity for the high-parity variant.
param([switch]$WithLilnormalizerParity)
$ErrorActionPreference = "Stop"
$ProgressPreference = "SilentlyContinue"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Dir = Split-Path -Parent $MyInvocation.MyCommand.Path
$Out = if ($env:HOLOS_MODELS_DIR) { $env:HOLOS_MODELS_DIR } else { Join-Path $Dir "models" }
$Repo = if ($env:HOLOS_HF_REPO) { $env:HOLOS_HF_REPO } else { "Morkon/holos-native-models" }
$Base = "https://huggingface.co/$Repo/resolve/main"
$VoicesUrl = if ($env:HOLOS_VOICES_URL) {
    $env:HOLOS_VOICES_URL
} else {
    "https://huggingface.co/datasets/Morkon/holos-voices-uk-cc0/resolve/main/onnx/voices.npz"
}

$Files = @(
    @("holos-onnx-int8/holos_onnx.json", "holos-onnx/holos_onnx.json"),
    @("holos-onnx-int8/encoder.onnx", "holos-onnx/encoder.onnx"),
    @("holos-onnx-int8/prosody.onnx", "holos-onnx/prosody.onnx"),
    @("holos-onnx-int8/decoder.onnx", "holos-onnx/decoder.onnx"),
    @("holos-onnx-int8/decoder_window.onnx", "holos-onnx/decoder_window.onnx"),
    @("holos-onnx-int8/source.onnx", "holos-onnx/source.onnx"),
    @("stress/stress.trie", "stress.trie"),
    @("stress/lilstressor-int8/config.json", "stress/lilstressor-int8/config.json"),
    @("stress/lilstressor-int8/model.onnx", "stress/lilstressor-int8/model.onnx"),
    @("stress/lilstressor-int8/LICENSE-APACHE-2.0.txt", "stress/lilstressor-int8/LICENSE-APACHE-2.0.txt"),
    @("stress/lilstressor-int8/NOTICE.md", "stress/lilstressor-int8/NOTICE.md"),
    @("accentor/accentor-lite.onnx", "accentor-lite.onnx"),
    @("tts/voice_encoder.onnx", "voice_encoder.onnx"),
    @("verbalizer/lilnormalizer-uk/config.json", "verbalizer/lilnormalizer-uk/config.json"),
    @("verbalizer/lilnormalizer-uk/encoder.onnx", "verbalizer/lilnormalizer-uk/encoder.onnx"),
    @("verbalizer/lilnormalizer-uk/spans.onnx", "verbalizer/lilnormalizer-uk/spans.onnx"),
    @("verbalizer/lilnormalizer-uk/decoder_step.onnx", "verbalizer/lilnormalizer-uk/decoder_step.onnx"),
    @("verbalizer/lilnormalizer-uk/LICENSE", "verbalizer/lilnormalizer-uk/LICENSE"),
    @("verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt", "verbalizer/lilnormalizer-uk/LICENSE-APACHE-2.0.txt"),
    @("verbalizer/lilnormalizer-uk/NOTICE.md", "verbalizer/lilnormalizer-uk/NOTICE.md")
)

if ($WithLilnormalizerParity) {
    $Files += @(
        @("verbalizer/lilnormalizer-uk-parity/config.json", "verbalizer/lilnormalizer-uk-parity/config.json"),
        @("verbalizer/lilnormalizer-uk-parity/encoder.onnx", "verbalizer/lilnormalizer-uk-parity/encoder.onnx"),
        @("verbalizer/lilnormalizer-uk-parity/spans.onnx", "verbalizer/lilnormalizer-uk-parity/spans.onnx"),
        @("verbalizer/lilnormalizer-uk-parity/decoder_step.onnx", "verbalizer/lilnormalizer-uk-parity/decoder_step.onnx"),
        @("verbalizer/lilnormalizer-uk-parity/LICENSE", "verbalizer/lilnormalizer-uk-parity/LICENSE"),
        @("verbalizer/lilnormalizer-uk-parity/LICENSE-APACHE-2.0.txt", "verbalizer/lilnormalizer-uk-parity/LICENSE-APACHE-2.0.txt"),
        @("verbalizer/lilnormalizer-uk-parity/NOTICE.md", "verbalizer/lilnormalizer-uk-parity/NOTICE.md")
    )
}

# The voice catalog is always refreshed (cheap, ~21 KB) so existing installs
# pick up dataset updates.
Write-Host "  voices.npz will be fetched from: $VoicesUrl"

New-Item -ItemType Directory -Force -Path $Out | Out-Null

foreach ($f in $Files) {
    $src = $f[0]
    $dst = $f[1]
    $path = Join-Path $Out $dst

    if ((Test-Path $path) -and ((Get-Item $path).Length -gt 0)) {
        Write-Host "  skip  $dst"
        continue
    }

    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $path) | Out-Null
    Write-Host "  fetch $dst"
    Invoke-WebRequest -UseBasicParsing -Uri "$Base/$src" -OutFile "$path.part"
    Move-Item -Force "$path.part" $path
}

# Download the current voice catalog from the dataset (unconditional refresh).
$voices_out = Join-Path $Out "holos-onnx\voices.npz"
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $voices_out) | Out-Null
Write-Host "  fetch voices.npz  (from $VoicesUrl)"
Invoke-WebRequest -UseBasicParsing -Uri $VoicesUrl -OutFile "$voices_out.part"
Move-Item -Force "$voices_out.part" $voices_out

# Verify INT8 derivative weights against quantized_*_sha256 in config.json.
function Verify-Quantized([string]$Dir) {
    $cfg = Join-Path $Dir "config.json"
    if (-not (Test-Path $cfg)) { return }
    $json = Get-Content -Raw $cfg | ConvertFrom-Json
    $entries = $json.PSObject.Properties | Where-Object { $_.Name -like "quantized_*_sha256" }
    foreach ($p in $entries) {
        $stem = $p.Name -replace '^quantized_', '' -replace '_sha256$', ''
        $file = if ($stem -eq 'decoder') { 'decoder_step.onnx' } else { "$stem.onnx" }
        $path = Join-Path $Dir $file
        $actual = (Get-FileHash -Algorithm SHA256 -Path $path).Hash.ToLowerInvariant()
        $expected = ([string]$p.Value).ToLowerInvariant()
        if ($actual -ne $expected) {
            throw "SHA-256 mismatch for $path (expected $expected, got $actual)"
        }
        Write-Host "  OK  $file  INT8 SHA-256"
    }
}
Verify-Quantized (Join-Path $Out "stress\lilstressor-int8")
Verify-Quantized (Join-Path $Out "verbalizer\lilnormalizer-uk")
$Parity = Join-Path $Out "verbalizer\lilnormalizer-uk-parity"
if (Test-Path (Join-Path $Parity "config.json")) { Verify-Quantized $Parity }

Write-Host ""
Write-Host "Done. Run holos-tts.bat"
