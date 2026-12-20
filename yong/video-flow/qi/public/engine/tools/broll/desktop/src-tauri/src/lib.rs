//! 镜头库桌面端：托盘常驻；启动时如果后台服务（broll-core，Python）没在跑就拉起它，退出时让它体面地收尾。
//! 界面就是 web/dist（和局域网网页同一套），桌面端通过本机 http 端口直连服务，免证书。

use std::fs;
use std::io::{Read, Write};
use std::net::{SocketAddr, TcpStream};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::Mutex;
use std::time::{Duration, Instant};

use serde::{Deserialize, Serialize};
use tauri::menu::{Menu, MenuItem, PredefinedMenuItem};
use tauri::tray::{MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent};
use tauri::{AppHandle, Manager, WebviewUrl, WebviewWindowBuilder, WindowEvent};

#[derive(Serialize, Deserialize, Clone, Debug)]
struct DesktopConfig {
    /// broll 代码目录（含 core/ 与 pipeline/）
    core_dir: String,
    /// 跑服务的 Python（带 torch / transformers 的环境）
    python: String,
    /// 本机桌面端用的 http 端口（只监听 127.0.0.1）
    local_port: u16,
}

struct Core {
    child: Mutex<Option<Child>>,
    cfg: DesktopConfig,
}

const CANDIDATE_REPOS: &[&str] = &[];

fn guess_config() -> DesktopConfig {
    let mut repos: Vec<PathBuf> = vec![];
    for key in ["DAO_REPO", "DAO_ROOT"] {
        if let Ok(r) = std::env::var(key) {
            repos.push(PathBuf::from(r));
        }
    }
    repos.extend(CANDIDATE_REPOS.iter().map(PathBuf::from));
    for repo in repos {
        let core = repo.join(r"qi\public\engine\tools\broll");
        if !core.join("core").is_dir() {
            continue;
        }
        let host = std::env::var("COMPUTERNAME").unwrap_or_default().to_uppercase();
        let machine = repo.join(format!(r"qi\private\config\{}.json", host));
        let python = fs::read_to_string(&machine)
            .ok()
            .and_then(|s| serde_json::from_str::<serde_json::Value>(&s).ok())
            .and_then(|v| v.pointer("/netdisk/python").and_then(|p| p.as_str()).map(String::from))
            .unwrap_or_else(|| "python".into());
        return DesktopConfig { core_dir: core.to_string_lossy().into(), python, local_port: 43209 };
    }
    DesktopConfig { core_dir: String::new(), python: "python".into(), local_port: 43209 }
}

fn load_config(dir: &Path) -> DesktopConfig {
    let f = dir.join("desktop.json");
    if let Some(c) = fs::read_to_string(&f).ok().and_then(|s| serde_json::from_str(&s).ok()) {
        return c;
    }
    let c = guess_config();
    let _ = fs::create_dir_all(dir);
    let _ = fs::write(&f, serde_json::to_string_pretty(&c).unwrap_or_default());
    c
}

fn port_open(port: u16) -> bool {
    let addr: SocketAddr = ([127, 0, 0, 1], port).into();
    TcpStream::connect_timeout(&addr, Duration::from_millis(300)).is_ok()
}

/// 极简 HTTP POST（只发给本机服务）。
fn post_local(port: u16, path: &str, body: &str) -> Option<String> {
    let addr: SocketAddr = ([127, 0, 0, 1], port).into();
    let mut s = TcpStream::connect_timeout(&addr, Duration::from_secs(2)).ok()?;
    s.set_read_timeout(Some(Duration::from_secs(60))).ok()?;
    let req = format!(
        "POST {path} HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{body}",
        body.as_bytes().len()
    );
    s.write_all(req.as_bytes()).ok()?;
    let mut out = String::new();
    let _ = s.read_to_string(&mut out);
    Some(out)
}

fn start_core(app: &AppHandle) -> Option<Child> {
    let core = app.state::<Core>();
    let cfg = &core.cfg;
    if port_open(cfg.local_port) {
        return None; // 已经有服务在跑（比如之前手动开的），直接用
    }
    if cfg.core_dir.is_empty() {
        return None;
    }
    let log_dir = app.path().app_log_dir().unwrap_or_else(|_| std::env::temp_dir());
    let _ = fs::create_dir_all(&log_dir);
    let out = fs::File::create(log_dir.join("broll-core.log")).ok()?;
    let err = out.try_clone().ok()?;
    let mut cmd = Command::new(&cfg.python);
    cmd.args(["-X", "utf8", "-m", "core.server", "--local-port", &cfg.local_port.to_string()])
        .current_dir(&cfg.core_dir)
        .env("PYTHONIOENCODING", "utf-8")
        .stdin(Stdio::null())
        .stdout(Stdio::from(out))
        .stderr(Stdio::from(err));
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        cmd.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
    }
    cmd.spawn().ok()
}

fn show_main(app: &AppHandle) {
    if let Some(w) = app.get_webview_window("main") {
        let _ = w.show();
        let _ = w.unminimize();
        let _ = w.set_focus();
        return;
    }
    let port = app.state::<Core>().cfg.local_port;
    let init = format!("window.__BROLL_BASE__ = 'http://127.0.0.1:{port}';");
    let _ = WebviewWindowBuilder::new(app, "main", WebviewUrl::App("index.html".into()))
        .title("镜头库")
        .inner_size(1440.0, 900.0)
        .min_inner_size(960.0, 620.0)
        .initialization_script(&init)
        .build();
}

fn quit(app: &AppHandle) {
    let core = app.state::<Core>();
    let port = core.cfg.local_port;
    if let Some(mut child) = core.child.lock().unwrap().take() {
        // 先请服务体面收尾：运行中的建库任务改成“暂停”、还显存，再退出
        let _ = post_local(port, "/api/shutdown", "{}");
        let t = Instant::now();
        while t.elapsed() < Duration::from_secs(40) {
            if let Ok(Some(_)) = child.try_wait() {
                break;
            }
            std::thread::sleep(Duration::from_millis(300));
        }
        let _ = child.kill();
    }
    app.exit(0);
}

pub fn run() {
    tauri::Builder::default()
        .plugin(tauri_plugin_single_instance::init(|app, _args, _cwd| show_main(app)))
        .plugin(tauri_plugin_dialog::init())
        .setup(|app| {
            let dir = app.path().app_config_dir().unwrap_or_else(|_| std::env::temp_dir());
            let cfg = load_config(&dir);
            app.manage(Core { child: Mutex::new(None), cfg: cfg.clone() });
            let handle = app.handle().clone();
            let child = start_core(&handle);
            *app.state::<Core>().child.lock().unwrap() = child;

            let open = MenuItem::with_id(app, "open", "打开镜头库", true, None::<&str>)?;
            let release = MenuItem::with_id(app, "release", "立即释放检索显存", true, None::<&str>)?;
            let sep = PredefinedMenuItem::separator(app)?;
            let exit = MenuItem::with_id(app, "quit", "退出（停止后台服务）", true, None::<&str>)?;
            let menu = Menu::with_items(app, &[&open, &release, &sep, &exit])?;
            let port = cfg.local_port;
            TrayIconBuilder::with_id("tray")
                .icon(app.default_window_icon().unwrap().clone())
                .tooltip("镜头库")
                .menu(&menu)
                .show_menu_on_left_click(false)
                .on_menu_event(move |app, e| match e.id().as_ref() {
                    "open" => show_main(app),
                    "release" => {
                        let _ = post_local(port, "/api/gpu/release_all", r#"{"why":"托盘：立即释放"}"#);
                    }
                    "quit" => quit(app),
                    _ => {}
                })
                .on_tray_icon_event(|tray, e| {
                    if let TrayIconEvent::Click { button: MouseButton::Left, button_state: MouseButtonState::Up, .. } = e {
                        show_main(tray.app_handle());
                    }
                })
                .build(app)?;

            // 等服务起来（库载入约 10 秒）再开窗口；界面自己也会重试连接
            let h2 = handle.clone();
            std::thread::spawn(move || {
                let t = Instant::now();
                while t.elapsed() < Duration::from_secs(30) && !port_open(port) {
                    std::thread::sleep(Duration::from_millis(400));
                }
                let h3 = h2.clone();
                let _ = h2.run_on_main_thread(move || show_main(&h3));
            });
            Ok(())
        })
        .on_window_event(|w, e| {
            if let WindowEvent::CloseRequested { api, .. } = e {
                // 关窗口 = 收到托盘，服务和建库继续跑
                api.prevent_close();
                let _ = w.hide();
            }
        })
        .build(tauri::generate_context!())
        .expect("镜头库启动失败")
        .run(|_app, _e| {});
}
