// 镜头库桌面端入口（Windows 下不弹控制台窗口）
#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

fn main() {
    broll_desktop_lib::run()
}
