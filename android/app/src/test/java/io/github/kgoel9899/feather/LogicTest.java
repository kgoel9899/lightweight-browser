package io.github.kgoel9899.feather;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.Arrays;
import java.util.Collections;
import org.json.JSONObject;
import org.junit.Test;

/** The parts that don't need a phone. The first half has the same cases as the Windows version. */
public class LogicTest {
    private static File temp(String name) throws Exception { return new File(Files.createTempDirectory("feather").toFile(), name); }

    @Test public void addressesAndSearches() {
        for (String t : new String[] {"github.com", "localhost:8123/a", "10.0.0.1", "https://x.y", "site.co.in/path?q=1", "intranet/", "[::1]", "münchen.de"}) assertTrue(t, Address.looksLikeUrl(t));
        for (String t : new String[] {"3.14", "v1.2", "how to cook", "node.js tutorial", "a@b.com", "c++", "what?", "..", "foo.x", "", "300.1.1.1"}) assertFalse(t, Address.looksLikeUrl(t));
    }
    @Test public void fixing() {
        assertEquals("https://github.com", Address.fix(" github.com "));
        assertEquals("http://localhost:8123/a.html", Address.fix("localhost:8123/a.html"));
        assertEquals("http://10.0.0.1/", Address.fix("10.0.0.1/"));
        assertEquals("", Address.fix("two words"));
    }
    @Test public void partsOfAnAddress() {
        assertEquals("example.com", Address.pretty("https://www.example.com/"));
        assertEquals("a.b/c/", Address.pretty("http://a.b/c/"));
        assertEquals("example.com", Address.host("https://me@Example.com:81/x"));
        assertEquals("[::1]", Address.host("http://[::1]:80/"));
        assertEquals("x", Address.host("https://x"));
        assertEquals("https", Address.scheme("HTTPS://x"));
        assertEquals("", Address.scheme("no scheme: here"));
        assertEquals("a%20b%26%C3%BC", Address.encode("a b&ü"));
    }

    @Test public void historySurvivesARestart() throws Exception {
        File f = temp("history.tsv");
        History h = History.open(f, true);
        h.add("https://github.com/", "GitHub", true);
        h.add("https://example.com/a", "A\tpage", false);
        h.add("https://gone.com/", "Gone", false);
        h.remove("https://gone.com/");
        try (FileOutputStream o = new FileOutputStream(f, true)) {
            o.write(("V\t" + (History.now() - 100 * 86400) + "\t1\t0\thttps://old.com/\tOld\n").getBytes(StandardCharsets.UTF_8));
            o.write("V\t1\t1".getBytes(StandardCharsets.UTF_8)); // cut off by a crash
        }
        h = History.open(f, true);
        assertEquals(2, h.size());
        assertEquals("A page", h.get("https://example.com/a").title);
        assertEquals("https://github.com/", h.search("git", 5).get(0).url);
        assertEquals("https://example.com/a", h.search("page", 5).get(0).url);
        assertTrue(h.search("nothing like it", 5).isEmpty());
        assertEquals(2, h.top(8).size());
        assertEquals("https://github.com/", h.top(1).get(0).url);
        h.clear(0);
        assertEquals(0, History.open(f, true).size());
    }
    @Test public void incognitoHistoryIsNeverWritten() throws Exception {
        File f = temp("history.tsv");
        History h = History.open(f, false);
        h.add("https://secret.com/", "", true);
        h.clear(0);
        assertFalse(f.exists());
    }

    private static final String CHROME = "{\"roots\":{\"bookmark_bar\":{\"children\":[{\"type\":\"url\",\"name\":\"One\",\"url\":\"https://one.com/\"},"
        + "{\"type\":\"folder\",\"name\":\"F\",\"children\":[{\"type\":\"url\",\"name\":\"Two\",\"url\":\"https://two.com/\"}]},{\"type\":\"folder\",\"name\":\"Empty\",\"children\":[]},"
        + "{\"type\":\"url\",\"name\":\"Script\",\"url\":\"javascript:alert(1)\"}]},\"other\":{\"children\":[{\"type\":\"url\",\"name\":\"Again\",\"url\":\"https://one.com/\"}]}}}";
    // What Feather for Windows keeps in its Profiles folder.
    private static final String WINDOWS = "{\"bar\":{\"id\":1,\"title\":\"Bookmarks bar\",\"children\":[{\"id\":3,\"title\":\"One\",\"url\":\"https://one.com/\"},{\"id\":4,\"title\":\"F\",\"children\":[{\"id\":5,\"title\":\"Two\",\"url\":\"https://two.com/\"}]}]},"
        + "\"other\":{\"id\":2,\"title\":\"Other bookmarks\",\"children\":[{\"id\":6,\"title\":\"Three\",\"url\":\"https://three.com/\"}]}}";

    @Test public void bookmarksImportAndReload() throws Exception {
        File f = temp("bookmarks.json");
        Bookmarks b = new Bookmarks(f);
        assertEquals(2, b.importFrom(CHROME));
        assertEquals(0, b.importFrom(CHROME));
        assertEquals(1, b.importFrom(WINDOWS));
        b = new Bookmarks(f);
        assertEquals(3, b.links().size());
        assertEquals(2, b.bar.kids.size());
        long id = b.byUrl("https://two.com/").id;
        assertTrue(b.remove(id));
        assertNull(b.byUrl("https://two.com/"));
        assertTrue(b.add(b.other, "", "https://four.com/").id > id);
        assertEquals("four.com", b.byUrl("https://four.com/").title);
    }
    @Test public void bookmarksOfWindowsOpenAsTheyAre() throws Exception {
        File f = temp("bookmarks.json");
        Files2.write(f, WINDOWS);
        Bookmarks b = new Bookmarks(f);
        assertEquals(3, b.links().size());
        assertEquals(new JSONObject(WINDOWS).toString(), new JSONObject(b.toJson()).toString());
    }
    @Test public void bookmarksAsHtmlThereAndBack() throws Exception {
        Bookmarks b = new Bookmarks(temp("a.json"));
        b.importFrom(WINDOWS);
        b.byUrl("https://three.com/").title = "A & \"B\" <c>";
        Bookmarks c = new Bookmarks(temp("b.json"));
        assertEquals(3, c.importFrom(b.toHtml()));
        assertEquals("A & \"B\" <c>", c.byUrl("https://three.com/").title);
        assertEquals(2, c.bar.kids.size());
        assertEquals("F", c.bar.kids.get(1).title);
        assertEquals("https://two.com/", c.bar.kids.get(1).kids.get(0).url);
        assertEquals(1, c.other.kids.size());
    }
    @Test public void damagedBookmarksAreKept() throws Exception {
        File f = temp("bookmarks.json");
        Files2.write(f, "{\"bar\":");
        new Bookmarks(f).add(new Bookmarks(f).other, "x", "https://x.com/");
        assertEquals("{\"bar\":", Files2.text(new File(f.getPath() + ".damaged")));
    }

    @Test public void settingsIgnoreBadValues() throws Exception {
        File f = temp("settings.json");
        Settings s = new Settings(f);
        s.update(new JSONObject("{\"freeAfter\":-3,\"theme\":9,\"engine\":77,\"neverSleep\":[\" Mail.Google.com \",\"\"],\"restore\":\"what\"}"));
        assertEquals(0, s.freeAfter);
        assertEquals(2, s.theme);
        assertTrue(s.restore);
        assertEquals(Collections.singletonList("mail.google.com"), s.neverSleep);
        s.engine = 2;
        s.save();
        assertEquals("https://duckduckgo.com/?q=a%20b", new Settings(f).searchUrl("a b"));
        assertTrue(s.awake("mail.google.com") && s.awake("x.mail.google.com") && !s.awake("google.com"));
    }

    private static Saver.Item tab(int id, int seconds, boolean kept) { return new Saver.Item(id, seconds * 1000L, kept); }
    @Test public void whichTabsAreFreed() {
        // Two may stay, the longest unused goes first, and one that was only just left is let be.
        assertEquals(Arrays.asList(1), Saver.free(Arrays.asList(tab(1, 60, false), tab(2, 30, false), tab(3, 20, false)), 2, 300_000, false));
        assertEquals(Collections.emptyList(), Saver.free(Arrays.asList(tab(1, 9, false), tab(2, 5, false), tab(3, 2, false)), 2, 300_000, false));
        // After the time that's set, also the ones that could have stayed.
        assertEquals(Arrays.asList(2, 1), Saver.free(Arrays.asList(tab(1, 400, false), tab(2, 301, false)), 2, 300_000, false));
        assertEquals(Collections.emptyList(), Saver.free(Arrays.asList(tab(1, 9000, false)), 2, 0, false));
        // Sites that must stay awake don't count and don't go, even when memory is short.
        assertEquals(Arrays.asList(2), Saver.free(Arrays.asList(tab(1, 400, true), tab(2, 1, false)), 2, 300_000, true));
    }
}
