param([string]$DllPath, [string]$AppDir)
$ErrorActionPreference = 'Continue'

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public class PSInject {
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern IntPtr OpenProcess(int a, bool i, uint pid);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern IntPtr VirtualAllocEx(IntPtr p, IntPtr a, UIntPtr s, uint t, uint pr);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern bool WriteProcessMemory(IntPtr p, IntPtr b, byte[] buf, UIntPtr s, IntPtr w);
  [DllImport("kernel32.dll", CharSet=CharSet.Ansi, SetLastError=true)]
  public static extern IntPtr GetProcAddress(IntPtr m, string n);
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode)]
  public static extern IntPtr GetModuleHandleW(string n);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern IntPtr CreateRemoteThread(IntPtr p, IntPtr at, UIntPtr st, IntPtr sa, IntPtr pa, uint f, IntPtr tid);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern uint WaitForSingleObject(IntPtr h, uint ms);
  [DllImport("kernel32.dll", SetLastError=true)]
  public static extern bool GetExitCodeThread(IntPtr h, out uint c);
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern IntPtr LoadLibraryW(string p);
  [DllImport("kernel32.dll")]
  public static extern bool FreeLibrary(IntPtr h);
  [DllImport("kernel32.dll")]
  public static extern bool CloseHandle(IntPtr h);
}
'@

function Remote-Call([IntPtr]$proc, [IntPtr]$addr, [byte[]]$bytes) {
  $mem = [PSInject]::VirtualAllocEx($proc, [IntPtr]::Zero, [UIntPtr][uint64][Math]::Max($bytes.Length, 1), 0x1000, 0x4)
  if ($mem -eq [IntPtr]::Zero) { return 0 }
  [PSInject]::WriteProcessMemory($proc, $mem, $bytes, [UIntPtr][uint64]$bytes.Length, [IntPtr]::Zero) | Out-Null
  $th = [PSInject]::CreateRemoteThread($proc, [IntPtr]::Zero, [UIntPtr]::Zero, $addr, $mem, 0, [IntPtr]::Zero)
  if ($th -eq [IntPtr]::Zero) { return 0 }
  [PSInject]::WaitForSingleObject($th, 10000) | Out-Null
  $code = [uint32]0
  [PSInject]::GetExitCodeThread($th, [ref]$code) | Out-Null
  [PSInject]::CloseHandle($th) | Out-Null
  return $code
}

$targets = Get-Process | Where-Object { $_.ProcessName -match 'Polytoria|Roblox' }
if (-not $targets) { Write-Output 'No running clients found.'; exit }

$localCopy = [PSInject]::LoadLibraryW($DllPath)
$attached = 0
foreach ($t in $targets) {
  $hasDll = $false
  try { $hasDll = ($t.Modules | Where-Object { $_.ModuleName -eq 'Polysploitlib.dll' }) -ne $null } catch { }
  if ($hasDll) { Write-Output ("PID " + $t.Id + " already attached"); continue }

  $proc = [PSInject]::OpenProcess(0x1F0FFF, $false, [uint32]$t.Id)
  if ($proc -eq [IntPtr]::Zero) { Write-Output ("PID " + $t.Id + " OpenProcess failed"); continue }

  $bytes = [Text.Encoding]::Unicode.GetBytes($DllPath + [char]0)
  $code = Remote-Call $proc ([PSInject]::GetProcAddress([PSInject]::GetModuleHandleW("kernel32.dll"), "LoadLibraryW")) $bytes
  if ($code -eq 0) { Write-Output ("PID " + $t.Id + " injection failed"); [PSInject]::CloseHandle($proc) | Out-Null; continue }

  # SetAppDir so the in-game menu can find Luau.Compiler.dll
  try {
    $t.Refresh()
    $mod = $t.Modules | Where-Object { $_.ModuleName -eq 'Polysploitlib.dll' } | Select-Object -First 1
    if ($mod) {
      $exp = [PSInject]::GetProcAddress($localCopy, "SetAppDir")
      if ($exp -ne [IntPtr]::Zero) {
        $rva = $exp.ToInt64() - $localCopy.ToInt64()
        $remote = [IntPtr]::Add([IntPtr]$mod.BaseAddress.ToInt64(), $rva)
        $dirBytes = [Text.Encoding]::Unicode.GetBytes($AppDir + [char]0)
        $null = Remote-Call $proc $remote $dirBytes
      }
    }
  } catch { }

  [PSInject]::CloseHandle($proc) | Out-Null
  Write-Output ("PID " + $t.Id + " attached")
  $attached++
}
if ($localCopy -ne [IntPtr]::Zero) { [void][PSInject]::FreeLibrary($localCopy) }
Write-Output ("Attached to " + $attached + " client(s).")
