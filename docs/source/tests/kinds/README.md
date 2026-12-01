The fixture extractor `expect_kind_added.cmake` adds to a copy of the sources: `fixture.c` claims files ending in `.fixture` and emits one `fixture-kind` fact per non-empty line, its text in the column `word`. It is never built into tarn itself.

<!-- generated: source-children -->
- [fixture.c](../../../../tests/kinds/fixture.c) - the `fixture` extractor: files ending in `.fixture`, one `fixture-kind` fact per non-empty line
<!-- end generated -->
