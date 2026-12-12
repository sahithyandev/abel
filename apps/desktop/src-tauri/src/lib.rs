// Learn more about Tauri commands at https://tauri.app/develop/calling-rust/
#[tauri::command]
fn greet(name: &str) -> String {
    format!("Hello, {}! You've been greeted from Rust!", name)
}

#[tauri::command]
fn allow_notebook_directory(
    app: tauri::AppHandle,
    notebook_path: String,
) -> Result<(), String> {
    use tauri_plugin_fs::FsExt;

    let path = std::path::Path::new(&notebook_path);
    let directory = path
        .parent()
        .filter(|parent| !parent.as_os_str().is_empty())
        .unwrap_or_else(|| std::path::Path::new("."));
    let directory = directory
        .canonicalize()
        .map_err(|error| format!("could not resolve notebook directory: {error}"))?;
    app.fs_scope()
        .allow_directory(&directory, true)
        .map_err(|error| format!("could not allow notebook directory: {error}"))
}

#[cfg(test)]
mod tests {
    use super::greet;

    #[test]
    fn greets_the_requested_name() {
        assert_eq!(greet("Abel"), "Hello, Abel! You've been greeted from Rust!");
    }
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .plugin(tauri_plugin_fs::init())
        .plugin(tauri_plugin_opener::init())
        .invoke_handler(tauri::generate_handler![greet, allow_notebook_directory])
        .run(tauri::generate_context!())
        .expect("error while running tauri application");
}
