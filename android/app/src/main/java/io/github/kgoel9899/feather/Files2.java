package io.github.kgoel9899.feather;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;

/** Small files that must never be left half written. */
final class Files2 {
    private Files2() {}
    static boolean write(File f, byte[] data) {
        File t = new File(f.getPath() + ".new");
        try (FileOutputStream o = new FileOutputStream(t)) {
            o.write(data);
            o.getFD().sync();
        } catch (IOException e) { return false; }
        return t.renameTo(f);
    }
    static boolean write(File f, String s) { return write(f, s.getBytes(StandardCharsets.UTF_8)); }
    static byte[] read(File f) {
        try { return f.exists() ? Files.readAllBytes(f.toPath()) : null; } catch (IOException e) { return null; }
    }
    static String text(File f) {
        byte[] b = read(f);
        return b == null ? "" : new String(b, StandardCharsets.UTF_8);
    }
    static void delete(File f) {
        File[] l = f.listFiles();
        if (l != null) for (File x : l) delete(x);
        f.delete();
    }
}
