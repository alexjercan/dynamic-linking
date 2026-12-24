#ifndef CLANKER_CHAT_SETTINGS_H
#define CLANKER_CHAT_SETTINGS_H

#include <time.h>

#include "agent_workspace.h"
#include "connections.h"
#include "model_catalog.h"
#include "voice_recorder.h"

typedef struct {
    Voice_Recorder *recorder;
    const char *recorder_name, *recorder_error, *microphone_error;
    int64_t deadline;
    size_t bytes;
    bool checking, queued, ready;
} Voice_Microphone_Check;

typedef struct {
    const char *app;  // State directory for dictation and models.
    Connections accounts;
    Model_Catalog models;
    const char *models_error;
    Voice_Settings speech;
    const char *speech_warning;
    bool speech_read;
    Voice_Microphone_Check microphone;
    Voice_Validation validation;
} Chat_Settings;

typedef struct {
    const char *issue;
    bool checking;
} Settings_Health;

void chat_settings_check_harnesses(const char *resources, const char *issues[MODEL_HARNESS_COUNT]);
void chat_settings_quota_period(char *out, size_t cap, int64_t seconds);
bool chat_settings_quota_reset(char *out, size_t cap, int64_t reset_unix, time_t now);
/* Get the elapsed part of the usage window, from 0 to 1. Returns false if the window or the time is not known. */
bool chat_settings_quota_elapsed(const ConnectionQuota *quota, time_t now, double *elapsed);
void chat_settings_load(Chat_Settings *settings);
void chat_settings_refresh(Chat_Settings *settings, bool pi_available);
void chat_settings_refresh_accounts(Chat_Settings *settings, bool pi_available);
void chat_settings_check_microphone(Chat_Settings *settings);
void chat_settings_refresh_voice(Chat_Settings *settings);
void chat_settings_close_view(Chat_Settings *settings);
void chat_settings_poll(Chat_Settings *settings);
void chat_settings_shutdown(Chat_Settings *settings);
const char *chat_settings_save_model(Chat_Settings *settings, Model_Harness harness,
                                     const char *id, const char *label, bool pi_available);
const char *chat_settings_save_speech(Chat_Settings *settings, const Voice_Settings *draft);
Settings_Health chat_settings_provider_health(const Chat_Settings *settings, const char *id,
                                              const char *missing, const ConnectionAccount *account);
Settings_Health chat_settings_recorder_health(const Chat_Settings *settings);
Settings_Health chat_settings_microphone_health(const Chat_Settings *settings);
Settings_Health chat_settings_speech_health(const Chat_Settings *settings);
Settings_Health chat_settings_dictation_health(const Chat_Settings *settings);
Settings_Health chat_settings_models_health(const Chat_Settings *settings);

#endif
