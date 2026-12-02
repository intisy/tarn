#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "process.h"

#include "memory.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
    char *data;
    size_t length;
    size_t capacity;
} growing_buffer;

static void buffer_append(growing_buffer *buffer, const char *bytes, size_t length) {
    if (buffer->length + length + 1 > buffer->capacity) {
        while (buffer->length + length + 1 > buffer->capacity) {
            buffer->capacity = buffer->capacity == 0 ? 65536 : buffer->capacity * 2;
        }
        buffer->data = memory_resize(buffer->data, buffer->capacity);
    }
    memcpy(buffer->data + buffer->length, bytes, length);
    buffer->length += length;
    buffer->data[buffer->length] = '\0';
}

static void finish_output(growing_buffer *buffer, process_output *out) {
    if (buffer->data == NULL) {
        buffer_append(buffer, "", 0);
    }
    out->data = buffer->data;
    out->length = buffer->length;
}

void process_output_free(process_output *out) {
    free(out->data);
    out->data = NULL;
    out->length = 0;
}

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>

static wchar_t *widen(const char *text) {
    int length = MultiByteToWideChar(CP_UTF8, 0, text, -1, NULL, 0);
    wchar_t *wide;
    if (length <= 0) {
        return NULL;
    }
    wide = memory_allocate((size_t)length * sizeof *wide);
    MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, length);
    return wide;
}

static void append_quoted(growing_buffer *line, const char *argument) {
    size_t backslashes = 0;
    const char *character;
    buffer_append(line, "\"", 1);
    for (character = argument; *character != '\0'; character++) {
        if (*character == '\\') {
            backslashes++;
            continue;
        }
        while (backslashes > 0) {
            buffer_append(line, *character == '"' ? "\\\\" : "\\", *character == '"' ? 2 : 1);
            backslashes--;
        }
        if (*character == '"') {
            buffer_append(line, "\\\"", 2);
        } else {
            buffer_append(line, character, 1);
        }
    }
    while (backslashes > 0) {
        buffer_append(line, "\\\\", 2);
        backslashes--;
    }
    buffer_append(line, "\"", 1);
}

/**
 * The command line of arguments; for a batch file, given as its full path, the line cmd.exe runs it by, the batch
 * file's path as its first word.
 */
static wchar_t *command_line(const char *const *arguments, const char *batch) {
    growing_buffer line = {NULL, 0, 0};
    size_t index;
    wchar_t *wide;
    if (batch != NULL) {
        buffer_append(&line, "cmd.exe /d /s /c \"", 18);
    }
    for (index = 0; arguments[index] != NULL; index++) {
        if (index > 0) {
            buffer_append(&line, " ", 1);
        }
        append_quoted(&line, index == 0 && batch != NULL ? batch : arguments[index]);
    }
    if (batch != NULL) {
        buffer_append(&line, "\"", 1);
    }
    wide = widen(line.data);
    free(line.data);
    return wide;
}

static HANDLE open_inheritable(const char *path, int for_writing) {
    SECURITY_ATTRIBUTES attributes = {sizeof attributes, NULL, TRUE};
    wchar_t *wide = widen(path);
    HANDLE handle;
    if (wide == NULL) {
        return INVALID_HANDLE_VALUE;
    }
    handle = CreateFileW(wide, for_writing ? GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         &attributes, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    free(wide);
    return handle;
}

static int collect(HANDLE read_end, growing_buffer *buffer) {
    char chunk[65536];
    DWORD read;
    while (ReadFile(read_end, chunk, sizeof chunk, &read, NULL) && read > 0) {
        buffer_append(buffer, chunk, read);
    }
    return 0;
}

/** An environment variable as a new wide string, or fallback when it is unset or empty. */
static wchar_t *wide_variable(const wchar_t *name, const wchar_t *fallback) {
    DWORD length = GetEnvironmentVariableW(name, NULL, 0);
    wchar_t *value;
    if (length <= 1) {
        value = memory_allocate((wcslen(fallback) + 1) * sizeof *value);
        wcscpy(value, fallback);
        return value;
    }
    value = memory_allocate(((size_t)length + 1) * sizeof *value);
    value[0] = L'\0';
    GetEnvironmentVariableW(name, value, length + 1);
    return value;
}

/** A drive letter with its root (`C:\`) or a UNC share (`\\host`); `C:folder` and `folder` depend on where we are. */
static int is_absolute_folder(const wchar_t *folder) {
    int drive = ((folder[0] >= L'A' && folder[0] <= L'Z') || (folder[0] >= L'a' && folder[0] <= L'z')) &&
                folder[1] == L':' && (folder[2] == L'\\' || folder[2] == L'/');
    int share = (folder[0] == L'\\' || folder[0] == L'/') && (folder[1] == L'\\' || folder[1] == L'/');
    return drive || share;
}

static int is_file(const wchar_t *path) {
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

/** folder\name, then folder\name with each PATHEXT extension in its order; the first that is a file, or NULL. */
static wchar_t *find_in_folder(const wchar_t *folder, const wchar_t *name, const wchar_t *extensions) {
    size_t size = wcslen(folder) + wcslen(name) + wcslen(extensions) + 3;
    wchar_t *candidate = memory_allocate(size * sizeof *candidate);
    const wchar_t *extension = extensions;
    swprintf(candidate, size, L"%ls\\%ls", folder, name);
    if (wcschr(name, L'.') != NULL && is_file(candidate)) {
        return candidate;
    }
    while (*extension != L'\0') {
        size_t length = wcscspn(extension, L";");
        if (length > 0) {
            swprintf(candidate, size, L"%ls\\%ls%.*ls", folder, name, (int)length, extension);
            if (is_file(candidate)) {
                return candidate;
            }
        }
        extension += length + (extension[length] == L';');
    }
    free(candidate);
    return NULL;
}

/**
 * The program's full path by PATH's order and PATHEXT's extensions, as a new string, or NULL; a name holding a
 * separator is taken as it is. An empty or relative PATH entry is skipped, so nothing is ever run from the folder tarn
 * happens to be working in.
 * @implNote CreateProcess looks in the system folders and the working folder before PATH when handed a bare name, so
 * a program there would win; resolving here and handing it the full path keeps PATH's order and nothing else.
 */
static wchar_t *find_on_path(const char *name) {
    wchar_t *wide_name = widen(name);
    wchar_t *path;
    wchar_t *extensions;
    wchar_t *folder;
    wchar_t *context = NULL;
    wchar_t *found = NULL;
    if (wide_name == NULL || strchr(name, '/') != NULL || strchr(name, '\\') != NULL) {
        return wide_name;
    }
    path = wide_variable(L"PATH", L"");
    extensions = wide_variable(L"PATHEXT", L".COM;.EXE;.BAT;.CMD");
    for (folder = wcstok(path, L";", &context); folder != NULL && found == NULL; folder = wcstok(NULL, L";", &context)) {
        if (is_absolute_folder(folder)) {
            found = find_in_folder(folder, wide_name, extensions);
        }
    }
    free(extensions);
    free(path);
    free(wide_name);
    return found;
}

static int ends_with_ignoring_case(const wchar_t *text, const wchar_t *suffix) {
    size_t length = wcslen(text);
    size_t suffix_length = wcslen(suffix);
    return length >= suffix_length && _wcsicmp(text + length - suffix_length, suffix) == 0;
}

/**
 * A batch file's full path in UTF-8 with backslashes, as a new string, or NULL for any other program.
 * @implNote A batch file runs only through cmd.exe, which searches the working folder before PATH for the first word
 * of its command, so that word is the full path rather than the name asked for.
 */
static char *batch_path(const wchar_t *program) {
    int length;
    char *path;
    char *at;
    if (!ends_with_ignoring_case(program, L".bat") && !ends_with_ignoring_case(program, L".cmd")) {
        return NULL;
    }
    length = WideCharToMultiByte(CP_UTF8, 0, program, -1, NULL, 0, NULL, NULL);
    if (length <= 0) {
        return NULL;
    }
    path = memory_allocate((size_t)length);
    WideCharToMultiByte(CP_UTF8, 0, program, -1, path, length, NULL, NULL);
    for (at = path; *at != '\0'; at++) {
        *at = *at == '/' ? '\\' : *at;
    }
    return path;
}

/**
 * Whether a batch file would be handed a word cmd.exe reads as more than text: a `%` or `!` it expands even inside
 * quotes, a quote its parser counts differently from the C runtime's, or a line end.
 * @implNote The quoting here is the C runtime's, which cmd.exe does not parse back the same way (the BatBadBut class,
 * CVE-2024-24576), so such a word is refused rather than passed on.
 */
static int is_unsafe_for_batch(const char *program, const char *const *arguments) {
    static const char unsafe[] = "%!\"\r\n";
    size_t index;
    if (strpbrk(program, unsafe) != NULL) {
        return 1;
    }
    for (index = 1; arguments[index] != NULL; index++) {
        if (strpbrk(arguments[index], unsafe) != NULL) {
            return 1;
        }
    }
    return 0;
}

/** The system's own cmd.exe, by its full path, as a new string, or NULL. */
static wchar_t *system_shell(void) {
    wchar_t folder[MAX_PATH];
    UINT length = GetSystemDirectoryW(folder, MAX_PATH);
    wchar_t *shell;
    if (length == 0 || length >= MAX_PATH) {
        return NULL;
    }
    shell = memory_allocate(((size_t)length + 12) * sizeof *shell);
    swprintf(shell, (size_t)length + 12, L"%ls\\cmd.exe", folder);
    return shell;
}

static int start_and_collect(const wchar_t *program, wchar_t *line, HANDLE input, HANDLE error,
                             const char *input_text, size_t input_length, HANDLE input_write, process_output *out) {
    SECURITY_ATTRIBUTES attributes = {sizeof attributes, NULL, TRUE};
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    HANDLE read_end;
    HANDLE write_end;
    growing_buffer buffer = {NULL, 0, 0};
    DWORD exit_code = 0;
    if (!CreatePipe(&read_end, &write_end, &attributes, 0)) {
        return PROCESS_NOT_STARTED;
    }
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input;
    startup.hStdOutput = write_end;
    startup.hStdError = error;
    if (!CreateProcessW(program, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &startup, &process)) {
        CloseHandle(read_end);
        CloseHandle(write_end);
        if (input_write != INVALID_HANDLE_VALUE) {
            CloseHandle(input_write);
        }
        return PROCESS_NOT_STARTED;
    }
    CloseHandle(write_end);
    if (input_write != INVALID_HANDLE_VALUE) {
        DWORD written;
        WriteFile(input_write, input_text, (DWORD)input_length, &written, NULL);
        CloseHandle(input_write);
    }
    collect(read_end, &buffer);
    CloseHandle(read_end);
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    finish_output(&buffer, out);
    return (int)exit_code;
}

static int run_process(const char *const *arguments, const char *input_path, const char *input_text,
                       size_t input_length, process_output *out) {
    SECURITY_ATTRIBUTES attributes = {sizeof attributes, NULL, TRUE};
    wchar_t *program = find_on_path(arguments[0]);
    char *batch = program != NULL ? batch_path(program) : NULL;
    wchar_t *line = command_line(arguments, batch);
    HANDLE input = INVALID_HANDLE_VALUE;
    HANDLE input_write = INVALID_HANDLE_VALUE;
    HANDLE error = open_inheritable("NUL", 1);
    int result = PROCESS_NOT_STARTED;
    out->data = NULL;
    out->length = 0;
    if (batch != NULL) {
        free(program);
        program = system_shell();
    }
    if (input_text != NULL) {
        if (CreatePipe(&input, &input_write, &attributes, 0)) {
            SetHandleInformation(input_write, HANDLE_FLAG_INHERIT, 0);
        } else {
            input = input_write = INVALID_HANDLE_VALUE;
        }
    } else {
        input = open_inheritable(input_path != NULL ? input_path : "NUL", 0);
    }
    if (program != NULL && line != NULL && input != INVALID_HANDLE_VALUE && error != INVALID_HANDLE_VALUE &&
        (batch == NULL || !is_unsafe_for_batch(batch, arguments))) {
        result = start_and_collect(program, line, input, error, input_text, input_length, input_write, out);
    } else if (input_write != INVALID_HANDLE_VALUE) {
        CloseHandle(input_write);
    }
    if (input != INVALID_HANDLE_VALUE) {
        CloseHandle(input);
    }
    if (error != INVALID_HANDLE_VALUE) {
        CloseHandle(error);
    }
    free(line);
    free(batch);
    free(program);
    return result;
}

/** The length of an environment entry's name; a leading `=` (cmd.exe's per-drive folders) is part of it. */
static size_t entry_name_length(const wchar_t *entry) {
    const wchar_t *equals = wcschr(entry + (entry[0] == L'='), L'=');
    return equals != NULL ? (size_t)(equals - entry) : wcslen(entry);
}

static int is_overridden(const wchar_t *entry, wchar_t *const *overrides, size_t count) {
    size_t length = entry_name_length(entry);
    size_t index;
    for (index = 0; index < count; index++) {
        if (entry_name_length(overrides[index]) == length && _wcsnicmp(entry, overrides[index], length) == 0) {
            return 1;
        }
    }
    return 0;
}

/** This process's environment with each of environment's variables replaced, as the block CreateProcess takes. */
static wchar_t *environment_block(const char *const *environment) {
    wchar_t *current = GetEnvironmentStringsW();
    size_t count = 0;
    size_t total = 1;
    size_t index;
    wchar_t **overrides;
    wchar_t *block;
    wchar_t *at;
    const wchar_t *entry;
    while (environment != NULL && environment[count] != NULL) {
        count++;
    }
    overrides = memory_allocate((count + 1) * sizeof *overrides);
    for (index = 0; index < count; index++) {
        overrides[index] = widen(environment[index]);
        if (overrides[index] == NULL) {
            overrides[index] = memory_allocate(sizeof **overrides);
            overrides[index][0] = L'\0';
        }
        total += wcslen(overrides[index]) + 1;
    }
    for (entry = current; entry != NULL && *entry != L'\0'; entry += wcslen(entry) + 1) {
        total += is_overridden(entry, overrides, count) ? 0 : wcslen(entry) + 1;
    }
    block = memory_allocate(total * sizeof *block);
    at = block;
    for (entry = current; entry != NULL && *entry != L'\0'; entry += wcslen(entry) + 1) {
        if (!is_overridden(entry, overrides, count)) {
            wcscpy(at, entry);
            at += wcslen(entry) + 1;
        }
    }
    for (index = 0; index < count; index++) {
        if (wcschr(overrides[index], L'=') != NULL) {
            wcscpy(at, overrides[index]);
            at += wcslen(overrides[index]) + 1;
        }
        free(overrides[index]);
    }
    *at = L'\0';
    free(overrides);
    if (current != NULL) {
        FreeEnvironmentStringsW(current);
    }
    return block;
}

/** Reads until every writer has closed the pipe; returns 1 when the deadline came first and the job was killed. */
static int collect_until(HANDLE job, HANDLE read_end, long timeout_milliseconds, growing_buffer *buffer) {
    ULONGLONG deadline = GetTickCount64() + (ULONGLONG)timeout_milliseconds;
    char chunk[65536];
    for (;;) {
        DWORD available = 0;
        DWORD read = 0;
        if (!PeekNamedPipe(read_end, NULL, 0, NULL, &available, NULL)) {
            return 0;
        }
        if (available > 0) {
            if (!ReadFile(read_end, chunk, available < sizeof chunk ? available : (DWORD)sizeof chunk, &read, NULL) ||
                read == 0) {
                return 0;
            }
            buffer_append(buffer, chunk, read);
            continue;
        }
        if (GetTickCount64() >= deadline) {
            TerminateJobObject(job, 1);
            return 1;
        }
        Sleep(10);
    }
}

/** @implNote The job holds every process the program starts, so a timeout kills a helper git started as well. */
static int start_bounded(const wchar_t *program, wchar_t *line, wchar_t *block, HANDLE input,
                         long timeout_milliseconds, process_output *out) {
    SECURITY_ATTRIBUTES attributes = {sizeof attributes, NULL, TRUE};
    STARTUPINFOW startup;
    PROCESS_INFORMATION process;
    HANDLE read_end;
    HANDLE write_end;
    HANDLE job = CreateJobObjectW(NULL, NULL);
    growing_buffer buffer = {NULL, 0, 0};
    DWORD exit_code = 0;
    int timed_out;
    if (job == NULL) {
        return PROCESS_NOT_STARTED;
    }
    if (!CreatePipe(&read_end, &write_end, &attributes, 0)) {
        CloseHandle(job);
        return PROCESS_NOT_STARTED;
    }
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    memset(&startup, 0, sizeof startup);
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input;
    startup.hStdOutput = write_end;
    startup.hStdError = write_end;
    if (!CreateProcessW(program, line, NULL, NULL, TRUE,
                        CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, block, NULL, &startup,
                        &process)) {
        CloseHandle(read_end);
        CloseHandle(write_end);
        CloseHandle(job);
        return PROCESS_NOT_STARTED;
    }
    AssignProcessToJobObject(job, process.hProcess);
    ResumeThread(process.hThread);
    CloseHandle(write_end);
    timed_out = collect_until(job, read_end, timeout_milliseconds, &buffer);
    CloseHandle(read_end);
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    CloseHandle(job);
    finish_output(&buffer, out);
    return timed_out ? PROCESS_TIMED_OUT : (int)exit_code;
}

static int run_bounded(const char *const *arguments, const char *const *environment, long timeout_milliseconds,
                       process_output *out) {
    wchar_t *program = find_on_path(arguments[0]);
    char *batch = program != NULL ? batch_path(program) : NULL;
    wchar_t *line = program != NULL && batch == NULL ? command_line(arguments, NULL) : NULL;
    wchar_t *block = line != NULL ? environment_block(environment) : NULL;
    HANDLE input = open_inheritable("NUL", 0);
    int result = PROCESS_NOT_STARTED;
    out->data = NULL;
    out->length = 0;
    if (block != NULL && input != INVALID_HANDLE_VALUE) {
        result = start_bounded(program, line, block, input, timeout_milliseconds, out);
    }
    if (input != INVALID_HANDLE_VALUE) {
        CloseHandle(input);
    }
    free(block);
    free(line);
    free(batch);
    free(program);
    return result;
}

#else

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

static int is_executable_file(const char *path) {
    struct stat status;
    return stat(path, &status) == 0 && S_ISREG(status.st_mode) && access(path, X_OK) == 0;
}

/**
 * The program's full path by PATH's order, as a new string, or NULL; a name holding a separator is taken as it is.
 * An empty or relative PATH entry is skipped: posix_spawnp would read an empty one as the working folder.
 */
static char *find_on_path(const char *name) {
    const char *path = getenv("PATH");
    const char *folder;
    if (strchr(name, '/') != NULL) {
        return memory_copy_string(name);
    }
    for (folder = path != NULL ? path : ""; *folder != '\0';) {
        size_t length = strcspn(folder, ":");
        if (length > 0 && folder[0] == '/') {
            char *candidate = memory_allocate(length + strlen(name) + 2);
            memcpy(candidate, folder, length);
            candidate[length] = '/';
            strcpy(candidate + length + 1, name);
            if (is_executable_file(candidate)) {
                return candidate;
            }
            free(candidate);
        }
        folder += length + (folder[length] == ':');
    }
    return NULL;
}

/** Standard input is input_pipe's read end when it is open, else input_path, else nothing. */
static int prepare_actions(posix_spawn_file_actions_t *actions, const char *input_path, const int input_pipe[2],
                           int pipe_ends[2]) {
    int input_set = input_pipe[0] >= 0
                        ? posix_spawn_file_actions_adddup2(actions, input_pipe[0], 0) != 0 ||
                              posix_spawn_file_actions_addclose(actions, input_pipe[0]) != 0 ||
                              posix_spawn_file_actions_addclose(actions, input_pipe[1]) != 0
                        : posix_spawn_file_actions_addopen(actions, 0, input_path != NULL ? input_path : "/dev/null",
                                                           O_RDONLY, 0) != 0;
    return input_set || posix_spawn_file_actions_adddup2(actions, pipe_ends[1], 1) != 0 ||
           posix_spawn_file_actions_addopen(actions, 2, "/dev/null", O_WRONLY, 0) != 0 ||
           posix_spawn_file_actions_addclose(actions, pipe_ends[0]) != 0 ||
           posix_spawn_file_actions_addclose(actions, pipe_ends[1]) != 0;
}

static void collect(int read_end, growing_buffer *buffer) {
    char chunk[65536];
    ssize_t read_count;
    while ((read_count = read(read_end, chunk, sizeof chunk)) > 0) {
        buffer_append(buffer, chunk, (size_t)read_count);
    }
}

static int wait_for(pid_t child) {
    int status = 0;
    while (waitpid(child, &status, 0) < 0) {
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
}

/** Writes the input and closes the pipe; a child that exits without reading it costs a write error, not a signal. */
static void write_input(int write_end, const char *input, size_t length) {
    struct sigaction ignore;
    struct sigaction previous;
    ssize_t written;
    memset(&ignore, 0, sizeof ignore);
    ignore.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &ignore, &previous);
    written = write(write_end, input, length);
    (void)written;
    close(write_end);
    sigaction(SIGPIPE, &previous, NULL);
}

static void close_pair(int pair[2]) {
    if (pair[0] >= 0) {
        close(pair[0]);
    }
    if (pair[1] >= 0) {
        close(pair[1]);
    }
}

static int run_process(const char *const *arguments, const char *input_path, const char *input_text,
                       size_t input_length, process_output *out) {
    posix_spawn_file_actions_t actions;
    int pipe_ends[2];
    int input_pipe[2] = {-1, -1};
    pid_t child;
    growing_buffer buffer = {NULL, 0, 0};
    int spawned;
    char *program = find_on_path(arguments[0]);
    out->data = NULL;
    out->length = 0;
    if (program == NULL) {
        return PROCESS_NOT_STARTED;
    }
    if (input_text != NULL && pipe(input_pipe) != 0) {
        free(program);
        return PROCESS_NOT_STARTED;
    }
    if (pipe(pipe_ends) != 0) {
        close_pair(input_pipe);
        free(program);
        return PROCESS_NOT_STARTED;
    }
    if (posix_spawn_file_actions_init(&actions) != 0 || prepare_actions(&actions, input_path, input_pipe, pipe_ends)) {
        close_pair(pipe_ends);
        close_pair(input_pipe);
        free(program);
        return PROCESS_NOT_STARTED;
    }
    spawned = posix_spawn(&child, program, &actions, NULL, (char *const *)arguments, environ);
    free(program);
    posix_spawn_file_actions_destroy(&actions);
    close(pipe_ends[1]);
    if (input_pipe[0] >= 0) {
        close(input_pipe[0]);
    }
    if (spawned != 0) {
        close(pipe_ends[0]);
        if (input_pipe[1] >= 0) {
            close(input_pipe[1]);
        }
        return PROCESS_NOT_STARTED;
    }
    if (input_pipe[1] >= 0) {
        write_input(input_pipe[1], input_text, input_length);
    }
    collect(pipe_ends[0], &buffer);
    close(pipe_ends[0]);
    finish_output(&buffer, out);
    return wait_for(child);
}


static int is_overridden(const char *entry, const char *const *environment) {
    size_t length = strcspn(entry, "=");
    size_t index;
    for (index = 0; environment != NULL && environment[index] != NULL; index++) {
        if (strcspn(environment[index], "=") == length && strncmp(entry, environment[index], length) == 0) {
            return 1;
        }
    }
    return 0;
}

/** This process's environment with each of environment's variables replaced; the strings are borrowed. */
static char **child_environment(const char *const *environment) {
    size_t count = 0;
    size_t made = 0;
    size_t index;
    char **variables;
    while (environ[count] != NULL) {
        count++;
    }
    for (index = 0; environment != NULL && environment[index] != NULL; index++) {
        count++;
    }
    variables = memory_allocate((count + 1) * sizeof *variables);
    for (index = 0; environ[index] != NULL; index++) {
        if (!is_overridden(environ[index], environment)) {
            variables[made++] = environ[index];
        }
    }
    for (index = 0; environment != NULL && environment[index] != NULL; index++) {
        if (strchr(environment[index], '=') != NULL) {
            variables[made++] = (char *)environment[index];
        }
    }
    variables[made] = NULL;
    return variables;
}

static long elapsed_milliseconds(const struct timespec *start) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long)(now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000;
}

/** Reads until every writer has closed the pipe; returns 1 when the deadline came first and the group was killed. */
static int collect_until(pid_t child, int read_end, long timeout_milliseconds, growing_buffer *buffer) {
    struct timespec start;
    char chunk[65536];
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        long left = timeout_milliseconds - elapsed_milliseconds(&start);
        struct pollfd poller;
        int ready;
        if (left <= 0) {
            kill(-child, SIGKILL);
            return 1;
        }
        poller.fd = read_end;
        poller.events = POLLIN;
        poller.revents = 0;
        ready = poll(&poller, 1, left < 100 ? (int)left : 100);
        if (ready > 0) {
            ssize_t read_count = read(read_end, chunk, sizeof chunk);
            if (read_count <= 0) {
                return 0;
            }
            buffer_append(buffer, chunk, (size_t)read_count);
        } else if (ready < 0 && errno != EINTR) {
            return 0;
        }
    }
}

static int prepare_bounded(posix_spawn_file_actions_t *actions, posix_spawnattr_t *attributes,
                           const int pipe_ends[2]) {
    return posix_spawn_file_actions_addopen(actions, 0, "/dev/null", O_RDONLY, 0) != 0 ||
           posix_spawn_file_actions_adddup2(actions, pipe_ends[1], 1) != 0 ||
           posix_spawn_file_actions_adddup2(actions, pipe_ends[1], 2) != 0 ||
           posix_spawn_file_actions_addclose(actions, pipe_ends[0]) != 0 ||
           posix_spawn_file_actions_addclose(actions, pipe_ends[1]) != 0 ||
           posix_spawnattr_setflags(attributes, POSIX_SPAWN_SETPGROUP) != 0 ||
           posix_spawnattr_setpgroup(attributes, 0) != 0;
}

/** @implNote The child leads a process group of its own, so a timeout kills a helper git started as well. */
static int run_bounded(const char *const *arguments, const char *const *environment, long timeout_milliseconds,
                       process_output *out) {
    posix_spawn_file_actions_t actions;
    posix_spawnattr_t attributes;
    int pipe_ends[2];
    pid_t child;
    growing_buffer buffer = {NULL, 0, 0};
    char **variables;
    int spawned;
    int timed_out;
    int exit_code;
    char *program = find_on_path(arguments[0]);
    out->data = NULL;
    out->length = 0;
    if (program == NULL) {
        return PROCESS_NOT_STARTED;
    }
    if (pipe(pipe_ends) != 0) {
        free(program);
        return PROCESS_NOT_STARTED;
    }
    if (posix_spawn_file_actions_init(&actions) != 0) {
        close_pair(pipe_ends);
        free(program);
        return PROCESS_NOT_STARTED;
    }
    if (posix_spawnattr_init(&attributes) != 0) {
        posix_spawn_file_actions_destroy(&actions);
        close_pair(pipe_ends);
        free(program);
        return PROCESS_NOT_STARTED;
    }
    variables = child_environment(environment);
    spawned = prepare_bounded(&actions, &attributes, pipe_ends)
                  ? -1
                  : posix_spawn(&child, program, &actions, &attributes, (char *const *)arguments, variables);
    free(variables);
    free(program);
    posix_spawn_file_actions_destroy(&actions);
    posix_spawnattr_destroy(&attributes);
    close(pipe_ends[1]);
    if (spawned != 0) {
        close(pipe_ends[0]);
        return PROCESS_NOT_STARTED;
    }
    timed_out = collect_until(child, pipe_ends[0], timeout_milliseconds, &buffer);
    close(pipe_ends[0]);
    finish_output(&buffer, out);
    exit_code = wait_for(child);
    return timed_out ? PROCESS_TIMED_OUT : exit_code;
}

#endif

static long processes_run = 0;

int process_run(const char *const *arguments, const char *input_path, process_output *out) {
    processes_run++;
    return run_process(arguments, input_path, NULL, 0, out);
}

int process_run_with_input(const char *const *arguments, const char *input, size_t input_length,
                           process_output *out) {
    processes_run++;
    return run_process(arguments, NULL, input, input_length, out);
}

int process_run_bounded(const char *const *arguments, const char *const *environment, long timeout_milliseconds,
                        process_output *out) {
    processes_run++;
    return run_bounded(arguments, environment, timeout_milliseconds, out);
}

long process_run_count(void) {
    return processes_run;
}

long process_own_id(void) {
#ifdef _WIN32
    return (long)GetCurrentProcessId();
#else
    return (long)getpid();
#endif
}

int process_is_alive(long process_id) {
#ifdef _WIN32
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)process_id);
    int alive;
    if (process == NULL) {
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    alive = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return alive;
#else
    return process_id > 0 && (kill((pid_t)process_id, 0) == 0 || errno == EPERM);
#endif
}
