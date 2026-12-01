/*
 * A stand-in for curl that tarn's hosts tests put first on PATH: it appends its argument list to
 * TARN_STUB_CURL_LOG and its standard input to TARN_STUB_CURL_INPUT, and answers the URL it was given from the folder
 * TARN_STUB_CURL_ANSWERS: the file named after the URL, every character but a letter or digit turned into `_`, with
 * `.json` for the body, `.status` for the HTTP status (200 when absent, 404 with `{}` when neither exists) and `.headers`
 * for header lines. Like `curl --include -w "\n%{http_code}"` it prints the status line and headers, a blank line,
 * the body, a newline and the status.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

static void append_file(const char *path, const char *text, size_t length) {
    FILE *file = path != NULL ? fopen(path, "ab") : NULL;
    if (file != NULL) {
        fwrite(text, 1, length, file);
        fclose(file);
    }
}

static char *read_all(FILE *file, size_t *length) {
    size_t capacity = 4096;
    char *data = malloc(capacity);
    size_t got;
    *length = 0;
    while (data != NULL && (got = fread(data + *length, 1, capacity - *length, file)) > 0) {
        *length += got;
        if (*length == capacity) {
            char *grown = realloc(data, capacity * 2);
            if (grown == NULL) {
                break;
            }
            data = grown;
            capacity *= 2;
        }
    }
    return data;
}

static char *answer_path(const char *folder, const char *url, const char *suffix) {
    size_t length = strlen(folder) + strlen(url) + strlen(suffix) + 2;
    char *path = malloc(length);
    char *at;
    size_t index;
    if (path == NULL) {
        return NULL;
    }
    snprintf(path, length, "%s/", folder);
    at = path + strlen(path);
    for (index = 0; url[index] != '\0'; index++) {
        char character = url[index];
        int keep = (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
                   (character >= '0' && character <= '9');
        *at++ = keep ? character : '_';
    }
    strcpy(at, suffix);
    return path;
}

int main(int argument_count, char **arguments) {
    const char *folder = getenv("TARN_STUB_CURL_ANSWERS");
    const char *url = NULL;
    char *input;
    size_t input_length;
    int index;
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    for (index = 1; index < argument_count; index++) {
        append_file(getenv("TARN_STUB_CURL_LOG"), arguments[index], strlen(arguments[index]));
        append_file(getenv("TARN_STUB_CURL_LOG"), index + 1 < argument_count ? "|" : "\n", 1);
        if (strncmp(arguments[index], "https://", 8) == 0) {
            url = arguments[index];
        }
    }
    input = read_all(stdin, &input_length);
    append_file(getenv("TARN_STUB_CURL_INPUT"), input != NULL ? input : "", input != NULL ? input_length : 0);
    free(input);
    if (folder == NULL || url == NULL) {
        return 2;
    }
    {
        char *body_path = answer_path(folder, url, ".json");
        char *status_path = answer_path(folder, url, ".status");
        char *headers_path = answer_path(folder, url, ".headers");
        FILE *body = body_path != NULL ? fopen(body_path, "rb") : NULL;
        FILE *status = status_path != NULL ? fopen(status_path, "rb") : NULL;
        FILE *headers = headers_path != NULL ? fopen(headers_path, "rb") : NULL;
        char code[16] = "200";
        if (status != NULL) {
            if (fgets(code, sizeof code, status) == NULL) {
                strcpy(code, "200");
            }
            code[strcspn(code, "\r\n")] = '\0';
            fclose(status);
        } else if (body == NULL) {
            strcpy(code, "404");
        }
        printf("HTTP/1.1 %s Stub\r\n", code);
        if (headers != NULL) {
            size_t length;
            char *data = read_all(headers, &length);
            fwrite(data, 1, length, stdout);
            free(data);
            fclose(headers);
        }
        fputs("\r\n", stdout);
        if (body != NULL) {
            size_t length;
            char *data = read_all(body, &length);
            fwrite(data, 1, length, stdout);
            free(data);
            fclose(body);
        } else if (status == NULL) {
            fputs("{}", stdout);
        }
        printf("\n%s", code);
        free(body_path);
        free(status_path);
        free(headers_path);
    }
    return 0;
}
