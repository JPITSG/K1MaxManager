// SPDX-License-Identifier: GPL-2.0-or-later
// Windows K1 Max raw-HID radio diagnostic and version-locked updater.
// Build/run with radio-update.ps1. Protocol evidence: docs/radio-updater.md.
using System;
using System.IO;
using System.Text;
using System.Threading;
using System.Runtime.InteropServices;
using System.ComponentModel;
using System.Collections.Generic;
using System.Security.Cryptography;
using System.Diagnostics;
using Microsoft.Win32.SafeHandles;
class KeychronRadioUpdate {
 const string ReviewedVersion = "0.3.1";
 const string ReviewedSha256 = "af241cc6cec188fc3cd4654143c0215a7221191c2086a940b8e13ba6d6e62e5d";
 [StructLayout(LayoutKind.Sequential)] struct IFace { public int size; public Guid guid; public int flags; public IntPtr reserved; }
 [DllImport("hid.dll")] static extern void HidD_GetHidGuid(out Guid guid);
 [DllImport("hid.dll")] static extern bool HidD_FlushQueue(SafeFileHandle h);
 [DllImport("setupapi.dll", SetLastError=true)] static extern IntPtr SetupDiGetClassDevsW(ref Guid g, IntPtr e, IntPtr hwnd, int flags);
 [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiEnumDeviceInterfaces(IntPtr s, IntPtr d, ref Guid g, int i, ref IFace f);
 [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiGetDeviceInterfaceDetailW(IntPtr s, ref IFace f, IntPtr b, int n, out int needed, IntPtr d);
 [DllImport("setupapi.dll")] static extern bool SetupDiDestroyDeviceInfoList(IntPtr s);
 [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] static extern SafeFileHandle CreateFile(string p, uint access, uint share, IntPtr sa, uint mode, uint flags, IntPtr template);
 [DllImport("kernel32.dll", SetLastError=true)] static extern bool CancelIoEx(SafeFileHandle f, IntPtr overlapped);
 static SafeFileHandle handle; static FileStream stream; static byte sequence=0;
 static bool quiet=false; static StreamWriter trace;
 static bool maintenanceOwned;
 static void Log(string s) { string line=DateTime.UtcNow.ToString("HH:mm:ss.fff")+" "+s; if(trace!=null) { trace.WriteLine(line); trace.Flush(); } if(!quiet)Console.WriteLine(line); }
 static string Hex(byte[] b) { return BitConverter.ToString(b).Replace("-"," "); }
 static void Open() {
   Guid guid; HidD_GetHidGuid(out guid); IntPtr set=SetupDiGetClassDevsW(ref guid,IntPtr.Zero,IntPtr.Zero,18);
   var paths=new List<string>();
   try { for(int i=0;;i++) { IFace f=new IFace(); f.size=Marshal.SizeOf(f); if(!SetupDiEnumDeviceInterfaces(set,IntPtr.Zero,ref guid,i,ref f)) break;
     int need; SetupDiGetDeviceInterfaceDetailW(set,ref f,IntPtr.Zero,0,out need,IntPtr.Zero); IntPtr b=Marshal.AllocHGlobal(need);
     try { Marshal.WriteInt32(b,IntPtr.Size==8?8:6); if(!SetupDiGetDeviceInterfaceDetailW(set,ref f,b,need,out need,IntPtr.Zero)) throw new Win32Exception();
       string p=Marshal.PtrToStringUni(IntPtr.Add(b,4)); if(p.ToLowerInvariant().Contains("vid_3434&pid_0a10&mi_01")) paths.Add(p);
     } finally { Marshal.FreeHGlobal(b); }
   }} finally { SetupDiDestroyDeviceInfoList(set); }
   if(paths.Count!=1) throw new Exception("Expected exactly one K1 Max raw HID interface; found "+paths.Count);
   Log("Opening "+paths[0]); handle=CreateFile(paths[0],0xC0000000,3,IntPtr.Zero,3,0x40000000,IntPtr.Zero);
   if(handle.IsInvalid) throw new Win32Exception(); stream=new FileStream(handle,FileAccess.ReadWrite,33,true); HidD_FlushQueue(handle);
 }
 static void Send(byte[] raw) { byte[] report=new byte[33]; Array.Copy(raw,0,report,1,raw.Length); Log("TX "+Hex(report)); stream.Write(report,0,33); stream.Flush(); }
 static byte[] Read(int timeout) {
   // Callers pass a remaining time. If their deadline passes between their
   // check and this call it is negative: -1 would wait forever, less throws.
   if(timeout<0)timeout=0;
   byte[] b=new byte[33]; var ar=stream.BeginRead(b,0,b.Length,null,null);
   if(!ar.AsyncWaitHandle.WaitOne(timeout)) { CancelIoEx(handle,IntPtr.Zero); try { stream.EndRead(ar); } catch(IOException) {} catch(OperationCanceledException) {} return null; }
   int n=stream.EndRead(ar); Array.Resize(ref b,n);
   if(n>=10 && b[1]==3 && b[2]==0xAA && b[3]==0x57 && b[9]==0x6D)Log("RX 0x6D (radio identity omitted)");
   else Log("RX "+Hex(b));
   return b;
 }
 static void Command(byte[] payload, bool ack, bool retry=false) {
   if(payload.Length>25)throw new ArgumentException("Command too large for raw HID");
   if(!retry) { sequence++; if(sequence==0)sequence=1; } byte[] b=new byte[32]; b[0]=0xAA; b[1]=(byte)(ack?0x56:0x55); b[2]=(byte)(payload.Length+2); b[3]=(byte)~b[2]; b[4]=sequence; Array.Copy(payload,0,b,5,payload.Length);
   int sum=0; foreach(byte v in payload)sum+=v; b[5+payload.Length]=(byte)sum; b[6+payload.Length]=(byte)(sum>>8); Send(b);
 }

 static byte[] Reply(byte command, int timeout) {
   var timer=Stopwatch.StartNew();
   while(timer.ElapsedMilliseconds<timeout) {
     var b=Read((int)(timeout-timer.ElapsedMilliseconds));
     if(b==null)break;
     if(b.Length==33 && b[0]==0 && b[1]==3 && b[2]==0xAA && b[3]==0x57 && b[4]==(byte)~b[5] && b[7]==0xA3 && b[9]==command) {
       if(b[10]!=0)throw new Exception("Radio command "+command.ToString("X2")+" status "+b[10].ToString("X2"));
       return b;
     }
     Log("Ignoring unrelated report");
   }
   throw new TimeoutException("No reply to radio command "+command.ToString("X2"));
 }
 // Older keyboard builds drop READY after 0x62. Wake-pulse settling can then
 // outlast the radio's awake window. The existing factory CS setter lets a
 // retry hold CS low before clocking; the subsequent SPI transaction releases
 // it. Explicit cleanup also releases it if the exchange fails. This does not
 // enter factory IO-test mode or change persistent settings.
 static void RadioChipSelect(bool high) {
   byte[] b=new byte[32]; b[0]=0xAB; b[1]=4; b[2]=0xA2; b[3]=(byte)(high?1:0);
   b[30]=(byte)(b[1]+b[2]+b[3]); Send(b);
 }
 // Only idempotent preflight queries/mode setup use this bounded recovery.
 // Data retains same-index retries; activation is never retried here.
 static byte[] Exchange(byte[] payload, bool ack) {
   for(int attempt=0;attempt<3;attempt++) {
     try {
       if(attempt>0) { Log("Pre-waking radio through keyboard CS for "+payload[0].ToString("X2")); RadioChipSelect(false); Thread.Sleep(40); }
       Command(payload,ack); return Reply(payload[0],1800);
     } catch(TimeoutException) { if(attempt==2)throw; Log("Preflight timed out; retrying "+payload[0].ToString("X2")); }
     finally { if(attempt>0)RadioChipSelect(true); }
     // Retry inside the MCU's three-second wake-pulse throttle, avoiding
     // another 300 ms settling delay after the explicit CS wake.
     Thread.Sleep(100);
   }
   throw new Exception("Unreachable");
 }
 static string Version() {
   var b=Exchange(new byte[]{0x60},false);
   if(Encoding.ASCII.GetString(b,11,7)!="KCH_KB1")throw new Exception("Unexpected radio model");
   string version=Encoding.ASCII.GetString(b,23,5);
   if(b[4]>25) { var next=Read(1500); if(next==null || next.Length!=33 || next[0]!=0 || next[1]!=3)throw new Exception("Missing version continuation"); }
   Log("Running radio version "+version); return version;
 }
 // Same read-only 0x6D observer as k1_bridge_check_ble. Only the Windows
 // Bluetooth client generates challenges. The USB side never sends them.
 static bool MatchBleValue(byte[] report, byte[] expected) {
   if(report[4]!=24 || report[11]!=20)throw new Exception("Invalid 0x6D radio reply length");
   for(int i=0;i<20;i++)if(report[12+i]!=expected[i])return false;
   return true;
 }
 static bool CheckBleValue(byte[] expected) {
   if(maintenanceOwned || expected.Length!=20)throw new Exception("Bluetooth test unavailable");
   for(int attempt=0;attempt<3;attempt++) {
     if(attempt>0)Thread.Sleep(60);
     Command(new byte[]{0x6D},false);
     try { if(MatchBleValue(Reply(0x6D,600),expected))return true; }
     catch(TimeoutException) {}
   }
   return false;
 }
 static void CheckDfuProtocol() {
   // This read-only query can lose its reply on the bridge. Retry without
   // manipulating CS between attempts; always require the actual response.
   for(int attempt=0;attempt<12;attempt++) {
     Command(new byte[]{0x61},false);
     try {
       var info=Reply(0x61,750);
       if(info[11]!=1 || info[12]!=1 || info[13]!=1)throw new Exception("Unsupported radio DFU protocol");
       return;
     } catch(TimeoutException) {
       if(attempt==11)throw;
       Log("Retrying read-only DFU protocol query"); Thread.Sleep(50);
     }
   }
 }
 static void RequireBluetoothMode() {
   byte[] request=new byte[32]; request[0]=0xAB; request[1]=5; request[30]=5;
   Send(request); var timer=Stopwatch.StartNew();
   while(timer.ElapsedMilliseconds<1800) {
     var b=Read((int)(1800-timer.ElapsedMilliseconds));
     if(b==null)break;
     if(b.Length!=33 || b[0]!=0 || b[1]!=0xAB || b[2]!=5)continue;
     int sum=0; for(int i=2;i<30;i++)sum+=b[i];
     if(b[31]!=(byte)sum || b[32]!=(byte)(sum>>8))continue;
     if(b[3]!=2)throw new Exception("Set the keyboard mode switch to BT and leave USB connected before updating the radio (current transport "+b[3]+").");
     if(b[4]!=0)throw new Exception("The keyboard does not detect USB power.");
     Log("Confirmed Bluetooth mode with USB power"); return;
   }
   throw new Exception("Cannot confirm keyboard transport; no radio update was started.");
 }
 static byte[] DiagnosticCommand(byte op, params byte[] args) {
   if(args.Length>25)throw new ArgumentException("Diagnostic arguments too long");
   byte[] request=new byte[32];request[0]=0xAB;request[1]=10;request[2]=op;
   Array.Copy(args,0,request,3,args.Length);
   int sum=0;for(int i=1;i<29;i++)sum+=request[i];request[30]=(byte)sum;request[31]=(byte)(sum>>8);
   Send(request);var timer=Stopwatch.StartNew();
   while(timer.ElapsedMilliseconds<1500) {
     var b=Read((int)(1500-timer.ElapsedMilliseconds));if(b==null)break;
     if(b.Length!=33 || b[0]!=0 || b[1]!=0xAB || b[2]!=10 || b[3]!=op)continue;
     sum=0;for(int i=2;i<30;i++)sum+=b[i];
     if(b[31]!=(byte)sum || b[32]!=(byte)(sum>>8))continue;
     return b;
   }
   throw new Exception("No radio diagnostic reply; install the keyboard build with diagnostic protocol 1.");
 }
 static byte[] DiagnosticStatus() {
   var b=DiagnosticCommand(0);
   if(b[4]<1 || b[4]>2)throw new Exception("Unsupported radio diagnostic protocol");
   Log("Radio bridge: READY="+b[5]+", phase="+b[6]+", attempts="+b[7]+", queued="+b[8]+", wake="+b[9]+", INT="+b[10]+
       ", last command="+b[11].ToString("X2")+", sequence="+b[12]+", captures="+b[13]+
       ", sent="+BitConverter.ToUInt32(b,14)+", reads="+BitConverter.ToUInt32(b,18)+", READY timeouts="+BitConverter.ToUInt32(b,22)+
       (b[4]>=2 ? ", maintenance="+b[26]+", OTA="+b[27] : ""));
   if(b[4]==2 && b[28]=='B' && (b[29]=='A' || b[29]=='B'))Log("Running keyboard slot "+(char)b[29]);
   return b;
 }
 static void EnterMaintenance() {
   var status=DiagnosticStatus();
   if(status[4]!=2)throw new Exception("Install the keyboard firmware with maintenance protocol 2 before updating the radio.");
   maintenanceOwned=true; // Cleanup also covers a lost entry acknowledgement.
   DiagnosticCommand(4,Encoding.ASCII.GetBytes("UPDATE"));
   Thread.Sleep(1000);
   status=DiagnosticStatus();
   if(status[26]!=1 || status[5]!=0 || status[6]!=0 || status[8]!=0)throw new Exception("Radio maintenance mode did not take ownership.");
   Log("Exclusive radio update mode active; pairings and keyboard settings are preserved");
 }
 static void ExitMaintenance() {
   DiagnosticCommand(5,Encoding.ASCII.GetBytes("RESUME"));
   maintenanceOwned=false;
   Log("Radio update mode ended; normal configuration and Bluetooth power saving will resume");
 }
 static void Diagnose() {
   DiagnosticStatus();DiagnosticCommand(1,1);
   try {
     Command(new byte[]{0x61},false);
     try { Reply(0x61,1000); } catch(TimeoutException e) { Log(e.Message); }
     var status=DiagnosticStatus();
     for(byte frame=0;frame<status[13];frame++) {
       var bytes=new List<byte>();
       for(byte offset=0;offset<68;offset+=24) {
         var b=DiagnosticCommand(2,frame,offset);
         if(b[4]!=frame || b[5]!=offset || b[6]>24)throw new Exception("Invalid diagnostic frame fragment");
         for(int i=0;i<b[6];i++)bytes.Add(b[7+i]);
         if(b[6]<24)break;
       }
       Log("Captured SPI read "+frame+": "+Hex(bytes.ToArray()));
     }
   } finally { DiagnosticCommand(1,0); }
 }
 static uint Crc(uint crc, byte[] b, int start, int n) {
   for(int i=start;i<start+n;i++) { crc^=b[i]; for(int j=0;j<8;j++)crc=(crc>>1)^((crc&1)!=0?0xEDB88320U:0U); } return crc;
 }
 static bool AcceptBlockReply(byte[] b, byte index, uint expected, uint previous, int offset) {
   uint remote=BitConverter.ToUInt32(b,12);
   if(b[11]==index) {
     if(remote!=expected)throw new Exception("Running CRC differs at "+offset+": device "+remote.ToString("X8")+", expected "+expected.ToString("X8"));
     return true;
   }
   // The SPI bridge can read the last ACK twice. Ignore only the exact
   // previous index AND CRC, never advance for it or relax current CRC checks.
   if(offset>0 && b[11]==unchecked((byte)(index-1)) && remote==previous)return false;
   throw new Exception("Unexpected block index at "+offset+": device "+b[11]+", expected "+index);
 }
 static void BlockReply(byte index, uint expected, uint previous, int offset) {
   var timer=Stopwatch.StartNew();
   while(timer.ElapsedMilliseconds<1800) {
     var b=Reply(0x64,(int)(1800-timer.ElapsedMilliseconds));
     if(AcceptBlockReply(b,index,expected,previous,offset))return;
     Log("Ignoring duplicate previous-block ACK at "+offset);
   }
   throw new TimeoutException("No current block ACK at "+offset);
 }
 static void Flash(string path) {
   byte[] fw=File.ReadAllBytes(path);
   string hash; using(var sha=SHA256.Create())hash=BitConverter.ToString(sha.ComputeHash(fw)).Replace("-","").ToLowerInvariant();
   if(hash!=ReviewedSha256)throw new Exception("Not the reviewed custom "+ReviewedVersion+" image: "+hash);
   if(fw.Length%16!=4 || BitConverter.ToUInt32(fw,24)!=fw.Length || Crc(0xFFFFFFFFU,fw,0,fw.Length)!=0)throw new Exception("Invalid image length/alignment/CRC");
   foreach(int offset in new int[]{0x16BAC,0x16E34,0x16EF9})if(Encoding.ASCII.GetString(fw,offset,5)!=ReviewedVersion)throw new Exception("Wrong embedded version");
   Log("Validated image: "+fw.Length+" bytes, SHA256 "+hash);
   Exchange(new byte[]{0x62,0},false); // Select unencrypted image, vendor protocol.
   Exchange(new byte[]{0x63,1},true); // Enter DFU with explicit indexed transfers.
   uint crc=0xFFFFFFFFU; int block=0;
   for(int offset=0;offset<fw.Length;) {
     int n=Math.Min(16,fw.Length-offset); byte index=unchecked((byte)(block+1));
     byte[] payload=new byte[n+3]; payload[0]=0x64; payload[2]=index; Array.Copy(fw,offset,payload,3,n);
     uint expected=Crc(crc,fw,offset,n); bool accepted=false;
     quiet=true;
     for(int attempt=0;attempt<8;attempt++) {
       payload[1]=(byte)(attempt==0?0:1); Command(payload,true,attempt!=0);
       try { BlockReply(index,expected,crc,offset);
         accepted=true; break;
       } catch(TimeoutException) { quiet=false; Log("Retrying block at "+offset); quiet=true; }
     }
     quiet=false;
     if(!accepted)throw new Exception("Block not acknowledged at "+offset+"; activation was not requested");
     crc=expected;offset+=n;block++;
     if(block%256==0 || offset==fw.Length)Log("Verified "+offset+"/"+fw.Length+" bytes; running CRC "+crc.ToString("X8"));
     // Give the radio/USB bridge time to retire the acknowledged transaction
     // before presenting the next block. This affects update speed only.
     Thread.Sleep(2);
   }
   byte[] verify=new byte[9]; verify[0]=0x65; // Unencrypted CRC including trailer is zero.
   Command(verify,false); var v=Reply(0x65,3000);
   if(v[11]!=0)throw new Exception("Final verification rejected: "+v[11].ToString("X2"));
   Log("Radio accepted final CRC and image identity");
   Command(new byte[]{0x66},false); Reply(0x66,3000);
   Log("Radio acknowledged activation; checking running version after reboot"); Thread.Sleep(3200);
   for(int attempt=0;attempt<3;attempt++) {
     string version=""; try { version=Version(); } catch(TimeoutException) { Log("Radio not ready yet; retrying version query"); } if(version==ReviewedVersion) { Log("SUCCESS: running radio independently reports "+ReviewedVersion); return; }
     Thread.Sleep(3200);
   }
   throw new Exception("Activation did not produce running version "+ReviewedVersion);
 }
 static int Main(string[] args) { try {
   if(args.Length==1 && args[0]=="--self-test") {
     var check=Encoding.ASCII.GetBytes("123456789");
     if(Crc(0xFFFFFFFFU,check,0,check.Length)!=0x340BC6D9U)throw new Exception("CRC known-vector failure");
     uint crc=Crc(0xFFFFFFFFU,check,0,4);
     if(Crc(crc,check,4,5)!=0x340BC6D9U)throw new Exception("CRC continuation failure");
     var withTrailer=new byte[check.Length+4]; Array.Copy(check,withTrailer,check.Length);
     Array.Copy(BitConverter.GetBytes(0x340BC6D9U),0,withTrailer,check.Length,4);
     if(Crc(0xFFFFFFFFU,withTrailer,0,withTrailer.Length)!=0)throw new Exception("CRC trailer failure");
     var reply=new byte[33]; reply[11]=255;
     Array.Copy(BitConverter.GetBytes(0x11223344U),0,reply,12,4);
     if(AcceptBlockReply(reply,0,0x55667788U,0x11223344U,4096))throw new Exception("Duplicate ACK accepted at index wrap");
     reply[11]=0; Array.Copy(BitConverter.GetBytes(0x55667788U),0,reply,12,4);
     if(!AcceptBlockReply(reply,0,0x55667788U,0x11223344U,4096))throw new Exception("Current ACK rejected at index wrap");
     for(int test=0;test<3;test++) {
       reply[11]=(byte)(test==0?0:255); Array.Copy(BitConverter.GetBytes(test==2?0x11223344U:0xDEADBEEFU),0,reply,12,4);
       bool rejected=false; try { AcceptBlockReply(reply,0,0x55667788U,0x11223344U,test==2?0:4096); } catch(Exception) { rejected=true; }
       if(!rejected)throw new Exception("Invalid block ACK was not rejected");
     }
     var sample=new byte[20];reply[4]=24;reply[11]=20;
     for(int i=0;i<20;i++)reply[12+i]=sample[i]=(byte)i;
     if(!MatchBleValue(reply,sample))throw new Exception("Bluetooth readback rejected");
     reply[31]^=1;
     if(MatchBleValue(reply,sample))throw new Exception("Stale Bluetooth readback accepted");
     Console.WriteLine("CRC, block-ACK and Bluetooth readback self-tests passed; no device opened."); return 0;
   }
   bool diagnostic=args.Length==1 && args[0]=="--diagnostic";
   bool status=args.Length==1 && args[0]=="--status";
   bool reset=args.Length==1 && args[0]=="--reset-radio";
   if(args.Length!=0 && !diagnostic && !status && !reset && (args.Length!=2 || args[0]!="--flash"))throw new Exception("Usage: KeychronRadioUpdate.exe [--flash firmware.bin | --status | --diagnostic | --reset-radio]");
   trace=new StreamWriter("radio-update-"+DateTime.UtcNow.ToString("yyyyMMdd-HHmmss")+".log");
   Open(); Send(new byte[]{0xA0}); var protocol=Read(1200);
   if(protocol==null || protocol[1]!=0xA0 || protocol[2]!=2)throw new Exception("Unsupported keyboard bridge protocol");
   // Inspect the MCU even when the radio is hung: do not enqueue SPI traffic.
   if(status) { DiagnosticStatus();return 0; }
   if(diagnostic) { Diagnose();return 0; }
   if(reset) {
     DiagnosticStatus();DiagnosticCommand(3,Encoding.ASCII.GetBytes("RESET"));
     Log("Radio hardware reset requested; stored pairings were not erased");Thread.Sleep(3200);
     Version();return 0;
   }
   if(args.Length!=0) { RequireBluetoothMode(); EnterMaintenance(); }
   Version();
   if(args.Length==0)return 0;
   if(args.Length!=2 || args[0]!="--flash")throw new Exception("Usage: KeychronRadioUpdate.exe [--flash firmware.bin]");
   CheckDfuProtocol();
   Flash(args[1]);
   ExitMaintenance();
   return 0;
 } catch(Exception e) { Console.Error.WriteLine(e); if(trace!=null)trace.WriteLine(e);return 1; } finally {
   if(maintenanceOwned)try { quiet=false; ExitMaintenance(); } catch(Exception e) { Console.Error.WriteLine("Maintenance cleanup failed; the keyboard restores normal operation after 60 seconds without updater commands or when USB is unplugged: "+e.Message); }
   if(stream!=null)stream.Dispose();if(trace!=null)trace.Dispose();
 } }
}
