# Performance

Measured on 26 December 2026 on a GitHub Actions machine with Windows, against Google Chrome 159 with a new
profile and its default settings. `tests/compare-memory.mjs` and `tests/compare-speed.mjs` repeat it on any PC.

## Memory

The same ten sites are opened in one browser, then in the other: Wikipedia, GitHub, MDN, BBC News, Stack Overflow,
YouTube, The Guardian, Hacker News, IMDb and Reddit. The figure is the private working set of all the browser's processes
added up, which is what Task Manager shows in its Memory column.

| Run | Empty tab, Feather | Empty tab, Chrome | 10 tabs opened, Feather | 10 tabs opened, Chrome | 3 minutes later, Feather | 3 minutes later, Chrome |
|---|---|---|---|---|---|---|
| C++ 1 | 2 MB | 191 MB | 1,308 MB | 1,833 MB | **179 MB** | 1,523 MB |
| C++ 2 | 2 MB | 195 MB | 1,181 MB | 1,454 MB | **185 MB** | 1,079 MB |
| C++ 3 | 2 MB | 188 MB | 1,283 MB | 1,450 MB | **174 MB** | 987 MB |
| C++ 4 | 2 MB | 191 MB | 1,401 MB | 1,272 MB | **178 MB** | 1,142 MB |
| C++ 5 | 2 MB | 189 MB | 1,280 MB | 1,580 MB | **257 MB** | 1,060 MB |
| C++ 6 | 2 MB | 188 MB | 1,422 MB | 1,573 MB | **249 MB** | 1,082 MB |
| C++ 7 | 2 MB | 190 MB | 1,261 MB | 1,305 MB | **224 MB** | 833 MB |
| C++ 8 | 2 MB | 180 MB | 1,215 MB | 1,320 MB | **199 MB** | 837 MB |
| Rust 1 | 2 MB | 190 MB | 1,345 MB | 1,250 MB | **264 MB** | 895 MB |
| Rust 2 | 2 MB | 189 MB | 1,350 MB | 1,334 MB | **242 MB** | 994 MB |
| Rust 3 | 2 MB | 191 MB | 1,288 MB | 1,634 MB | **208 MB** | 934 MB |

The two versions use the same amount: what's left is the engine and the pages.

### What the numbers do and don't say

- **An awake page costs about the same in both.** It's the same engine, and the page decides what it needs. With
  all ten tabs just opened Feather was between 29% below and 10% above Chrome, and below it in 8 of 11 runs.
- **The large saving is background tabs asleep.** After a minute unused a tab is frozen and Windows takes back
  memory it isn't using. That memory is still reserved: the *committed* figure for ten tabs was about 1.5 to 1.8 GB in
  Feather and 1.6 to 2.3 GB in Chrome. After 15 minutes Feather closes such pages and the reserved memory goes too.
- An empty tab is 2 MB because Feather draws it itself and hasn't started the engine yet. The first real page adds
  the engine, about 75 MB for a simple page.

### Against Chrome's Memory Saver and against Brave

The same ten sites on 27 December 2026, with Chrome's Memory Saver on and set to *Maximum*, and Brave 1.101 (Chromium
159) as it comes. `tests/compare-saver.mjs` repeats it.

| | 10 tabs opened | 3 minutes later |
|---|---|---|
| Feather (C++) | 1,304 and 1,345 MB | **213 and 248 MB** |
| Chrome, Memory Saver on Maximum | 1,366 and 1,329 MB | 1,111 and 879 MB |
| Brave (one round) | **958 MB** | 595 MB |

- Even on Maximum, Chrome had unloaded nothing after three minutes. Google only says that tabs become inactive "after a
  shorter period of time". Once that happens, the gap gets smaller. How much wasn't measured.
- Feather with every background tab unloaded, as after 15 minutes, used 168 and 186 MB.
- **Brave is lighter while pages are awake**, by 29% here. It blocks ads and trackers itself, so pages load less.
  Feather doesn't. An ad blocker such as uBlock Origin Lite can be added to it, but that wasn't measured.

## Speed

The newest run of each version, on two machines of the same kind. Compare across a row, not between rows.

| | Feather | Chrome |
|---|---|---|
| C++: start to first page (middle of 5) | 613 ms | 600 ms |
| Rust: start to first page (middle of 5) | 639 ms | 678 ms |
| C++: building, changing and sorting long lists | 523 ms | 492 ms |
| Rust: building, changing and sorting long lists | 551 ms | 514 ms |

- Starting takes the same time. Pages run on the same engine family, and Chrome was 6 to 7% ahead in this small test.
  Feather can't make a website's own code run faster than Chrome does.
- What it saves is the browser around the page: a new tab appears without starting a process, and sleeping tabs use
  no processor time.
- When Feather was killed by force and started again seconds later, about one start in six took 5 seconds, because the
  engine was still closing. It didn't happen in 20 ordinary closes and starts.
