# Performance

Measured on 26 December 2026 on a GitHub Actions machine with Windows, against Google Chrome 159 with a new
profile and its default settings. `tests/compare-memory.mjs` and `tests/compare-speed.mjs` repeat it on any PC.

## Memory

The same ten sites are opened in one browser, then in the other: Wikipedia, GitHub, MDN, BBC News, Stack Overflow,
YouTube, The Guardian, Hacker News, IMDb and Reddit. The figure is the private working set of all the browser's processes
added up, which is what Task Manager shows in its Memory column.

| Run (C++ version) | Empty tab, Feather | Empty tab, Chrome | 10 tabs opened, Feather | 10 tabs opened, Chrome | 3 minutes later, Feather | 3 minutes later, Chrome |
|---|---|---|---|---|---|---|
| 1 | 2 MB | 191 MB | 1,308 MB | 1,833 MB | **179 MB** | 1,523 MB |
| 2 | 2 MB | 195 MB | 1,181 MB | 1,454 MB | **185 MB** | 1,079 MB |
| 3 | 2 MB | 188 MB | 1,283 MB | 1,450 MB | **174 MB** | 987 MB |
| 4 | 2 MB | 191 MB | 1,401 MB | 1,272 MB | **178 MB** | 1,142 MB |
| 5 | 2 MB | 189 MB | 1,280 MB | 1,580 MB | **257 MB** | 1,060 MB |

### What the numbers do and don't say

- **An awake page costs about the same in both.** It's the same engine, and the page decides what it needs. With
  all ten tabs just opened Feather used 12 to 29% less in four runs and 10% more in one.
- **The large saving is background tabs asleep.** After a minute unused a tab is frozen and Windows takes back
  memory it isn't using. That memory is still reserved: the *committed* figure for ten tabs was about 1.6 to 1.7 GB in
  Feather and 1.8 to 2.3 GB in Chrome. After 15 minutes Feather closes such pages and the reserved memory goes too.
- **Chrome has a Memory Saver of its own.** Its default is gentler and does little in three minutes. On its strictest
  setting the gap would be smaller.
- An empty tab is 2 MB because Feather draws it itself and hasn't started the engine yet. The first real page adds
  the engine, about 75 MB for a simple page.

## Speed

| C++ version | Feather | Chrome |
|---|---|---|
| Start to first page (middle of 5) | 641 ms | 625 ms |

Feather can't make a website's own code run faster than Chrome does. What it saves is the browser around it: a new
tab appears without starting a process, and sleeping tabs use no processor time.
