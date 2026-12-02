# restage_arsc.cs → compiled in-memory; rewrites the staged APK so resources.arsc is STORED
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.IO.Compression;
public static class ArscRestage {
    public static void Run(string inPath, string outPath) {
        if (File.Exists(outPath)) File.Delete(outPath);
        using (var src = ZipFile.OpenRead(inPath)) {
            using (var dst = ZipFile.Open(outPath, ZipArchiveMode.Create)) {
                int stored = 0, deflated = 0;
                foreach (var e in src.Entries) {
                    if (string.IsNullOrEmpty(e.Name)) continue;
                    var isArsc = e.Name.StartsWith("resources") && e.Name.EndsWith(".arsc");
                    var ni = dst.CreateEntry(e.FullName);
                    if (isArsc) {
                        ni.CompressionMethod = CompressionMethod.None;   // stored/uncompressed
                        stored++;
                    } else {
                        deflated++;
                    }
                    using (var si = e.Open()) using (var di = ni.Open()) { si.CopyTo(di); }
                }
                Console.WriteLine("entries: deflated=" + deflated + " stored=" + stored);
            }
        }
        Console.WriteLine("out: " + outPath + " = " + new FileInfo(outPath).Length + " bytes");
    }
}
'@ -ReferencedAssemblies 'System.IO.Compression.dll','System.IO.Compression.FileSystem.dll'
[ArscRestage]::Run('D:\agens\stlua\out\repacked.apk','D:\agens\stlua\out\repacked-fixed.apk')
