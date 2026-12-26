# Working on Feather

- Build and run: see the [README](README.md). How it fits together: [ARCHITECTURE](docs/ARCHITECTURE.md).
- A change to how the browser behaves goes into both `cpp/` and `rust/`, and into the test suites they share.
- Keep the text people read in plain words, and the interface native: an empty tab must not start the engine.
- C++ builds with `-Wall -Wextra` and Rust without warnings. Run `cargo test` and the suites in
  [TESTING](docs/TESTING.md) before pushing.
- A new third-party part needs its licence in `third_party/THIRD-PARTY-NOTICES.txt`, which is installed with the app.
