The build's one module. `kinds.cmake` collects the extractor sources under `src/extractors/` by a glob, generates the extractor registry from them (`extractor_registry.h` with their count and `extractor_registry.c` with one entry per file, named `tarn_extractor_<file name>`) in the build folder, and refuses at configure time a `src/kinds.def` line that does not read `TARN_KIND(<C name>, "<kind>", "<extractor>", "<columns>")` or names an extractor no file defines. With `kinds.def`, whose X-macro lines `schema.c` turns into the fact tables and `pattern.c` into the pattern vocabulary, that makes a fact kind one extractor file and one line.

<!-- generated: source-children -->
- [kinds.cmake](../../../cmake/kinds.cmake) - the glob of `src/extractors/*.c`, the generated registry and its count, and the configure-time check of every `kinds.def` line, a posting kind's among them, which names one extractor and one column
<!-- end generated -->
