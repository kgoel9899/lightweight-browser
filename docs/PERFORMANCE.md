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

### With the ad blocker, and against Chrome's Memory Saver and Brave

The figures above are from before Feather had an ad blocker. These are with it, on 27 December 2026: the same ten sites, Chrome
159 with its Memory Saver on and set to *Maximum*, and Brave 1.101 (Chromium 159) as it comes. `tests/compare-saver.mjs`
repeats it and checks that every page is there.

| | 10 tabs opened | 3 minutes later |
|---|---|---|
| Feather, ads blocked (3 rounds) | **640 to 651 MB** | **81 to 86 MB** |
| Feather, its very first start | 674 MB | 153 MB |
| Feather, ads allowed (4 rounds) | 1,304 to 1,476 MB | 190 to 248 MB |
| Brave (3 rounds) | 958 to 1,121 MB | 595 to 681 MB |
| Chrome, Memory Saver on Maximum (4 rounds) | 1,327 to 1,366 MB | 879 to 1,111 MB |

- **Ads are half of it.** Every advertiser's frame gets a process of its own. With ads blocked, Feather ran 13 page processes
  for the ten sites, and 47 without.
- Even on Maximum, Chrome had unloaded little or nothing after three minutes. Google only says that tabs become inactive "after
  a shorter period of time". Once that happens, the gap gets smaller. How much wasn't measured.
- Reddit showed the test machine only a short notice, and YouTube its frame, in every browser.
- All rounds are of the C++ version. The Rust version gives the engine the same rules.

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

## With extensions

Extensions take memory in any browser: each has a process of its own, and many also run in every page. Measured on a clean
Windows PC on GitHub with 13 from the Chrome Web Store (among them three ad blockers, MetaMask, Grammarly, LanguageTool, Dark Reader and
Adobe Acrobat) and one small page open:

| | No extensions | 90 seconds after adding them |
|---|---|---|
| Feather 1.0.2 | 75 MB | 667 MB |
| Feather 1.0.1 | 76 MB | 2,420 MB |
| Google Chrome | 170 MB | 2,874 MB |

Most of the difference is the welcome pages that they open when they're added. Chrome loads them all. In Feather they're tabs
that load when they're picked. Once those pages are closed in Chrome, the two are closer.

Run it again with the workflow's `real-extension-memory`.
