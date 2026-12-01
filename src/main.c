#include "command.h"

#ifdef _WIN32
#include "memory.h"

#include <stdlib.h>
#include <windows.h>
#include <shellapi.h>

static char *utf8_from_wide(const wchar_t *wide) {
    int length = WideCharToMultiByte(CP_UTF8, 0, wide, -1, NULL, 0, NULL, NULL);
    char *text = memory_allocate(length > 0 ? (size_t)length : 1);
    text[0] = '\0';
    if (length > 0) {
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, length, NULL, NULL);
    }
    return text;
}

/**
 * @implNote The C runtime hands main its arguments in the ANSI code page, which turns a character outside it into `?`,
 * so they are read again from the wide command line, split by the same rules, as UTF-8 like every other text tarn
 * handles.
 */
int main(int argument_count, char **arguments) {
    int wide_count = 0;
    wchar_t **wide = CommandLineToArgvW(GetCommandLineW(), &wide_count);
    char **utf8;
    int index;
    int result;
    if (wide == NULL) {
        return command_dispatch(argument_count, arguments);
    }
    utf8 = memory_allocate(((size_t)wide_count + 1) * sizeof *utf8);
    for (index = 0; index < wide_count; index++) {
        utf8[index] = utf8_from_wide(wide[index]);
    }
    utf8[wide_count] = NULL;
    LocalFree(wide);
    result = command_dispatch(wide_count, utf8);
    for (index = 0; index < wide_count; index++) {
        free(utf8[index]);
    }
    free(utf8);
    return result;
}
#else
int main(int argument_count, char **arguments) {
    return command_dispatch(argument_count, arguments);
}
#endif
