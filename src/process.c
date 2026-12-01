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

static wchar_t *command_line(const char *const *arguments) {
    growing_buffer line = {NULL, 0, 0};
    size_t index;
    wchar_t *wide;
    for (index = 0; arguments[index] != NULL; index++) {
        if (index > 0) {
            buffer_append(&line, " ", 1);
        }
        append_quoted(&line, arguments[index]);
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

/**
 * The program's full path by PATH's order, as a new string, or NULL; a name holding a separator is taken as it is.
 * @implNote CreateProcess looks in the system folders before PATH, so a program there, such as curl in System32,
 * would win over one earlier on PATH; resolving here keeps PATH's order.
 */
static wchar_t *find_on_path(const char *name) {
    wchar_t *wide_name = widen(name);
    DWORD length;
    wchar_t *path;
    wchar_t *folder;
    wchar_t *context = NULL;
    wchar_t *found = NULL;
    if (wide_name == NULL || strchr(name, '/') != NULL || strchr(name, '\\') != NULL) {
        return wide_name;
    }
    length = GetEnvironmentVariableW(L"PATH", NULL, 0);
    path = memory_allocate(((size_t)length + 1) * sizeof *path);
    path[0] = L'\0';
    GetEnvironmentVariableW(L"PATH", path, length + 1);
    for (folder = wcstok(path, L";", &context); folder != NULL && found == NULL; folder = wcstok(NULL, L";", &context)) {
        size_t size = wcslen(folder) + wcslen(wide_name) + 6;
        wchar_t *candidate = memory_allocate(size * sizeof *candidate);
        DWORD attributes;
        swprintf(candidate, size, L"%ls\\%ls.exe", folder, wide_name);
        attributes = GetFileAttributesW(candidate);
        if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            found = candidate;
        } else {
            free(candidate);
        }
    }
    free(path);
    free(wide_name);
    return found;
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
    wchar_t *line = command_line(arguments);
    HANDLE input = INVALID_HANDLE_VALUE;
    HANDLE input_write = INVALID_HANDLE_VALUE;
    HANDLE error = open_inheritable("NUL", 1);
    int result = PROCESS_NOT_STARTED;
    out->data = NULL;
    out->length = 0;
    if (input_text != NULL) {
        if (CreatePipe(&input, &input_write, &attributes, 0)) {
            SetHandleInformation(input_write, HANDLE_FLAG_INHERIT, 0);
        } else {
            input = input_write = INVALID_HANDLE_VALUE;
        }
    } else {
        input = open_inheritable(input_path != NULL ? input_path : "NUL", 0);
    }
    if (program != NULL && line != NULL && input != INVALID_HANDLE_VALUE && error != INVALID_HANDLE_VALUE) {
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
    free(program);
    return result;
}

#else

#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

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
    out->data = NULL;
    out->length = 0;
    if (input_text != NULL && pipe(input_pipe) != 0) {
        return PROCESS_NOT_STARTED;
    }
    if (pipe(pipe_ends) != 0) {
        close_pair(input_pipe);
        return PROCESS_NOT_STARTED;
    }
    if (posix_spawn_file_actions_init(&actions) != 0 || prepare_actions(&actions, input_path, input_pipe, pipe_ends)) {
        close_pair(pipe_ends);
        close_pair(input_pipe);
        return PROCESS_NOT_STARTED;
    }
    spawned = posix_spawnp(&child, arguments[0], &actions, NULL, (char *const *)arguments, environ);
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

long process_run_count(void) {
    return processes_run;
}
