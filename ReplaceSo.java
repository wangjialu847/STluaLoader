import java.io.*;
import java.nio.file.*;
import java.util.zip.*;

/** Repack: copy every entry from in.apk (preserving its compression method;
 *  resources.arsc forced STORED), but replace lib/arm64-v8a/libstlua.so with
 *  the bytes from newso. Usage: java ReplaceSo.java in.apk newso out.apk */
public class ReplaceSo {
    static byte[] readAll(InputStream in) throws IOException {
        ByteArrayOutputStream bo = new ByteArrayOutputStream();
        byte[] b = new byte[1 << 20]; int r;
        while ((r = in.read(b)) > 0) bo.write(b, 0, r);
        return bo.toByteArray();
    }
    public static void main(String[] a) throws Exception {
        String in = a[0], newso = a[1], out = a[2];
        byte[] soBytes = Files.readAllBytes(Paths.get(newso));
        String soName = "lib/arm64-v8a/libstlua.so";
        long stored = 0, defl = 0, swapped = 0;
        try (ZipFile zf = new ZipFile(in)) {
            try (ZipOutputStream zo = new ZipOutputStream(new BufferedOutputStream(new FileOutputStream(out)))) {
                for (ZipEntry ze : java.util.Collections.list(zf.entries())) {
                    if (ze.isDirectory()) continue;
                    byte[] data;
                    ZipEntry ne = new ZipEntry(ze.getName());
                    ne.setLastModifiedTime(ze.getLastModifiedTime());
                    if (ze.getName().equals(soName)) {
                        data = soBytes; ne.setMethod(ZipEntry.DEFLATED); swapped++;
                    } else if (ze.getName().endsWith(".arsc") && ze.getName().startsWith("resources")) {
                        data = readAll(zf.getInputStream(ze)); ne.setMethod(ZipEntry.STORED);
                        ne.setSize(data.length); ne.setCompressedSize(data.length);
                        CRC32 c = new CRC32(); c.update(data); ne.setCrc(c.getValue()); stored++;
                    } else {
                        data = readAll(zf.getInputStream(ze)); ne.setMethod(ze.getMethod()); defl++;
                    }
                    zo.putNextEntry(ne);
                    zo.write(data);
                    zo.closeEntry();
                }
            }
        }
        System.out.println("REPACK OK swapped=" + swapped + " stored=" + stored + " deflated=" + defl
            + " soBytes=" + soBytes.length + " out=" + out);
    }
}
