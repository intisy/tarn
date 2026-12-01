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

static int start_and_collect(wchar_t *line, HANDLE input, HANDLE error, process_output *out) {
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
    if (!CreateProcessW(NULL, line, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &startup, &process)) {
        CloseHandle(read_end);
        CloseHandle(write_end);
        return PROCESS_NOT_STARTED;
    }
    CloseHandle(write_end);
    collect(read_end, &buffer);
    CloseHandle(read_end);
    WaitForSingleObject(process.hProcess, INFINITE);
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hProcess);
    CloseHandle(process.hThread);
    finish_output(&buffer, out);
    return (int)exit_code;
}

static int run_process(const char *const *arguments, const char *input_path, process_output *out) {
    wchar_t *line = command_line(arguments);
    HANDLE input = open_inheritable(input_path != NULL ? input_path : "NUL", 0);
    HANDLE error = open_inheritable("NUL", 1);
    int result = PROCESS_NOT_STARTED;
    out->data = NULL;
    out->length = 0;
    if (line != NULL && input != INVALID_HANDLE_VALUE && error != INVALID_HANDLE_VALUE) {
        result = start_and_collect(line, input, error, out);
    }
    if (input != INVALID_HANDLE_VALUE) {
        CloseHandle(input);
    }
    if (error != INVALID_HANDLE_VALUE) {
        CloseHandle(error);
    }
    free(line);
    return result;
}

#else

#include <fcntl.h>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

static int prepare_actions(posix_spawn_file_actions_t *actions, const char *input_path, int pipe_ends[2]) {
    return posix_spawn_file_actions_init(actions) != 0 ||
           posix_spawn_file_actions_addopen(actions, 0, input_path != NULL ? input_path : "/dev/null", O_RDONLY, 0) !=
               0 ||
           posix_spawn_file_actions_adddup2(actions, pipe_ends[1], 1) != 0 ||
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

static int run_process(const char *const *arguments, const char *input_path, process_output *out) {
    posix_spawn_file_actions_t actions;
    int pipe_ends[2];
    pid_t child;
    growing_buffer buffer = {NULL, 0, 0};
    int spawned;
    out->data = NULL;
    out->length = 0;
    if (pipe(pipe_ends) != 0) {
        return PROCESS_NOT_STARTED;
    }
    if (prepare_actions(&actions, input_path, pipe_ends)) {
        close(pipe_ends[0]);
        close(pipe_ends[1]);
        return PROCESS_NOT_STARTED;
    }
    spawned = posix_spawnp(&child, arguments[0], &actions, NULL, (char *const *)arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(pipe_ends[1]);
    if (spawned != 0) {
        close(pipe_ends[0]);
        return PROCESS_NOT_STARTED;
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
    return run_process(arguments, input_path, out);
}

long process_run_count(void) {
    return processes_run;
}
