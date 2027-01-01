#pragma once
#include <picoruby_muse.h>

// Without PSRAM, the SDK's session takes frames of up to 12 KB, and Muse sends the events of the chat in frames of up to
// 16 KB: one of those ends the session. The SDK has other buffers for boards without PSRAM that follow the chat. They take
// 17 KB and are 10 KB smaller in all, but of the boards without audio it gives them to the CYD alone. This file is included
// in noise_control.cpp only, just before it chooses, so nothing else sees this name.
#if !CONFIG_SPIRAM && !CONFIG_HOMEHUB_LED_BACKEND_CYD_ILI9341
#define CONFIG_HOMEHUB_LED_BACKEND_CYD_ILI9341 1
#define MUSE_RUBY_CHOSE_BUFFERS
#endif

static void muse_ruby_register(cJSON *commands);
static bool muse_ruby_invoke(const char *command, cJSON *params,
                             noise_ctrl_session_generation_t generation, const char *request_id);
#define PRODUCT_CONTROL_REGISTER_COMMANDS muse_ruby_register
#define PRODUCT_CONTROL_INVOKE muse_ruby_invoke
