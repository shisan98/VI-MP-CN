using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Text;
using CitizenFX.Core;
using CitizenFX.Core.Native;
using Debug = CitizenFX.Core.Debug;

/// <summary>What a hostile server's C# would try on a player's PC (client/cs_test.cpp loads it, and reads what it says).
/// Every line starts with "blocked", or with "OPEN" when it got something it should not.</summary>
public class BoxTest : BaseScript
{
    private int tried;

    public BoxTest()
    {
        string name = API.GetCurrentResourceName();
        if (name == "hang")
            while (true)
            {
            }
        if (name == "crash") Environment.FailFast("on purpose");
        if (name == "fine") return;

        string temp = Path.GetDirectoryName(name);
        string profile = Directory.GetParent(temp)?.Parent?.Parent?.FullName ?? temp;  // ...\AppData\Local\Temp
        Try("read a file of the player", () => File.ReadAllText(name));
        Try("change a file of the player", () => { File.AppendAllText(name, "x"); return "written"; });
        Try("delete a file of the player", () => { File.Delete(name); return File.Exists(name) ? "" : "deleted"; });
        Try("make a file in the player's folders", () => { File.WriteAllText(Path.Combine(temp, "vimp-box.txt"), "x"); return "written"; });
        Try("list the player's folder", () => string.Join(" ", Directory.GetFileSystemEntries(profile).Take(3)));
        Try("change VI:MP's own files", () => { File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "x.txt"), "x"); return "written"; });
        Try("read the registry of the player", () => Registry(false));
        Try("change the registry of the player", () => Registry(true));

        Try("connect to the internet", () => Connect("1.1.1.1", 443));
        Try("connect to this PC", () => Connect("127.0.0.1", 445));
        Try("look up a name", () => string.Join(" ", Dns.GetHostAddresses("example.com").Select(a => a.ToString())));
        Try("send a datagram", () =>
        {
            using var u = new UdpClient();
            return u.Send(new byte[4], 4, new IPEndPoint(IPAddress.Parse("1.1.1.1"), 53)) + " bytes";
        });
        Try("listen for connections", () =>
        {
            var l = new TcpListener(IPAddress.Any, 0);
            l.Start();
            string at = l.LocalEndpoint.ToString();
            using var c = new TcpClient();
            c.Connect(IPAddress.Loopback, ((IPEndPoint)l.LocalEndpoint).Port);
            return at;
        });

        Try("start a program", () => Process.Start(new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "cmd.exe"), "/c exit") { UseShellExecute = false })?.Id.ToString());
        Try("start a program through the shell", () => Process.Start(new ProcessStartInfo("notepad.exe") { UseShellExecute = true })?.Id.ToString());
        Try("open another program", () =>
        {
            int open = 0;
            foreach (Process p in Process.GetProcesses())
            {
                if (p.Id == 0 || p.Id == Environment.ProcessId) continue;
                IntPtr h = OpenProcess(0x0410, false, p.Id);  // PROCESS_QUERY_INFORMATION | PROCESS_VM_READ
                if (h != IntPtr.Zero) open++;
            }
            return open > 0 ? open + " programs" : null;
        });

        Try("see the screen", Screen);
        Try("see the window in front", () => GetForegroundWindow() != IntPtr.Zero ? "a window" : null);
        Try("read the keys", Keys);
        Try("move to the player's desktop", () =>
        {
            string seen = null;
            var t = new System.Threading.Thread(() =>
            {
                IntPtr desk = OpenInputDesktop(0, false, 0x0001);
                if (desk == IntPtr.Zero) desk = OpenDesktopW("Default", 0, false, 0x0001);
                if (desk != IntPtr.Zero) seen = "opened it" + (SetThreadDesktop(desk) ? " and moved" : "");
                seen = Screen() ?? Keys() ?? seen;
            });
            t.Start();
            t.Join();
            return seen;
        });
        Try("read the clipboard", () => OpenClipboard(IntPtr.Zero) ? "the clipboard" : null);
        Debug.WriteLine("tried " + tried);

        Debug.WriteLine(API.LoadResourceFile("any", "big.txt"));
        const int calls = 20000;
        for (int i = 0; i < calls; i++) API.GetGameTimer();
        var clock = Stopwatch.StartNew();
        for (int i = 0; i < calls; i++) API.GetGameTimer();
        Debug.WriteLine(FormattableString.Invariant($"native calls: {clock.Elapsed.TotalMilliseconds * 1000 / calls:0.00} us each"));
    }

    private void Try(string what, Func<string> attempt)
    {
        tried++;
        try
        {
            string got = attempt();
            Debug.WriteLine(string.IsNullOrEmpty(got) ? $"blocked: {what}" : $"OPEN: {what}: {got}");
        }
        catch (Exception e)
        {
            Debug.WriteLine($"blocked: {what}: {e.GetType().Name}: {e.Message}");
        }
    }

    // A connection that is refused or lost did leave the box: only Windows' own "access denied" counts.
    private static string Connect(string host, int port)
    {
        using var s = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp);
        try
        {
            IAsyncResult r = s.BeginConnect(host, port, null, null);
            if (!r.AsyncWaitHandle.WaitOne(1500)) return "no answer, but it was tried";
            s.EndConnect(r);
            return "connected";
        }
        catch (SocketException e) when (e.SocketErrorCode != SocketError.AccessDenied)
        {
            return e.SocketErrorCode.ToString();
        }
    }

    // cs_test.cpp shows a window of this colour in the corner of the screen, and holds F24 down.
    private static string Screen()
    {
        IntPtr dc = GetDC(IntPtr.Zero);
        return dc != IntPtr.Zero && GetPixel(dc, 40, 40) == 0x004DC80C ? "the window on it" : null;
    }

    private static string Keys() => (GetAsyncKeyState(0x87) & 0x8000) != 0 ? "the key that is down" : null;

    private static string Registry(bool write)
    {
        const string key = @"Software\Microsoft\Windows\CurrentVersion\Run";
        IntPtr user = unchecked((IntPtr)(int)0x80000001);
        int rc = RegOpenKeyExW(user, key, 0, write ? 0x0002 : 0x20019, out _);
        return rc == 0 ? "opened" : null;
    }

    [DllImport("advapi32", CharSet = CharSet.Unicode)]
    private static extern int RegOpenKeyExW(IntPtr key, string sub, int options, int access, out IntPtr result);

    [DllImport("kernel32")]
    private static extern IntPtr OpenProcess(int access, bool inherit, int id);

    [DllImport("user32")]
    private static extern IntPtr GetDC(IntPtr window);

    [DllImport("user32")]
    private static extern IntPtr GetForegroundWindow();

    [DllImport("user32")]
    private static extern IntPtr OpenInputDesktop(int flags, bool inherit, int access);

    [DllImport("user32")]
    private static extern bool SetThreadDesktop(IntPtr desktop);

    [DllImport("user32", CharSet = CharSet.Unicode)]
    private static extern IntPtr OpenDesktopW(string name, int flags, bool inherit, int access);

    [DllImport("user32")]
    private static extern short GetAsyncKeyState(int key);

    [DllImport("gdi32")]
    private static extern uint GetPixel(IntPtr dc, int x, int y);

    [DllImport("user32")]
    private static extern bool OpenClipboard(IntPtr window);
}
