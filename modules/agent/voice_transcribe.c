#define _POSIX_C_SOURCE 200809L
#include "voice_ipc.h"

#include <curl/curl.h>
#include <json-c/json.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define WAV_HEADER_BYTES 44
#define WAV_FILENAME "dictation.wav"
#define WAV_MEDIA_TYPE "audio/wav"
#define JSON_FILE_FIELD "file"
#define JSON_FORMAT_FIELD "response_format"
#define JSON_FORMAT "json"
#define JSON_TEXT_FIELD "text"
#define HTTP_BODY_CAP (VOICE_TEXT_CAP * 6 + 256)

typedef struct {
    char data[HTTP_BODY_CAP];
    size_t len;
} Http_Body;

static size_t receive_body(char *data, size_t size, size_t count, void *context) {
    Http_Body *body = context;
    if (size && count > (sizeof body->data - body->len) / size) return 0;
    size_t bytes = size * count;
    memcpy(body->data + body->len, data, bytes);
    body->len += bytes;
    return bytes;
}

static void write_le(unsigned char *dst, uint32_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        dst[i] = (unsigned char)value;
        value >>= 8;
    }
}

static void wav_header(unsigned char *wav, uint32_t bytes) {
    memcpy(wav, "RIFF", 4);
    write_le(wav + 4, bytes + WAV_HEADER_BYTES - 8, 4);
    memcpy(wav + 8, "WAVEfmt ", 8);
    write_le(wav + 16, 16, 4);
    write_le(wav + 20, 1, 2); // integer PCM
    write_le(wav + 22, VOICE_CHANNELS, 2);
    write_le(wav + 24, VOICE_SAMPLE_RATE, 4);
    write_le(wav + 28, VOICE_SAMPLE_RATE * VOICE_CHANNELS * VOICE_SAMPLE_BYTES, 4);
    write_le(wav + 32, VOICE_CHANNELS * VOICE_SAMPLE_BYTES, 2);
    write_le(wav + 34, 8 * VOICE_SAMPLE_BYTES, 2);
    memcpy(wav + 36, "data", 4);
    write_le(wav + 40, bytes, 4);
}

static const char *transcribe(const unsigned char *wav, size_t len, Voice_Reply *reply) {
    const char *error = "Could not set up transcription request.";
    CURL *curl = curl_easy_init();
    if (!curl) return error;
    curl_mime *form = curl_mime_init(curl);
    curl_mimepart *file = form ? curl_mime_addpart(form) : NULL;
    curl_mimepart *format = form ? curl_mime_addpart(form) : NULL;
    Http_Body body = {0};
    if (file && format &&
        curl_mime_name(file, JSON_FILE_FIELD) == CURLE_OK &&
        curl_mime_filename(file, WAV_FILENAME) == CURLE_OK &&
        curl_mime_type(file, WAV_MEDIA_TYPE) == CURLE_OK &&
        curl_mime_data(file, (const char *)wav, len) == CURLE_OK &&
        curl_mime_name(format, JSON_FORMAT_FIELD) == CURLE_OK &&
        curl_mime_data(format, JSON_FORMAT, CURL_ZERO_TERMINATED) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_URL, VOICE_ENDPOINT) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_PROXY, "") == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, VOICE_HTTP_TIMEOUT) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_MIMEPOST, form) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive_body) == CURLE_OK &&
        curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body) == CURLE_OK) {
        CURLcode result = curl_easy_perform(curl);
        long status = 0;
        if (result != CURLE_OK) {
            snprintf(reply->text, sizeof reply->text, "Transcription request failed: %s", curl_easy_strerror(result));
            error = reply->text;
        } else if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status != 200) {
            snprintf(reply->text, sizeof reply->text, "Transcription API returned HTTP %ld.", status);
            error = reply->text;
        } else {
            error = "Invalid transcription response.";
            struct json_tokener *parser = json_tokener_new();
            if (parser) {
                json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
                struct json_object *root = json_tokener_parse_ex(parser, body.data, (int)body.len);
                struct json_object *text;
                if (json_tokener_get_error(parser) == json_tokener_success &&
                    json_object_object_get_ex(root, JSON_TEXT_FIELD, &text) && json_object_is_type(text, json_type_string)) {
                    size_t length = (size_t)json_object_get_string_len(text);
                    const char *value = json_object_get_string(text);
                    if (length < sizeof reply->text && !memchr(value, '\0', length)) {
                        memcpy(reply->text, value, length + 1);
                        error = NULL;
                    }
                }
                if (root) json_object_put(root);
                json_tokener_free(parser);
            }
        }
    }
    curl_easy_cleanup(curl);
    curl_mime_free(form);
    return error;
}

int main(void) {
    unsigned char wav[WAV_HEADER_BYTES + VOICE_CHUNK_BYTES];
    ssize_t bytes = recv(STDIN_FILENO, wav + WAV_HEADER_BYTES, VOICE_CHUNK_BYTES, MSG_TRUNC);
    if (bytes <= 0 || bytes > VOICE_CHUNK_BYTES || bytes % VOICE_SAMPLE_BYTES) return 1;
    wav_header(wav, (uint32_t)bytes);
    Voice_Reply reply = {0};
    const char *error = transcribe(wav, WAV_HEADER_BYTES + (size_t)bytes, &reply);
    if (error && error != reply.text) snprintf(reply.text, sizeof reply.text, "%s", error);
    reply.ok = !error;
    return send(STDIN_FILENO, &reply, sizeof reply, MSG_NOSIGNAL) == (ssize_t)sizeof reply ? 0 : 1;
}
