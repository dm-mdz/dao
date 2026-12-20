# AE 崩溃后的收尾对话框：依次按“确定”（Enter），“保存副本”按 Esc（不另存），直到 AE 退出或 60 秒
Add-Type @"
using System; using System.Text; using System.Runtime.InteropServices; using System.Collections.Generic;
public class AD { public delegate bool P(IntPtr h, IntPtr l);
[DllImport("user32.dll")] public static extern bool EnumWindows(P f, IntPtr l);
[DllImport("user32.dll")] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
[DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p);
[DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h); [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
[DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
public static List<IntPtr> L(uint pid){ var r=new List<IntPtr>(); EnumWindows((h,l)=>{uint p; GetWindowThreadProcessId(h,out p); if(p==pid && IsWindowVisible(h)){var s=new StringBuilder(256); GetWindowText(h,s,256); if(s.Length==0 || s.ToString()=="保存副本") r.Add(h);} return true;}, IntPtr.Zero); return r;} }
"@
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt 60) {
  $p = Get-Process AfterFX -ErrorAction SilentlyContinue | select -First 1; if (-not $p) { "AE exited"; break }
  $hs = [AD]::L($p.Id); if ($hs.Count -eq 0) { Start-Sleep 2; continue }
  foreach ($h in $hs) { $sb = New-Object System.Text.StringBuilder 256; [AD]::GetWindowText($h, $sb, 256) | Out-Null; $vk = if ($sb.ToString() -eq '保存副本') { 0x1B } else { 0x0D }
    [AD]::keybd_event(0x87,0,0,[UIntPtr]::Zero); [AD]::keybd_event(0x87,0,2,[UIntPtr]::Zero); [AD]::SetForegroundWindow($h) | Out-Null; Start-Sleep -Milliseconds 300
    if ([AD]::GetForegroundWindow() -eq $h) { [AD]::keybd_event($vk,0,0,[UIntPtr]::Zero); [AD]::keybd_event($vk,0,2,[UIntPtr]::Zero); "key $vk -> $h [$($sb.ToString())]" } }
  Start-Sleep 3 }
