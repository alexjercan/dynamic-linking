#define _POSIX_C_SOURCE 200809L
#include "chat_settings.h"

#include "agent_manager.h"

#include <errno.h>
#include <string.h>

#define VOICE_MICROPHONE_TIMEOUT_MS 3000

static void voice_microphone_stop(Voice_Microphone_Check *check, bool wait) {
    check->queued = false;
    if (check->checking) {
        voice_recorder_stop(check->recorder, true);
        voice_recorder_close_output(check->recorder);
        check->checking = false;
    }
    voice_recorder_reap(&check->recorder, wait);
}

static void voice_microphone_start(Voice_Microphone_Check *check) {
    if (check->checking) return;
    check->queued = false;
    check->recorder_error = voice_capture_unavailable();
    check->recorder_name = check->recorder_error ? NULL : VOICE_RECORDER_NAME;
    check->ready = false;
    check->bytes = 0;
    check->microphone_error = "Microphone not detected. Check the default audio input.";
    if (check->recorder_error) {
        check->microphone_error = "Install the recorder to check the microphone.";
        return;
    }
    if (!voice_recorder_reap(&check->recorder, false)) {
        check->queued = true;
        return;
    }
    int64_t now = platform_monotonic_ms();
    if (now < 0 || !(check->recorder = voice_recorder_open(PLATFORM_STDERR_NULL))) {
#ifdef _WIN32
        check->microphone_error = "Could not open the default microphone. Check Windows microphone access and input settings.";
#else
        check->recorder_error = "Could not start the audio recorder.";
#endif
        return;
    }
    check->checking = true;
    check->deadline = now + VOICE_MICROPHONE_TIMEOUT_MS;
}

static void voice_microphone_poll(Voice_Microphone_Check *check) {
    if (!check->checking) {
        if (voice_recorder_reap(&check->recorder, false) && check->queued) {
            check->queued = false;
            voice_microphone_start(check);
        }
        return;
    }
    // Audio is discarded locally. Reading a complete sample confirms that the
    // same input used by dictation can deliver audio, including from a quiet mic.
    unsigned char sample[VOICE_SAMPLE_BYTES];
    ptrdiff_t bytes = voice_recorder_read(check->recorder, sample, sizeof sample - check->bytes);
    if (bytes > 0) {
        check->bytes += (size_t)bytes;
        if (check->bytes == sizeof sample) {
            check->ready = true;
            check->microphone_error = NULL;
            voice_microphone_stop(check, false);
        }
        return;
    }
    int64_t now = platform_monotonic_ms();
    if (bytes == 0 || (errno != EAGAIN && errno != EINTR) || now < 0 || now >= check->deadline)
        voice_microphone_stop(check, false);
}

void chat_settings_load(Chat_Settings *settings) {
    settings->speech_read = voice_settings_load(&settings->speech);
    settings->models_error = model_catalog_load(&settings->models);
}

void chat_settings_refresh(Chat_Settings *settings, bool pi_available) {
    settings->models_error = model_catalog_load(&settings->models);
    connections_start(&settings->accounts, pi_available && !settings->models_error ?
                      &settings->models.lists[MODEL_HARNESS_PI] : NULL);
    chat_settings_refresh_voice(settings);
}

void chat_settings_refresh_voice(Chat_Settings *settings) {
    voice_microphone_start(&settings->microphone);
    voice_validation_start(&settings->validation, &settings->speech);
}

void chat_settings_close_view(Chat_Settings *settings) {
    voice_microphone_stop(&settings->microphone, false);
}

void chat_settings_poll(Chat_Settings *settings) {
    connections_pump(&settings->accounts);
    voice_microphone_poll(&settings->microphone);
    voice_validation_poll(&settings->validation);
}

void chat_settings_shutdown(Chat_Settings *settings) {
    connections_destroy(&settings->accounts);
    voice_microphone_stop(&settings->microphone, true);
    voice_transcription_cancel(&settings->validation.request);
}

const char *chat_settings_save_model(Chat_Settings *settings, Model_Harness harness,
                                     const char *id, const char *label, bool pi_available) {
    const char *error = model_catalog_change(&settings->models, harness, id, label);
    if (!error) connections_check_pi(&settings->accounts, pi_available ? &settings->models.lists[MODEL_HARNESS_PI] : NULL);
    return error;
}

const char *chat_settings_save_speech(Chat_Settings *settings, const Voice_Settings *draft) {
    const char *error = voice_settings_error(draft);
    if (error) return error;
    if (!voice_settings_save(draft)) return "Could not save speech-to-text settings.";
    settings->speech = *draft;
    settings->speech_read = true;
    voice_validation_start(&settings->validation, &settings->speech);
    voice_microphone_start(&settings->microphone);
    return NULL;
}

Settings_Health chat_settings_provider_health(const Chat_Settings *settings, const char *id,
                                              const char *missing, const ConnectionAccount *account) {
    if (missing) return (Settings_Health){.issue = missing};
    bool pi = strcmp(id, AGENT_PROVIDER_PI) == 0;
    if (pi && settings->models_error) return (Settings_Health){.issue = settings->models_error};
    if (pi && !settings->models.lists[MODEL_HARNESS_PI].count)
        return (Settings_Health){.issue = "Add a Pi model in Settings."};
    switch (account->status) {
    case CONNECTION_CONNECTED:
        return (Settings_Health){0};
    case CONNECTION_CHECKING:
        return (Settings_Health){.issue = pi ? "Checking Pi model configuration..." : "Checking sign-in...",
                                 .checking = true};
    case CONNECTION_SIGNED_OUT:
        return (Settings_Health){.issue = pi ? "Configure credentials for a listed model in Pi." :
            strcmp(id, AGENT_PROVIDER_COPILOT) == 0 ? "Run copilot login, then reopen Settings." :
            "Sign in with the CLI, then reopen Settings."};
    case CONNECTION_UNAVAILABLE:
        return (Settings_Health){.issue = pi ? "Check the listed model configuration in Pi." :
                                              "Account check failed. Check the CLI and reopen Settings."};
    }
    return (Settings_Health){.issue = "Account check failed."};
}

Settings_Health chat_settings_recorder_health(const Chat_Settings *settings) {
    return (Settings_Health){.issue = settings->microphone.recorder_error};
}

Settings_Health chat_settings_microphone_health(const Chat_Settings *settings) {
    if (settings->microphone.checking || settings->microphone.queued)
        return (Settings_Health){.issue = "Checking the default microphone...", .checking = true};
    if (settings->microphone.ready) return (Settings_Health){0};
    return (Settings_Health){.issue = settings->microphone.microphone_error ?
                                      settings->microphone.microphone_error : "Microphone not detected."};
}

Settings_Health chat_settings_speech_health(const Chat_Settings *settings) {
    if (!settings->speech_read)
        return (Settings_Health){.issue = "Could not read the saved speech-to-text settings."};
    if (settings->validation.request)
        return (Settings_Health){.issue = "Checking speech-to-text...", .checking = true};
    if (settings->validation.ready) return (Settings_Health){0};
    return (Settings_Health){.issue = settings->validation.error[0] ? settings->validation.error : "Speech-to-text endpoint not configured."};
}

Settings_Health chat_settings_dictation_health(const Chat_Settings *settings) {
    Settings_Health health = chat_settings_recorder_health(settings);
    if (!health.issue) health = chat_settings_microphone_health(settings);
    if (!health.issue) health = chat_settings_speech_health(settings);
    return health;
}

Settings_Health chat_settings_models_health(const Chat_Settings *settings) {
    return (Settings_Health){.issue = settings->models_error};
}
