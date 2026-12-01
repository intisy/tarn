#include "languages.h"

#include "path.h"
#include "text.h"

#include <string.h>

typedef struct {
    const char *suffix;
    const char *language;
} language_suffix;

static const language_suffix suffixes[] = {
    {".c", "C"},          {".h", "C"},           {".cc", "C++"},        {".cpp", "C++"},      {".cxx", "C++"},
    {".hpp", "C++"},      {".hh", "C++"},        {".java", "Java"},     {".kt", "Kotlin"},    {".kts", "Kotlin"},
    {".scala", "Scala"},  {".ts", "TypeScript"}, {".mts", "TypeScript"}, {".cts", "TypeScript"},
    {".tsx", "TypeScript"}, {".js", "JavaScript"}, {".mjs", "JavaScript"}, {".cjs", "JavaScript"},
    {".jsx", "JavaScript"}, {".sh", "shell"},    {".bash", "shell"},    {".zsh", "shell"},    {".cmake", "CMake"},
    {".py", "Python"},    {".ps1", "PowerShell"}, {".lua", "Lua"},      {".rs", "Rust"},      {".go", "Go"},
    {".cs", "C#"},        {".zig", "Zig"},       {".swift", "Swift"},   {".dart", "Dart"},    {".groovy", "Groovy"},
    {".gradle", "Groovy"}, {".m", "MATLAB or Objective-C"},
};

size_t tarn_language_suffix_count(void) {
    return sizeof suffixes / sizeof suffixes[0];
}

const char *tarn_language_suffix(size_t index, const char **language) {
    *language = suffixes[index].language;
    return suffixes[index].suffix;
}

const char *tarn_language_of(const char *path) {
    const char *name = path_base_name(path);
    size_t index;
    if (strcmp(name, "CMakeLists.txt") == 0) {
        return TARN_LANGUAGE_WITH_SINKS;
    }
    for (index = 0; index < sizeof suffixes / sizeof suffixes[0]; index++) {
        if (text_ends_with(name, suffixes[index].suffix) && strlen(name) > strlen(suffixes[index].suffix)) {
            return suffixes[index].language;
        }
    }
    return NULL;
}
