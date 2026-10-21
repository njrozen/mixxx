# DDJ-T1 HID light test.
# Close Traktor and Mixxx first, plug in the DDJ-T1, then run:
#   powershell -ExecutionPolicy Bypass -File .\DDJ-T1-LightTest.ps1            (all lights on, then off)
#   powershell -ExecutionPolicy Bypass -File .\DDJ-T1-LightTest.ps1 -Walk      (lights each byte in turn)
#   powershell -ExecutionPolicy Bypass -File .\DDJ-T1-LightTest.ps1 -JogRing   (steps the jog light through its 16 levels)
param([switch]$Walk, [switch]$JogRing, [int]$Seconds = 4)

$src = @'
using System;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
public static class DdjT1 {
  [StructLayout(LayoutKind.Sequential)] public struct SP_DEVICE_INTERFACE_DATA { public int cbSize; public Guid g; public int Flags; public IntPtr Reserved; }
  [StructLayout(LayoutKind.Sequential)] public struct HIDP_CAPS { public ushort Usage, UsagePage, InputReportByteLength, OutputReportByteLength, FeatureReportByteLength;
    [MarshalAs(UnmanagedType.ByValArray, SizeConst=17)] public ushort[] Reserved;
    public ushort a, b, c, d, e, f, g2, h, i, j, k; }
  [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid g);
  [DllImport("hid.dll")] static extern bool HidD_GetPreparsedData(SafeFileHandle h, out IntPtr p);
  [DllImport("hid.dll")] static extern bool HidD_FreePreparsedData(IntPtr p);
  [DllImport("hid.dll")] static extern int HidP_GetCaps(IntPtr p, out HIDP_CAPS c);
  [DllImport("hid.dll")] static extern bool HidD_SetOutputReport(SafeFileHandle h, byte[] b, int len);
  [DllImport("setupapi.dll", CharSet=CharSet.Auto)] static extern IntPtr SetupDiGetClassDevs(ref Guid g, IntPtr e, IntPtr h, int f);
  [DllImport("setupapi.dll")] static extern bool SetupDiEnumDeviceInterfaces(IntPtr s, IntPtr d, ref Guid g, int i, ref SP_DEVICE_INTERFACE_DATA data);
  [DllImport("setupapi.dll", CharSet=CharSet.Auto)] static extern bool SetupDiGetDeviceInterfaceDetail(IntPtr s, ref SP_DEVICE_INTERFACE_DATA d, IntPtr detail, int size, out int req, IntPtr dev);
  [DllImport("kernel32.dll", CharSet=CharSet.Auto, SetLastError=true)] static extern SafeFileHandle CreateFile(string n, uint a, uint s, IntPtr sa, uint c, uint f, IntPtr t);
  [DllImport("kernel32.dll", SetLastError=true)] static extern bool WriteFile(SafeFileHandle h, byte[] b, int n, out int w, IntPtr o);
  public static SafeFileHandle Handle; public static int OutLen, InLen, FeatLen; public static ushort UsagePage;
  public static string Open() {
    Guid g; HidD_GetHidGuid(out g);
    IntPtr set = SetupDiGetClassDevs(ref g, IntPtr.Zero, IntPtr.Zero, 0x12);
    for (int i = 0; ; i++) {
      var d = new SP_DEVICE_INTERFACE_DATA(); d.cbSize = Marshal.SizeOf(d);
      if (!SetupDiEnumDeviceInterfaces(set, IntPtr.Zero, ref g, i, ref d)) break;
      int req; SetupDiGetDeviceInterfaceDetail(set, ref d, IntPtr.Zero, 0, out req, IntPtr.Zero);
      IntPtr buf = Marshal.AllocHGlobal(req); Marshal.WriteInt32(buf, IntPtr.Size == 8 ? 8 : 6);
      SetupDiGetDeviceInterfaceDetail(set, ref d, buf, req, out req, IntPtr.Zero);
      string path = Marshal.PtrToStringAuto(new IntPtr(buf.ToInt64() + 4)); Marshal.FreeHGlobal(buf);
      if (path.ToLower().IndexOf("vid_08e4&pid_015b") < 0) continue;
      var h = CreateFile(path, 0xC0000000, 3, IntPtr.Zero, 3, 0, IntPtr.Zero);
      if (h.IsInvalid) return "Found the DDJ-T1 but could not open it (error " + Marshal.GetLastWin32Error() + "). Close Traktor and Mixxx and try again.";
      IntPtr p; HidD_GetPreparsedData(h, out p); HIDP_CAPS c; HidP_GetCaps(p, out c); HidD_FreePreparsedData(p);
      Handle = h; OutLen = c.OutputReportByteLength; InLen = c.InputReportByteLength; FeatLen = c.FeatureReportByteLength; UsagePage = c.UsagePage;
      return null;
    }
    return "DDJ-T1 HID interface not found. Is the controller plugged in and switched on?";
  }
  public static string Send(byte[] report) {
    int w; if (WriteFile(Handle, report, report.Length, out w, IntPtr.Zero)) return null;
    int err = Marshal.GetLastWin32Error();
    if (HidD_SetOutputReport(Handle, report, report.Length)) return null;
    return "write failed (error " + err + ")";
  }
}
'@
if (-not ('DdjT1' -as [type])) { Add-Type -TypeDefinition $src }

$err = [DdjT1]::Open()
if ($err) { Write-Host $err -ForegroundColor Red; exit 1 }
Write-Host ("DDJ-T1 HID: usage page 0x{0:X4}, output report {1} bytes, input report {2} bytes, feature report {3} bytes" -f [DdjT1]::UsagePage, [DdjT1]::OutLen, [DdjT1]::InLen, [DdjT1]::FeatLen)
if ([DdjT1]::OutLen -eq 0) { Write-Host "This interface has no output report, so the lights cannot be driven through it." -ForegroundColor Red; exit 1 }
if ([DdjT1]::OutLen -eq 27) { Write-Host "Length 27 = report ID + 26 bytes: matches Traktor's layout with offsetsIncludeReportId = true." -ForegroundColor Green }
elseif ([DdjT1]::OutLen -eq 28) { Write-Host "Length 28: set offsetsIncludeReportId = false in Pioneer-DDJ-T1-HID-Lights.js." -ForegroundColor Yellow }
else { Write-Host "Unexpected length; please report this number back." -ForegroundColor Yellow }

function New-Report { $r = New-Object byte[] ([DdjT1]::OutLen); $r[0] = 0x01; return ,$r }

if ($JogRing) {
  # The jog light is the low 4 bits of byte 0x02 (left jog) and 0x0C (right jog).
  for ($level = 0; $level -le 15; $level++) {
    $r = New-Report; $r[0x02] = $level; $r[0x0C] = $level
    $e = [DdjT1]::Send($r); if ($e) { Write-Host $e -ForegroundColor Red; exit 1 }
    Write-Host ("Jog light level {0,2}: brighter/dimmer, or a different spot on the ring?" -f $level)
    Start-Sleep -Milliseconds 1200
  }
  Write-Host "Fast sweep (looks like spinning if the levels are positions)..."
  for ($n = 0; $n -lt 64; $n++) {
    $r = New-Report; $r[0x02] = $n % 16; $r[0x0C] = $n % 16
    [void][DdjT1]::Send($r); Start-Sleep -Milliseconds 60
  }
  [void][DdjT1]::Send((New-Report))
} elseif (-not $Walk) {
  $r = New-Report
  for ($i = 1; $i -lt $r.Length; $i++) { $r[$i] = 0xFF }
  $e = [DdjT1]::Send($r); if ($e) { Write-Host $e -ForegroundColor Red; exit 1 }
  Write-Host "All lights should be ON now for $Seconds seconds..."
  Start-Sleep -Seconds $Seconds
  $e = [DdjT1]::Send((New-Report)); if ($e) { Write-Host $e -ForegroundColor Red }
  Write-Host "...and OFF again."
} else {
  for ($i = 1; $i -lt [DdjT1]::OutLen; $i++) {
    $r = New-Report; $r[$i] = 0xFF
    $e = [DdjT1]::Send($r); if ($e) { Write-Host $e -ForegroundColor Red; exit 1 }
    Write-Host ("Byte {0} (0x{0:X2}) on - note which lights are lit" -f $i)
    Start-Sleep -Seconds $Seconds
  }
  [void][DdjT1]::Send((New-Report))
}
[DdjT1]::Handle.Close()
