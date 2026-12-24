#include "voice_transcribe.h"
#include "agent_workspace.h"
#include "platform.h"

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
#define FORM_MODEL_FIELD "model"
#define OFFICE_VOICE_DEFAULT_URL "http://127.0.0.1:10301/inference"
#define VOICE_SETTINGS_FILE "voice.json"
#define VOICE_SETTINGS_TEMP "voice.json.tmp"
#define VOICE_SETTINGS_LOCK "voice.lock"
#define VOICE_SETTINGS_LIMIT (6 * sizeof(Voice_Settings) + 128)
#define VOICE_URL_KEY "url"
#define VOICE_MODEL_KEY "model"
#define VOICE_KEY_ENV_KEY "keyEnv"
#define HTTP_SCHEME "http"
#define HTTPS_SCHEME "https"
#define HTTP_BODY_CAP (VOICE_TEXT_CAP * 6 + 256)

struct Voice_Transcription {
    CURLM *multi;
    CURL *easy;
    curl_mime *form;
    char body[HTTP_BODY_CAP];
    size_t len;
};

const char *voice_settings_error(const Voice_Settings *settings) {
    if (settings->url[0]) {
        CURLU *url = curl_url();
        char *scheme = NULL, *host = NULL;
        bool valid = url && curl_url_set(url, CURLUPART_URL, settings->url, CURLU_DISALLOW_USER) == CURLUE_OK &&
                     curl_url_get(url, CURLUPART_SCHEME, &scheme, 0) == CURLUE_OK &&
                     (!strcmp(scheme, HTTP_SCHEME) || !strcmp(scheme, HTTPS_SCHEME)) &&
                     curl_url_get(url, CURLUPART_HOST, &host, 0) == CURLUE_OK;
        curl_free(host);
        curl_free(scheme);
        curl_url_cleanup(url);
        if (!valid) return "Enter an HTTP or HTTPS endpoint URL without credentials.";
    }
    if (settings->key_env[0] &&
        (strspn(settings->key_env, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != strlen(settings->key_env) ||
         (settings->key_env[0] >= '0' && settings->key_env[0] <= '9')))
        return "Enter an environment variable name for the API key.";
    return NULL;
}

const char *voice_service_unavailable(const Voice_Settings *settings) {
    if (!settings->url[0]) return "Speech-to-text endpoint not configured.";
    const char *error = voice_settings_error(settings);
    if (error) return error;
    if (settings->key_env[0]) {
        const char *token = getenv(settings->key_env);
        if (!token || !*token) return "The API key environment variable is empty or missing.";
        if (strpbrk(token, "\r\n")) return "The API key contains a line break.";
    }
    return NULL;
}

static bool read_setting(struct json_object *root, const char *key, char *out, size_t cap) {
    struct json_object *field;
    if (!json_object_object_get_ex(root, key, &field) || !json_object_is_type(field, json_type_string)) return false;
    const char *text = json_object_get_string(field);
    size_t len = (size_t)json_object_get_string_len(field);
    if (len >= cap || memchr(text, '\0', len)) return false;
    memcpy(out, text, len + 1);
    return true;
}

static bool parse_settings(const char *data, size_t size, Voice_Settings *loaded) {
    struct json_tokener *parser = json_tokener_new();
    if (parser) json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
    struct json_object *root = parser ? json_tokener_parse_ex(parser, data, (int)size) : NULL;
    bool ok = root && json_tokener_get_error(parser) == json_tokener_success &&
              json_tokener_get_parse_end(parser) == size &&
              read_setting(root, VOICE_URL_KEY, loaded->url, sizeof loaded->url) &&
              read_setting(root, VOICE_MODEL_KEY, loaded->model, sizeof loaded->model) &&
              read_setting(root, VOICE_KEY_ENV_KEY, loaded->key_env, sizeof loaded->key_env) &&
              !voice_settings_error(loaded);
    json_object_put(root);
    if (parser) json_tokener_free(parser);
    return ok;
}

static bool write_settings(Platform_State *state, const Voice_Settings *settings) {
    struct json_object *root = json_object_new_object();
    bool ok = root != NULL;
    const struct { const char *key, *value; } fields[] = {
        {VOICE_URL_KEY, settings->url}, {VOICE_MODEL_KEY, settings->model}, {VOICE_KEY_ENV_KEY, settings->key_env},
    };
    for (size_t i = 0; ok && i < sizeof fields / sizeof *fields; ++i) {
        struct json_object *value = json_object_new_string(fields[i].value);
        ok = value && json_object_object_add(root, fields[i].key, value) == 0;
        if (!ok) json_object_put(value);
    }
    const char *data = ok ? json_object_to_json_string_ext(root, JSON_C_TO_STRING_PLAIN) : NULL;
    ok = data && platform_state_replace(state, VOICE_SETTINGS_FILE, VOICE_SETTINGS_TEMP, data, strlen(data));
    json_object_put(root);
    return ok;
}

static const char *seed_office_settings(Platform_State *state, Voice_Settings *loaded) {
    *loaded = (Voice_Settings){.url = OFFICE_VOICE_DEFAULT_URL};
    char *source;
    size_t size;
    if (!agent_read_clanker_setting(VOICE_SETTINGS_FILE, &source, &size, VOICE_SETTINGS_LIMIT))
        return "Could not read the Clanker dictation settings. Using the default endpoint.";
    if (!source)
        return write_settings(state, loaded) ? NULL : "Could not save the default Office dictation settings.";

    Voice_Settings imported = {0};
    bool valid = parse_settings(source, size, &imported);
    bool saved = valid && platform_state_replace(state, VOICE_SETTINGS_FILE, VOICE_SETTINGS_TEMP, source, size);
    free(source);
    if (!valid) return "The Clanker dictation settings are invalid. Using the default endpoint.";
    if (!saved) return "Could not copy the Clanker dictation settings. Using the default endpoint.";
    *loaded = imported;
    return NULL;
}

bool voice_settings_load(const char *app, Voice_Settings *settings, const char **warning) {
    if (warning) *warning = NULL;
    Platform_State *state = platform_state_open(app, NULL, VOICE_SETTINGS_LOCK);
    if (!state) return false;
    char *data;
    size_t size;
    Voice_Settings loaded = {0};
    bool ok = platform_state_read(state, VOICE_SETTINGS_FILE, &data, &size, VOICE_SETTINGS_LIMIT);
    if (ok && data) {
        ok = parse_settings(data, size, &loaded);
        free(data);
    } else if (ok && strcmp(app, AGENT_OFFICE_STATE_DIRECTORY) == 0) {
        const char *issue = seed_office_settings(state, &loaded);
        if (warning) *warning = issue;
    }
    platform_state_close(state);
    if (ok) *settings = loaded;
    return ok;
}

bool voice_settings_save(const char *app, const Voice_Settings *settings) {
    if (voice_settings_error(settings)) return false;
    Platform_State *state = platform_state_open(app, NULL, VOICE_SETTINGS_LOCK);
    if (!state) return false;
    bool ok = write_settings(state, settings);
    platform_state_close(state);
    return ok;
}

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

Voice_Transcription *voice_transcription_start(const Voice_Settings *settings, const unsigned char *pcm, size_t bytes) {
    if (!bytes || bytes > VOICE_CHUNK_BYTES || bytes % VOICE_SAMPLE_BYTES ||
        voice_service_unavailable(settings)) return NULL;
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
    curl_mimepart *model = v->form && settings->model[0] ? curl_mime_addpart(v->form) : NULL;
    const char *key = settings->key_env[0] ? getenv(settings->key_env) : NULL;
    if (file && format &&
        curl_mime_name(file, JSON_FILE_FIELD) == CURLE_OK &&
        curl_mime_filename(file, WAV_FILENAME) == CURLE_OK &&
        curl_mime_type(file, WAV_MEDIA_TYPE) == CURLE_OK &&
        curl_mime_data(file, (const char *)wav, WAV_HEADER_BYTES + bytes) == CURLE_OK &&
        curl_mime_name(format, JSON_FORMAT_FIELD) == CURLE_OK &&
        curl_mime_data(format, JSON_FORMAT, CURL_ZERO_TERMINATED) == CURLE_OK &&
        (!settings->model[0] || (model && curl_mime_name(model, FORM_MODEL_FIELD) == CURLE_OK &&
                                curl_mime_data(model, settings->model, CURL_ZERO_TERMINATED) == CURLE_OK)) &&
        (!key || (curl_easy_setopt(v->easy, CURLOPT_HTTPAUTH, (long)CURLAUTH_BEARER) == CURLE_OK &&
                  curl_easy_setopt(v->easy, CURLOPT_XOAUTH2_BEARER, key) == CURLE_OK)) &&
        curl_easy_setopt(v->easy, CURLOPT_URL, settings->url) == CURLE_OK &&
        curl_easy_setopt(v->easy, CURLOPT_PROTOCOLS_STR, HTTP_SCHEME "," HTTPS_SCHEME) == CURLE_OK &&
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
        json_tokener_get_parse_end(parser) == v->len &&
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
        if (status == 401 || status == 403)
            snprintf(reply->text, sizeof reply->text, "Speech-to-text authentication failed (HTTP %ld).", status);
        else snprintf(reply->text, sizeof reply->text, "Transcription API returned HTTP %ld.", status);
    } else if (!parse_response(v, reply)) {
        error = "Invalid transcription response.";
    } else {
        reply->ok = true;
        error = NULL;
    }
    voice_transcription_cancel(request);
    return error;
}

void voice_validation_start(Voice_Validation *validation, const Voice_Settings *settings) {
    if (validation->request) return;
    static const unsigned char silence[VOICE_SAMPLE_RATE * VOICE_CHANNELS * VOICE_SAMPLE_BYTES] = {0};
    validation->ready = false;
    const char *error = voice_service_unavailable(settings);
    if (!error) validation->request = voice_transcription_start(settings, silence, sizeof silence);
    snprintf(validation->error, sizeof validation->error, "%s", error ? error :
             validation->request ? "" : "Could not start the speech-to-text check.");
}

void voice_validation_poll(Voice_Validation *validation) {
    Voice_Reply reply = {0};
    const char *error = voice_transcription_poll(&validation->request, &reply);
    if (error || reply.ok) {
        validation->ready = reply.ok;
        snprintf(validation->error, sizeof validation->error, "%s", error ? error : "");
    }
}
