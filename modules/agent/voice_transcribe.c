#include "voice_transcribe.h"

#include <curl/curl.h>
#include <json-c/json.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WAV_HEADER_BYTES 44
#define WAV_FILENAME "dictation.wav"
#define WAV_MEDIA_TYPE "audio/wav"
#define JSON_FILE_FIELD "file"
#define JSON_FORMAT_FIELD "response_format"
#define JSON_FORMAT "json"
#define JSON_TEXT_FIELD "text"
#define HTTP_BODY_CAP (VOICE_TEXT_CAP * 6 + 256)

struct Voice_Transcription {
    CURLM *multi;
    CURL *easy;
    curl_mime *form;
    char body[HTTP_BODY_CAP];
    size_t len;
};

static size_t receive_body(char *data, size_t size, size_t count, void *context) {
    Voice_Transcription *v = context;
    if (size && count > (sizeof v->body - v->len) / size) return 0;
    size_t bytes = size * count;
    memcpy(v->body + v->len, data, bytes);
    v->len += bytes;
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

void voice_transcription_cancel(Voice_Transcription **request) {
    Voice_Transcription *v = *request;
    if (!v) return;
    if (v->multi) curl_multi_remove_handle(v->multi, v->easy);
    if (v->easy) curl_easy_cleanup(v->easy);
    curl_mime_free(v->form);
    if (v->multi) curl_multi_cleanup(v->multi);
    free(v);
    curl_global_cleanup();
    *request = NULL;
}

Voice_Transcription *voice_transcription_start(const unsigned char *pcm, size_t bytes) {
    if (!bytes || bytes > VOICE_CHUNK_BYTES || bytes % VOICE_SAMPLE_BYTES) return NULL;
    Voice_Transcription *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        free(v);
        return NULL;
    }

    unsigned char wav[WAV_HEADER_BYTES + VOICE_CHUNK_BYTES];
    wav_header(wav, (uint32_t)bytes);
    memcpy(wav + WAV_HEADER_BYTES, pcm, bytes);
    v->easy = curl_easy_init();
    if (v->easy) v->form = curl_mime_init(v->easy);
    curl_mimepart *file = v->form ? curl_mime_addpart(v->form) : NULL;
    curl_mimepart *format = v->form ? curl_mime_addpart(v->form) : NULL;
    // The endpoint is a numeric loopback address. Disable proxies to avoid DNS.
    if (file && format &&
        curl_mime_name(file, JSON_FILE_FIELD) == CURLE_OK &&
        curl_mime_filename(file, WAV_FILENAME) == CURLE_OK &&
        curl_mime_type(file, WAV_MEDIA_TYPE) == CURLE_OK &&
        curl_mime_data(file, (const char *)wav, WAV_HEADER_BYTES + bytes) == CURLE_OK &&
        curl_mime_name(format, JSON_FORMAT_FIELD) == CURLE_OK &&
        curl_mime_data(format, JSON_FORMAT, CURL_ZERO_TERMINATED) == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_URL, VOICE_ENDPOINT) == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_PROXY, "") == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_NOSIGNAL, 1L) == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_TIMEOUT, VOICE_HTTP_TIMEOUT) == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_MIMEPOST, v->form) == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_WRITEFUNCTION, receive_body) == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_WRITEDATA, v) == CURLE_OK) {
        CURLM *multi = curl_multi_init();
        if (multi && curl_multi_add_handle(multi, v->easy) == CURLM_OK) {
            v->multi = multi;
            return v;
        }
        if (multi) curl_multi_cleanup(multi);
    }
    voice_transcription_cancel(&v);
    return NULL;
}

static bool parse_response(const Voice_Transcription *v, Voice_Reply *reply) {
    struct json_tokener *parser = json_tokener_new();
    if (!parser) return false;
    json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    struct json_object *root = json_tokener_parse_ex(parser, v->body, (int)v->len);
    struct json_object *text;
    bool ok = false;
    if (json_tokener_get_error(parser) == json_tokener_success &&
        json_object_object_get_ex(root, JSON_TEXT_FIELD, &text) && json_object_is_type(text, json_type_string)) {
        size_t length = (size_t)json_object_get_string_len(text);
        const char *value = json_object_get_string(text);
        if (length < sizeof reply->text && !memchr(value, '\0', length)) {
            memcpy(reply->text, value, length + 1);
            ok = true;
        }
    }
    if (root) json_object_put(root);
    json_tokener_free(parser);
    return ok;
}

const char *voice_transcription_poll(Voice_Transcription **request, Voice_Reply *reply) {
    Voice_Transcription *v = *request;
    if (!v) return NULL;
    int running;
    CURLMcode pump = curl_multi_perform(v->multi, &running);
    if (pump == CURLM_OK && running) return NULL;

    const char *error = reply->text;
    int pending;
    CURLMsg *message = pump == CURLM_OK ? curl_multi_info_read(v->multi, &pending) : NULL;
    long status = 0;
    if (pump != CURLM_OK) {
        snprintf(reply->text, sizeof reply->text, "Transcription request failed: %s", curl_multi_strerror(pump));
    } else if (!message || message->msg != CURLMSG_DONE) {
        error = "Transcription request ended without a result.";
    } else if (message->data.result != CURLE_OK) {
        snprintf(reply->text, sizeof reply->text, "Transcription request failed: %s",
                 curl_easy_strerror(message->data.result));
    } else if (curl_easy_getinfo(v->easy, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK || status != 200) {
        snprintf(reply->text, sizeof reply->text, "Transcription API returned HTTP %ld.", status);
    } else if (!parse_response(v, reply)) {
        error = "Invalid transcription response.";
    } else {
        reply->ok = true;
        error = NULL;
    }
    voice_transcription_cancel(request);
    return error;
}
