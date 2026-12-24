#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

mod models;

use std::fs::{self, OpenOptions};
use std::io::Write;
use std::net::TcpListener;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::Duration;

use tauri::{AppHandle, Manager};
use tauri_plugin_dialog::DialogExt;
use tauri_plugin_opener::OpenerExt;
use tauri_plugin_shell::process::{CommandChild, CommandEvent};
use tauri_plugin_shell::ShellExt;

struct ServerChild(Mutex<Option<CommandChild>>);

fn free_port() -> Option<u16> {
    TcpListener::bind("127.0.0.1:0").ok().and_then(|l| l.local_addr().ok()).map(|a| a.port())
}

#[tauri::command]
fn models_status() -> models::Status {
    models::status()
}

#[tauri::command]
async fn download_models(app: AppHandle) -> Result<(), String> {
    models::download_all(&app).await
}

#[tauri::command]
async fn start_server(app: AppHandle) -> Result<String, String> {
    tauri::async_runtime::spawn_blocking(move || start_server_impl(&app))
        .await
        .map_err(|e| e.to_string())?
}

fn ensure_wav_extension(path: PathBuf) -> PathBuf {
    let has_wav = path
        .extension()
        .map(|e| e.to_string_lossy().eq_ignore_ascii_case("wav"))
        .unwrap_or(false);
    if has_wav {
        return path;
    }
    let mut name = path
        .file_name()
        .map(|n| n.to_os_string())
        .unwrap_or_default();
    name.push(".wav");
    path.with_file_name(name)
}

/// Показує нативний діалог вибору місця збереження WAV.
/// Повертає `None`, якщо користувач скасував діалог.
#[tauri::command]
async fn choose_wav_save_path(
    app: AppHandle,
    default_name: String,
) -> Result<Option<String>, String> {
    tauri::async_runtime::spawn_blocking(move || {
        let name = Path::new(&default_name)
            .file_name()
            .and_then(|n| n.to_str())
            .filter(|n| !n.is_empty())
            .unwrap_or("holos.wav")
            .to_string();
        let name = ensure_wav_extension(PathBuf::from(name))
            .file_name()
            .and_then(|n| n.to_str())
            .unwrap_or("holos.wav")
            .to_string();
        let picked = app
            .dialog()
            .file()
            .set_title("Зберегти WAV")
            .add_filter("WAV аудіо", &["wav"])
            .set_file_name(&name)
            .blocking_save_file();
        match picked {
            Some(file_path) => {
                let path = ensure_wav_extension(file_path.into_path().map_err(|e| e.to_string())?);
                Ok(Some(path.to_string_lossy().into_owned()))
            }
            None => Ok(None),
        }
    })
    .await
    .map_err(|e| format!("помилка діалогу збереження: {e}"))?
}

fn decode_wav_path_header(header: &str) -> Result<PathBuf, String> {
    let decoded = percent_encoding::percent_decode_str(header)
        .decode_utf8()
        .map_err(|_| "некоректний шлях до файлу".to_string())?;
    let raw = decoded.as_ref();
    if raw.is_empty() {
        return Err("порожній шлях до файлу".into());
    }
    let path = PathBuf::from(raw);
    if path.file_name().is_none() {
        return Err("некоректний шлях до файлу".into());
    }
    Ok(path)
}

/// Записує сирі байти WAV у шлях, переданий у заголовку `path`
/// (percent-encoded UTF-8). Повертає фактичний шлях запису.
#[tauri::command]
fn write_wav_file(request: tauri::ipc::Request<'_>) -> Result<String, String> {
    let bytes = match request.body() {
        tauri::ipc::InvokeBody::Raw(data) => data.as_slice(),
        _ => return Err("очікувалися бінарні дані WAV".into()),
    };
    if bytes.len() < 12 || &bytes[0..4] != b"RIFF" || &bytes[8..12] != b"WAVE" {
        return Err("файл не схожий на WAV".into());
    }
    let header = request
        .headers()
        .get("path")
        .and_then(|v| v.to_str().ok())
        .ok_or_else(|| "не вказано шлях для збереження".to_string())?;
    let path = decode_wav_path_header(header)?;
    if let Some(parent) = path.parent() {
        if !parent.as_os_str().is_empty() && !parent.is_dir() {
            return Err(format!("папка не існує: {}", parent.display()));
        }
    }
    fs::write(&path, bytes)
        .map_err(|e| format!("не вдалося записати {}: {e}", path.display()))?;
    Ok(path.to_string_lossy().into_owned())
}

/// Відкриває системний файловий менеджер із виділеним файлом.
#[tauri::command]
fn reveal_wav_file(app: AppHandle, path: String) -> Result<(), String> {
    let path = PathBuf::from(path);
    if !path.is_file() {
        return Err(format!("файл не знайдено: {}", path.display()));
    }
    app.opener()
        .reveal_item_in_dir(&path)
        .map_err(|e| format!("не вдалося відкрити папку: {e}"))
}

fn sidecar_log_path() -> PathBuf {
    let models = models::models_dir();
    models
        .parent()
        .map(Path::to_path_buf)
        .unwrap_or(models)
        .join("logs")
        .join("sidecar.log")
}

fn spawn_log_reader(
    mut rx: tauri::async_runtime::Receiver<CommandEvent>,
    log_path: PathBuf,
) -> Arc<AtomicBool> {
    let exited = Arc::new(AtomicBool::new(false));
    let exited_flag = Arc::clone(&exited);
    std::thread::spawn(move || {
        let dir = log_path.parent().unwrap_or_else(|| Path::new("."));
        let _ = fs::create_dir_all(dir);
        let rotate = fs::metadata(&log_path).map(|m| m.len() > 1_000_000).unwrap_or(false);
        let mut file = if rotate {
            fs::File::create(&log_path)
        } else {
            OpenOptions::new().create(true).append(true).open(&log_path)
        }
        .ok();
        if let Some(f) = file.as_mut() {
            let _ = writeln!(f, "=== {} ===", log_path.display());
        }
        while let Some(event) = rx.blocking_recv() {
            match event {
                CommandEvent::Stdout(bytes) => {
                    if let Some(f) = file.as_mut() {
                        let _ = writeln!(f, "[out] {}", String::from_utf8_lossy(&bytes));
                    }
                }
                CommandEvent::Stderr(bytes) => {
                    if let Some(f) = file.as_mut() {
                        let _ = writeln!(f, "[err] {}", String::from_utf8_lossy(&bytes));
                    }
                }
                CommandEvent::Error(err) => {
                    if let Some(f) = file.as_mut() {
                        let _ = writeln!(f, "[error] {err}");
                    }
                }
                CommandEvent::Terminated(payload) => {
                    if let Some(f) = file.as_mut() {
                        let _ = writeln!(
                            f,
                            "[exit] code={:?} signal={:?}",
                            payload.code, payload.signal
                        );
                    }
                    exited_flag.store(true, Ordering::SeqCst);
                }
                _ => {}
            }
        }
        if let Some(mut f) = file {
            let _ = f.flush();
        }
    });
    exited
}

fn stop_server(app: &AppHandle) {
    let child = app.state::<ServerChild>().0.lock().unwrap().take();
    if let Some(child) = child {
        let _ = child.kill();
    }
}

fn fail_with_log(app: &AppHandle, log_path: &Path, message: &str) -> String {
    stop_server(app);
    format!("{message}. Лог: {}", log_path.display())
}

fn start_server_impl(app: &AppHandle) -> Result<String, String> {
    let port = match std::env::var("HOLOS_PORT") {
        Ok(p) if !p.is_empty() => p.parse().map_err(|_| "некоректний HOLOS_PORT")?,
        _ => free_port().ok_or("не вдалося знайти вільний порт")?,
    };
    let mdir = models::models_dir();
    let sdir = mdir.parent().map(|p| p.join("speakers")).unwrap_or_else(|| PathBuf::from("speakers"));

    let mut vb_dir = mdir.join("verbalizer").join("lilnormalizer-uk");
    if !vb_dir.join("config.json").is_file() {
        let gemma = mdir.join("verbalizer").join("gemma-int8");
        if gemma.join("model.onnx").is_file() {
            vb_dir = gemma;
        }
    }

    let mut cmd = app
        .shell()
        .sidecar("holos-server")
        .map_err(|e| format!("sidecar holos-server не знайдено: {e}"))?
        .env("HOLOS_HOST", "127.0.0.1")
        .env("HOLOS_PORT", port.to_string())
        .env("HOLOS_MODELS_DIR", &mdir)
        .env("HOLOS_VERBALIZER_DIR", &vb_dir)
        .env("HOLOS_VOICE_ENCODER", mdir.join("voice_encoder.onnx"))
        .env("HOLOS_SPEAKERS_DIR", &sdir);

    // Багатоетапний бандл holos-onnx — типовий формат. Якщо його ще немає
    // (оновлення зі старої версії), лишаємось на legacy-графі.
    let bundle = models::bundle_dir();
    if models::bundle_manifest().is_file() {
        cmd = cmd.env("HOLOS_ONNX", &bundle);
        cmd = cmd.env("HOLOS_MODEL_FORMAT", "bundle");
    } else {
        let legacy = mdir.join("holos_cpu_int8.onnx");
        if legacy.is_file() {
            cmd = cmd.env("HOLOS_ONNX", &legacy);
            cmd = cmd.env("HOLOS_MODEL_FORMAT", "legacy");
        }
    }

    let res = app.path().resource_dir().map_err(|e| e.to_string())?;
    let lib = res.join("lib");
    #[cfg(target_os = "linux")]
    {
        let mut ld = lib.display().to_string();
        if let Ok(old) = std::env::var("LD_LIBRARY_PATH") {
            if !old.is_empty() {
                ld.push(':');
                ld.push_str(&old);
            }
        }
        cmd = cmd.env("LD_LIBRARY_PATH", ld);
    }
    #[cfg(target_os = "windows")]
    {
        // ORT DLLs live next to the executables; keep lib/ as a fallback for
        // installs created before the layout change.
        let mut path = res.display().to_string();
        if lib.is_dir() {
            path.push(';');
            path.push_str(&lib.display().to_string());
        }
        if let Ok(old) = std::env::var("PATH") {
            if !old.is_empty() {
                path.push(';');
                path.push_str(&old);
            }
        }
        cmd = cmd.env("PATH", path);
    }
    #[cfg(not(any(target_os = "linux", target_os = "windows")))]
    let _ = lib;

    let (rx, child) = cmd.spawn().map_err(|e| format!("не вдалося запустити сервер: {e}"))?;
    let log_path = sidecar_log_path();
    let exited = spawn_log_reader(rx, log_path.clone());
    *app.state::<ServerChild>().0.lock().unwrap() = Some(child);

    let base = format!("http://127.0.0.1:{port}");
    let client = reqwest::blocking::Client::builder()
        .timeout(Duration::from_secs(2))
        .build()
        .map_err(|e| e.to_string())?;

    for _ in 0..240 {
        if exited.load(Ordering::SeqCst) {
            return Err(fail_with_log(app, &log_path, "сервер завершився під час запуску"));
        }
        if let Ok(r) = client.get(format!("{base}/healthz")).send() {
            if r.status().is_success() {
                return Ok(base);
            }
        }
        std::thread::sleep(Duration::from_millis(500));
    }
    Err(fail_with_log(
        app,
        &log_path,
        "сервер не відповідає на /healthz за 120 c",
    ))
}

fn main() {
    tauri::Builder::default()
        .plugin(tauri_plugin_shell::init())
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_opener::init())
        .manage(ServerChild(Mutex::new(None)))
        .invoke_handler(tauri::generate_handler![
            models_status,
            download_models,
            start_server,
            choose_wav_save_path,
            write_wav_file,
            reveal_wav_file
        ])
        .build(tauri::generate_context!())
        .expect("error while running tauri application")
        .run(|app, event| {
            if let tauri::RunEvent::ExitRequested { .. } = event {
                stop_server(app);
            }
        });
}
