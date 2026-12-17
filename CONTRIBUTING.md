# Contributing to Arclet

Thanks for helping. Arclet is early: SDK helpers and tools still change before 1.0, so open an issue
before large work and say what you want to build.

- **Build and test** before a pull request: `./arclet test` (signatures and every game in the
  simulator) and `pio run -e breadboard-mono`. If you touched drivers, say which board you tried.
- **Code style:** C++17, two-space indent, comments explain why, not what. No ESP-IDF code in
  `engine/`: it must also build for the simulator.
- **ABI:** until 1.0 the game ABI changes freely; rebuild games and apps instead of keeping old
  packages working. Update [native-game-abi.md](os/native-game-abi.md) and its loader check with the change.
- **Language:** code, comments, commit messages and English docs first; Ukrainian docs in
  [Arclet-Docs](https://github.com/ostapyrih/Arclet-Docs) are welcome alongside.
- **Licences:** a contribution is licensed under the licence of the part it changes, see
  [LICENSING.md](LICENSING.md).
- **Security:** never commit private keys (`keys/*.key`). Report signature or loader issues
  privately to the maintainer rather than in a public issue.
