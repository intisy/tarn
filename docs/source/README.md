The repo root of tarn: one CMake project that builds `tarn`, the C11 program whose `check` command checks a docs tree against the definitions, and its tests. The build sets warnings as errors on every compiler (`/W4 /WX` on MSVC, `-Wall -Wextra -Wpedantic -Werror` elsewhere), compiles the program's modules once as an object library, and links them into both the program and the test runners. `vendor/sqlite/` holds the SQLite amalgamation unchanged, its release, download URL and published SHA3-256 in `vendor/sqlite/VERSION`; it is built as its own library without the strict warnings, since it is not tarn's code. `vendor/cjson/` holds cJSON the same way, which `tarn hosts` reads the hosts' answers with, its release, commit and the published blob ids in `vendor/cjson/VERSION`. Build and test with `cmake -S . -B build`, `cmake --build build --config Debug` and `ctest --test-dir build --output-on-failure -C Debug`.

<!-- generated: source-children -->
- [CMakeLists.txt](../../CMakeLists.txt) - the project: the C11 settings, the strict warnings, the vendored SQLite (FTS5 on, threads and extension loading off, outside the strict warnings), the modules and the program
- [cmake/](cmake/) - the build module that generates the extractor registry from `src/extractors/` and checks `src/kinds.def` against it
- [hook/](hook/) - the session-start reminder script, which runs the checker's quick mode and prints what a docs tree is missing
- [src/](src/) - the checker: the walk of a docs tree and the source tree, and every rule it refuses or warns by
- [tests/](tests/) - the fixture trees, one mini repo per case, and the runner that asserts each one's exact report
<!-- end generated -->
