#ifndef PICORUBY_MUSE_DEFINED_H_
#define PICORUBY_MUSE_DEFINED_H_

#include <stdbool.h>
#include <stdint.h>
#include <cJSON.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_MAX_COMMANDS 8
#define MUSE_MAX_REQUESTS 8
#define MUSE_MAX_QUESTIONS 4
#define MUSE_JSON_DEPTH 8

typedef struct {
  int slot;
  int command;
  const cJSON *params;
} muse_request_t;

typedef enum {
  MUSE_ANSWER_PARTIAL,
  MUSE_ANSWER_DONE,
  MUSE_ANSWER_TIMEOUT,
  MUSE_ANSWER_DISCONNECTED,
  MUSE_ANSWER_REFUSED,
  MUSE_ANSWER_TOO_LONG,
} muse_answer_state_t;

typedef struct {
  int id;
  const char *text; /* valid until the next MUSE_take_answer */
  bool cut;
  muse_answer_state_t state;
} muse_answer_t;

/* VM task. Each call owns the cJSON trees it is given, whatever it returns. */
int MUSE_add_command(const char *name, const char *description, cJSON *required, cJSON *optional, uint32_t timeout_ms);
void MUSE_ready(void);
bool MUSE_take(muse_request_t *request);
bool MUSE_reply(int slot, cJSON *payload);
bool MUSE_fail(int slot, const char *code, const char *message);
bool MUSE_connected(void);
bool MUSE_say(const char *text);
/* MUSE_say, and the answer comes from MUSE_take_answer with this id, in parts if partial, until its state is not PARTIAL.
   Muse gets one question at a time, and timeout_ms counts from then. False if as many wait as can. */
bool MUSE_ask(int id, const char *text, bool partial, uint32_t timeout_ms);
bool MUSE_take_answer(muse_answer_t *answer);

/* SDK's session task. */
typedef void (*muse_command_visitor_t)(void *context, const char *name, const char *description,
                                       cJSON *required, cJSON *optional, uint32_t timeout_ms);
bool MUSE_each_command(muse_command_visitor_t visit, void *context);
bool MUSE_invoke(const char *command, const cJSON *params, uint64_t generation, const char *request_id);

#ifdef __cplusplus
}
#endif

#endif
