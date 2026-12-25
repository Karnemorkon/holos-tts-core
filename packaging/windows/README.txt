HolosTTS core — portable build (Windows x64, no Docker)
=======================================================

1. Extract the zip to any folder.
2. Download models once (~0.8 GB, holos-onnx bundle): right-click download-models.ps1 ->
   "Run with PowerShell" (or: powershell -ExecutionPolicy Bypass -File download-models.ps1)
3. Run holos-tts.bat
   The browser opens http://127.0.0.1:8004/ (synthesis + voice cloning UI).

Requirements: Windows 10/11 x64, ~2 GB RAM, Microsoft Visual C++ Redistributable
2015-2022 (usually already installed). No installer, no admin rights.
The service listens on 127.0.0.1 only. Change port: set HOLOS_PORT=9000
Expose to LAN: set HOLOS_HOST=0.0.0.0 (no authentication — be careful).

Data:
  models\    model files (override with HOLOS_MODELS_DIR)
             models\holos-onnx\ - multi-stage bundle (default format)
  models\stress_user.txt  user word-stress dictionary (edit in Notepad: one
             word per line, '+' after the stressed vowel, e.g. ka+va).
             User entries override the built-in dictionary. See file header.
  speakers\  cloned voices (*.npy)

CLI: bin\holos-cli.exe
     Examples: bin\holos-cli.exe --help, bin\holos-cli.exe info
MCP: the server exposes http://127.0.0.1:8004/mcp (Streamable HTTP, JSON-RPC 2.0).
     stdio proxy for MCP clients: bin\holos-mcp.exe (HOLOS_MCP_URL, default
     http://127.0.0.1:8004/mcp). See docs/CLI.md and docs/MCP.md in the repo.
Logs: console window; stop with Ctrl+C.

Do not clone voices without consent. Not affiliated with the model author.
