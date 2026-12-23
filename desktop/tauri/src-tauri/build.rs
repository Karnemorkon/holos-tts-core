fn main() {
    tauri_build::try_build(
        tauri_build::Attributes::new().app_manifest(
            tauri_build::AppManifest::new().commands(&[
                "models_status",
                "download_models",
                "start_server",
                "choose_wav_save_path",
                "write_wav_file",
                "reveal_wav_file",
            ]),
        ),
    )
    .expect("failed to run tauri-build");
}
