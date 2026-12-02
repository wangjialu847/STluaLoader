import java.io.*;
import java.nio.file.*;
import java.util.zip.*;

/** Restage APK: copy all entries; write resources.arsc as STORED (uncompressed),
 *  all others DEFLATE. Usage: java ArscRestage.java in.apk out.apk
 *  (single-file source launch; no separate compile step) */
public class ArscRestage {
    public static void main(String[] args) throws Exception {
        String in = args[0], out = args[1];
        long stored = 0, deflated = 0;
        try (ZipFile zf = new ZipFile(in)) {
            try (ZipOutputStream zo = new ZipOutputStream(
                    new BufferedOutputStream(new FileOutputStream(out)))) {
                for (ZipEntry ze : java.util.Collections.list(zf.entries())) {
                    if (ze.isDirectory()) continue;
                    byte[] data = readAll(zf.getInputStream(ze));
                    ZipEntry ne = new ZipEntry(ze.getName());
                    ne.setLastModifiedTime(ze.getLastModifiedTime());
                    if (ze.getName().endsWith(".arsc") && ze.getName().startsWith("resources")) {
                        ne.setMethod(ZipEntry.STORED);
                        ne.setSize(data.length);
                        ne.setCompressedSize(data.length);
                        CRC32 c = new CRC32(); c.update(data);
                        ne.setCrc(c.getValue());
                        stored++;
                    } else {
                        deflated++;
                    }
                    zo.putNextEntry(ne);
                    zo.write(data);
                    zo.closeEntry();
                }
            }
        }
        System.out.println("entries: stored=" + stored + " deflated=" + deflated);
        System.out.println("out: " + out + " = " + new File(out).length() + " bytes");
    }
    static byte[] readAll(InputStream is) throws IOException {
        ByteArrayOutputStream bo = new ByteArrayOutputStream();
        byte[] buf = new byte[1 << 20]; int n;
        while ((n = is.read(buf)) > 0) bo.write(buf, 0, n);
        return bo.toByteArray();
    }
}
