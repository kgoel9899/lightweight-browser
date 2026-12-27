# Reads one command per line, answers one line per command. Kept running so each key press is quick.
Add-Type -ReferencedAssemblies System.Drawing,System.Windows.Forms -TypeDefinition @'
using System; using System.Collections.Generic; using System.Runtime.InteropServices; using System.Text; using System.Drawing;
public static class U {
  [DllImport("user32.dll")] static extern void keybd_event(byte vk, byte scan, uint flags, IntPtr extra);
  [DllImport("user32.dll")] static extern uint MapVirtualKeyW(uint code, uint type);
  [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
  [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] static extern bool SetProcessDPIAware();
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] static extern void mouse_event(uint f, int x, int y, uint d, IntPtr e);
  delegate bool EP(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] static extern bool EnumWindows(EP f, IntPtr l);
  [StructLayout(LayoutKind.Sequential)] struct KI { public ushort vk, scan; public uint flags, time; public IntPtr extra; public long pad; }
  [StructLayout(LayoutKind.Sequential)] struct IN { public uint type; public KI ki; }
  [DllImport("user32.dll")] static extern uint SendInput(uint n, IN[] i, int size);
  static readonly Dictionary<string, byte> K = new Dictionary<string, byte> {
    {"ctrl",0x11},{"shift",0x10},{"alt",0x12},{"tab",9},{"return",13},{"escape",27},{"space",32},{"prior",33},{"next",34},{"end",35},{"home",36},
    {"left",37},{"up",38},{"right",39},{"down",40},{"delete",46},{"plus",0xBB},{"minus",0xBD},{"backspace",8}};
  public static void Init() { SetProcessDPIAware(); }
  static void Send(byte vk, bool up) { uint ext = (vk >= 33 && vk <= 40) || vk == 46 ? 1u : 0u; keybd_event(vk, (byte)MapVirtualKeyW(vk, 0), ext | (up ? 2u : 0u), IntPtr.Zero); }
  public static void Key(string combo) {
    var v = new List<byte>();
    foreach (var p in combo.ToLowerInvariant().Split('+')) {
      byte b; int n;
      if (K.TryGetValue(p, out b)) v.Add(b);
      else if (p.Length > 1 && p[0] == 'f' && int.TryParse(p.Substring(1), out n)) v.Add((byte)(0x6F + n));
      else v.Add((byte)char.ToUpperInvariant(p[0]));
    }
    foreach (var b in v) { Send(b, false); System.Threading.Thread.Sleep(15); }
    v.Reverse(); foreach (var b in v) { Send(b, true); System.Threading.Thread.Sleep(15); }
  }
  public static void Type(string s) {
    foreach (char c in s) {
      var i = new IN[2]; i[0].type = i[1].type = 1; i[0].ki.scan = i[1].ki.scan = c; i[0].ki.flags = 4; i[1].ki.flags = 6;
      SendInput(2, i, Marshal.SizeOf(typeof(IN))); System.Threading.Thread.Sleep(12);
    }
  }
  static string Text(IntPtr h) { var s = new StringBuilder(512); GetWindowTextW(h, s, 512); return s.ToString(); }
  static string Class(IntPtr h) { var s = new StringBuilder(128); GetClassNameW(h, s, 128); return s.ToString(); }
  static List<IntPtr> Tops(string cls) { var r = new List<IntPtr>(); EnumWindows((h, l) => { if (IsWindowVisible(h) && Class(h) == cls) r.Add(h); return true; }, IntPtr.Zero); return r; }
  public static string Title() { return Text(GetForegroundWindow()); }
  public static string Count(string cls) { return Tops(cls).Count.ToString(); }
  public static string Front(string cls) {
    var t = Tops(cls); if (t.Count == 0) return "none";
    if (GetForegroundWindow() != t[0]) { Send(0x12, false); Send(0x12, true); SetForegroundWindow(t[0]); }
    return Text(GetForegroundWindow());
  }
  [StructLayout(LayoutKind.Sequential)] struct RC { public int l, t, r, b; }
  [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr h, out RC r);
  [DllImport("user32.dll")] static extern bool ClientToScreen(IntPtr h, ref RC p);
  // The inside of the front window on the screen: left, top, right.
  public static string Rect() { RC r, o = new RC(); var h = GetForegroundWindow(); GetClientRect(h, out r); ClientToScreen(h, ref o); return o.l + " " + o.t + " " + (o.l + r.r); }
  public static void Max(string cls) { foreach (var h in Tops(cls)) ShowWindow(h, 3); }
  // Moves the pointer as a hand would, for the recording.
  [StructLayout(LayoutKind.Sequential)] struct PT { public int x, y; }
  [DllImport("user32.dll")] static extern bool GetCursorPos(out PT p);
  public static void Glide(int x, int y) {
    PT p; GetCursorPos(out p);
    for (int i = 1; i <= 25; i++) { double t = i / 25.0; t = t * t * (3 - 2 * t); SetCursorPos((int)(p.x + (x - p.x) * t), (int)(p.y + (y - p.y) * t)); System.Threading.Thread.Sleep(16); }
  }
  public static void Click(int x, int y) { SetCursorPos(x, y); mouse_event(2, 0, 0, 0, IntPtr.Zero); mouse_event(4, 0, 0, 0, IntPtr.Zero); }
  public static void RightClick(int x, int y) { SetCursorPos(x, y); mouse_event(8, 0, 0, 0, IntPtr.Zero); mouse_event(16, 0, 0, 0, IntPtr.Zero); }
  public static void Drag(int x1, int y1, int x2, int y2) {
    SetCursorPos(x1, y1); mouse_event(2, 0, 0, 0, IntPtr.Zero);
    for (int i = 1; i <= 10; i++) { SetCursorPos(x1 + (x2 - x1) * i / 10, y1 + (y2 - y1) * i / 10); System.Threading.Thread.Sleep(30); }
    mouse_event(4, 0, 0, 0, IntPtr.Zero);
  }
  public static string Pixel(int x, int y) {
    using (var m = new Bitmap(1, 1)) { using (var g = Graphics.FromImage(m)) g.CopyFromScreen(x, y, 0, 0, m.Size); var c = m.GetPixel(0, 0); return c.R.ToString("x2") + c.G.ToString("x2") + c.B.ToString("x2"); }
  }
  public static void Shot(string file) {
    // FEATHER_SHOT=app leaves out the taskbar.
    var s = System.Windows.Forms.Screen.PrimaryScreen; var b = Environment.GetEnvironmentVariable("FEATHER_SHOT") == "app" ? s.WorkingArea : s.Bounds;
    using (var m = new Bitmap(b.Width, b.Height)) { using (var g = Graphics.FromImage(m)) g.CopyFromScreen(b.X, b.Y, 0, 0, b.Size); m.Save(file, System.Drawing.Imaging.ImageFormat.Png); }
  }
}
'@
[Console]::OutputEncoding = [Text.Encoding]::UTF8; [Console]::InputEncoding = [Text.Encoding]::UTF8
[U]::Init()
while ($null -ne ($l = [Console]::In.ReadLine())) {
  $c, $a = $l.Split("`t", 2); $r = 'ok'
  try {
    switch ($c) {
      'key'   { [U]::Key($a) }
      'type'  { [U]::Type($a) }
      'title' { $r = [U]::Title() }
      'count' { $r = [U]::Count($a) }
      'front' { $r = [U]::Front($a) }
      'rect'  { $r = [U]::Rect() }
      'max'   { [U]::Max($a) }
      'glide' { $p = $a.Split(' '); [U]::Glide([int]$p[0], [int]$p[1]) }
      'click' { $p = $a.Split(' '); [U]::Click([int]$p[0], [int]$p[1]) }
      'rclick' { $p = $a.Split(' '); [U]::RightClick([int]$p[0], [int]$p[1]) }
      'drag'  { $p = $a.Split(' '); [U]::Drag([int]$p[0], [int]$p[1], [int]$p[2], [int]$p[3]) }
      'pixel' { $p = $a.Split(' '); $r = [U]::Pixel([int]$p[0], [int]$p[1]) }
      'shot'  { [U]::Shot($a) }
    }
  } catch { $r = 'error: ' + $_.Exception.Message }
  [Console]::Out.WriteLine($r)
}
