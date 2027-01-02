#include "../../include/picoruby_muse.h"
#include "../../include/muse_reply.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <identity.h>
#include <noise_control.h>

// link.register holds every command in 8 KB, the SDK's own included.
#define MAX_COMMAND_TEXT 1536
// Muse waits this much longer than the gadget, so that it gets the gadget's own timeout.
#define MUSE_WAITS_LONGER_MS 2000
// The side chats that a device uses, one after the other, when an answer was given up.
#define MAX_CHATS 8

static const char *TAG = "muse_ruby";

typedef struct {
  char *name;
  char *description;
  cJSON *required;
  cJSON *optional;
  uint32_t timeout_ms;
} command_t;

typedef struct {
  bool used;
  bool answered;
  int command;
  cJSON *params;
  char *request_id;
  uint64_t generation;
  int64_t deadline;
} slot_t;

static command_t commands[MUSE_MAX_COMMANDS];
static int command_count;
static size_t command_text;
static bool ready;

static slot_t slots[MUSE_MAX_REQUESTS];
static QueueHandle_t requests;
static SemaphoreHandle_t lock;
static esp_timer_handle_t timer;

static void on_deadline(void *arg);

__attribute__((constructor)) static void
init(void)
{
  static StaticQueue_t queue;
  static uint8_t queue_items[MUSE_MAX_REQUESTS];
  static StaticSemaphore_t mutex;
  requests = xQueueCreateStatic(MUSE_MAX_REQUESTS, sizeof(uint8_t), queue_items, &queue);
  lock = xSemaphoreCreateMutexStatic(&mutex);
}

static void
take_lock(void)
{
  xSemaphoreTake(lock, portMAX_DELAY);
}

static void
give_lock(void)
{
  xSemaphoreGive(lock);
}

static cJSON *
error_result(const char *code, const char *message)
{
  cJSON *result = cJSON_CreateObject();
  cJSON_AddBoolToObject(result, "ok", false);
  cJSON *error = cJSON_AddObjectToObject(result, "error");
  cJSON_AddStringToObject(error, "code", code);
  cJSON_AddStringToObject(error, "message", message);
  return result;
}

// With the lock held.
static void
arm_timer(void)
{
  int64_t next = INT64_MAX;
  for (int i = 0; i < MUSE_MAX_REQUESTS; i++) {
    if (slots[i].used && !slots[i].answered && slots[i].deadline < next) next = slots[i].deadline;
  }
  if (!timer) {
    const esp_timer_create_args_t args = { .callback = on_deadline, .name = "muse_deadline" };
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
  }
  esp_timer_stop(timer);
  if (next != INT64_MAX) {
    int64_t wait = next - esp_timer_get_time();
    ESP_ERROR_CHECK(esp_timer_start_once(timer, wait > 0 ? wait : 1));
  }
}

// With the lock held. The first caller for a slot gets its request id and answers it; a later one gets NULL.
static char *
claim(slot_t *slot, uint64_t *generation)
{
  if (!slot->used || slot->answered) return NULL;
  slot->answered = true;
  char *request_id = slot->request_id;
  slot->request_id = NULL;
  *generation = slot->generation;
  return request_id;
}

static void
send(uint64_t generation, char *request_id, cJSON *result)
{
  noise_ctrl_send_command_result(generation, request_id, result);
  free(request_id);
}

static void
on_deadline(void *arg)
{
  for (int i = 0; i < MUSE_MAX_REQUESTS; i++) {
    uint64_t generation;
    char *request_id = NULL;
    take_lock();
    if (slots[i].used && slots[i].deadline <= esp_timer_get_time()) request_id = claim(&slots[i], &generation);
    give_lock();
    if (request_id) {
      ESP_LOGW(TAG, "a block did not answer in time");
      send(generation, request_id, error_result("timeout", "the Ruby block did not answer in time"));
    }
  }
  take_lock();
  arm_timer();
  give_lock();
}

// With the lock held.
static void
release(slot_t *slot)
{
  cJSON_Delete(slot->params);
  free(slot->request_id);
  *slot = (slot_t){0};
}

int
MUSE_add_command(const char *name, const char *description, cJSON *required, cJSON *optional, uint32_t timeout_ms)
{
  char *required_text = cJSON_PrintUnformatted(required);
  char *optional_text = cJSON_PrintUnformatted(optional);
  size_t text = strlen(name) + strlen(description);
  text += required_text ? strlen(required_text) : MAX_COMMAND_TEXT;
  text += optional_text ? strlen(optional_text) : MAX_COMMAND_TEXT;
  cJSON_free(required_text);
  cJSON_free(optional_text);

  int id = -1;
  take_lock();
  bool taken = false;
  for (int i = 0; i < command_count; i++) taken |= strcmp(commands[i].name, name) == 0;
  if (!taken && command_count < MUSE_MAX_COMMANDS && command_text + text <= MAX_COMMAND_TEXT) {
    command_t command = { strdup(name), strdup(description), required, optional, timeout_ms };
    if (command.name && command.description) {
      command_text += text;
      id = command_count++;
      commands[id] = command;
    }
    else {
      free(command.name);
      free(command.description);
    }
  }
  give_lock();
  if (id < 0) {
    cJSON_Delete(required);
    cJSON_Delete(optional);
  }
  return id;
}

void
MUSE_ready(void)
{
  take_lock();
  ready = true;
  give_lock();
  for (int i = 0; i < command_count; i++) ESP_LOGI(TAG, "command %s", commands[i].name);
  ESP_LOGI(TAG, "Muse.run with %d commands", command_count);
}

bool
MUSE_take(muse_request_t *request)
{
  uint8_t index;
  while (xQueueReceive(requests, &index, 0) == pdTRUE) {
    take_lock();
    slot_t *slot = &slots[index];
    bool late = slot->answered;
    if (late) release(slot);
    give_lock();
    if (late) continue;
    *request = (muse_request_t){ .slot = index, .command = slot->command, .params = slot->params };
    return true;
  }
  return false;
}

static bool
answer(int index, cJSON *result)
{
  if (index < 0 || index >= MUSE_MAX_REQUESTS) {
    cJSON_Delete(result);
    return false;
  }
  uint64_t generation;
  take_lock();
  char *request_id = claim(&slots[index], &generation);
  release(&slots[index]);
  arm_timer();
  give_lock();
  if (!request_id) {
    ESP_LOGW(TAG, "dropped a late answer");
    cJSON_Delete(result);
    return false;
  }
  send(generation, request_id, result);
  return true;
}

bool
MUSE_reply(int slot, cJSON *payload)
{
  cJSON *result = cJSON_CreateObject();
  cJSON_AddBoolToObject(result, "ok", true);
  if (!cJSON_AddItemToObject(result, "payload", payload)) {
    cJSON_Delete(payload);
    cJSON_Delete(result);
    return answer(slot, error_result("out_of_memory", "no memory for the block's result"));
  }
  return answer(slot, result);
}

bool
MUSE_fail(int slot, const char *code, const char *message)
{
  return answer(slot, error_result(code, message));
}

bool
MUSE_each_command(muse_command_visitor_t visit, void *context)
{
  take_lock();
  for (int i = 0; i < command_count; i++) {
    command_t *command = &commands[i];
    visit(context, command->name, command->description, cJSON_Duplicate(command->required, true),
          cJSON_Duplicate(command->optional, true), command->timeout_ms + MUSE_WAITS_LONGER_MS);
  }
  bool complete = ready;
  give_lock();
  return complete;
}

bool
MUSE_invoke(const char *command, const cJSON *params, uint64_t generation, const char *request_id)
{
  take_lock();
  int id = -1;
  for (int i = 0; i < command_count; i++) {
    if (strcmp(commands[i].name, command) == 0) id = i;
  }
  if (id < 0) {
    give_lock();
    return false;
  }
  bool queued = false;
  for (uint8_t i = 0; i < MUSE_MAX_REQUESTS && !queued; i++) {
    slot_t *slot = &slots[i];
    if (slot->used) continue;
    *slot = (slot_t){
      .used = true,
      .command = id,
      .params = params ? cJSON_Duplicate(params, true) : NULL,
      .request_id = strdup(request_id),
      .generation = generation,
      .deadline = esp_timer_get_time() + (int64_t)commands[id].timeout_ms * 1000,
    };
    if (!slot->request_id || (params && !slot->params) || xQueueSend(requests, &i, 0) != pdTRUE) {
      release(slot);
      break;
    }
    queued = true;
  }
  if (queued) arm_timer();
  give_lock();
  if (!queued) {
    noise_ctrl_send_command_result(generation, request_id, error_result("busy", "too many Ruby commands are waiting"));
  }
  return true;
}

bool
MUSE_connected(void)
{
  return noise_ctrl_session_live() != 0;
}

static void
on_said(void *context, int status, const uint8_t *data, size_t length, bool end)
{
  if (status > 0) ESP_LOGI(TAG, "Muse.say: HTTP %d", status);
  else if (status < 0) ESP_LOGW(TAG, "Muse.say: the request ended: %d", status);
}

// The body of a message to the chat, or NULL.
static char *
message_body(const char *text, const char *chat)
{
  const char *node = identity_paired_node_id();
  if (!node[0]) return NULL;
  cJSON *message = cJSON_CreateObject();
  cJSON_AddStringToObject(message, "node_id", node);
  cJSON_AddStringToObject(message, "message", text);
  cJSON_AddStringToObject(message, "output_modality", "text");
  if (chat) cJSON_AddStringToObject(message, "session_id", chat);
  char *body = cJSON_PrintUnformatted(message);
  cJSON_Delete(message);
  return body;
}

// The id of the request, or 0 if it is not on its way.
static int64_t
post(const char *path, const char *const *headers, const char *body, noise_ctrl_req_cb callback, void *context)
{
  int64_t id = noise_ctrl_req_open("POST", path, headers, false, callback, context);
  if (!id || noise_ctrl_req_send(id, body, strlen(body), true, 200)) return id;
  noise_ctrl_req_cancel(id);
  return 0;
}

static const char *const message_headers[] = { "Content-Type", "application/json", NULL };

bool
MUSE_say(const char *text)
{
  char *body = message_body(text, NULL);
  if (!body) return false;
  int64_t id = post("/chat/stream", message_headers, body, on_said, NULL);
  cJSON_free(body);
  return id != 0;
}

// The questions whose answers the program waits for. They have a side chat of their own, for in the main chat no event tells
// which message an answer is for, and the user writes there too. Muse gets one at a time, for it can answer several messages
// with one of its own. Only the VM task touches these.
typedef struct {
  int id;
  char *text;
  bool partial;
  uint32_t timeout_ms;
} question_t;

static question_t questions[MUSE_MAX_QUESTIONS];  // the oldest first
static int question_count;

static int chat_number;
static bool chat_made;            // Muse has it, so its events can be had before a question is sent

// The question that Muse has: questions[0]. The session task writes here and in events, so both are used with the lock held,
// except for the ids of requests and what only the VM task touches: taken, again, deadline and version.
static struct {
  bool taken;                     // Muse has one
  bool again;                     // it was sent to a deleted chat before
  bool gone;                      // the chat is deleted
  int listened;                   // how often Muse did not know the chat
  char returned[1024];            // what Muse returned for the message
  size_t returned_length;
  bool returned_all;
  muse_answer_state_t failure;    // PARTIAL: none
  void *context;                  // of its callbacks
  int64_t message_id;
  int64_t deadline;
  uint32_t version;
} current;

static muse_replies_t *replies;
static uint32_t generation;       // makes each context a new one, so that callbacks of earlier requests are dropped
static struct {
  bool open;
  bool at_end;
  int status;
  muse_answer_state_t failure;    // PARTIAL: none
  void *context;
  int64_t id;
} events;

static int64_t
now_ms(void)
{
  return esp_timer_get_time() / 1000;
}

static muse_answer_state_t
failure_of(const char *what, int status)
{
  ESP_LOGW(TAG, "Muse.say: %s: %d", what, status);
  return status > 0 ? MUSE_ANSWER_REFUSED : status == NOISE_CTRL_REQ_TOO_LARGE ? MUSE_ANSWER_TOO_LONG : MUSE_ANSWER_DISCONNECTED;
}

static void
on_returned(void *context, int status, const uint8_t *data, size_t length, bool end)
{
  on_said(NULL, status, data, length, end);
  take_lock();
  if (context == current.context && !current.returned_all) {
    if (status < 0 || status >= 300) {
      current.gone = status == 404;
      current.failure = failure_of("the message", status);
      current.returned_all = true;
    }
    else {
      size_t room = sizeof(current.returned) - current.returned_length;
      if (length > room) length = room;
      if (length) memcpy(current.returned + current.returned_length, data, length);
      current.returned_length += length;
      current.returned_all = end;
      if (end && !muse_replies_acknowledge(replies, current.returned, current.returned_length)) {
        current.failure = failure_of("no message id", 200);
      }
    }
  }
  give_lock();
}

static void
on_events(void *context, int status, const uint8_t *data, size_t length, bool end)
{
  take_lock();
  if (events.open && context == events.context && !events.at_end) {
    if (status > 0) events.status = status;
    if (status >= 0 && events.status == 200 && length) muse_replies_feed(replies, (const char *)data, length, now_ms());
    if (status < 0 || events.status != 200) events.failure = failure_of("the events", status < 0 ? status : events.status);
    events.at_end = end || events.failure != MUSE_ANSWER_PARTIAL;
  }
  give_lock();
}

static void
close_events(void)
{
  take_lock();
  bool cancel = events.id && !events.at_end;
  events.open = events.at_end = false;
  events.failure = MUSE_ANSWER_PARTIAL;
  give_lock();
  if (cancel) noise_ctrl_req_cancel(events.id);
  events.id = 0;
}

// The id of the side chat: a UUID that is the same after a restart, so that a device does not fill the list of chats.
static const char *
chat_id(void)
{
  static char id[37];
  uint64_t hash[2] = { 14695981039346656037ull, 1099511628211ull };
  for (int i = 0; i < 2; i++) {
    for (const char *c = identity_paired_node_id(); *c; c++) hash[i] = (hash[i] ^ (unsigned char)*c) * 1099511628211ull;
    hash[i] = (hash[i] ^ (unsigned)(chat_number + 1)) * 1099511628211ull;
  }
  snprintf(id, sizeof(id), "%08" PRIx32 "-%04x-4%03x-%04x-%012" PRIx64, (uint32_t)(hash[0] >> 32), (unsigned)(hash[0] >> 16 & 0xffff),
           (unsigned)(hash[0] & 0xfff), (unsigned)(hash[1] >> 48 & 0x3fff) | 0x8000, hash[1] & 0xffffffffffff);
  return id;
}

static bool
open_events(void)
{
  // The names that the SDK's own chat uses.
  static const char *const headers[] = {
    "x-app-id", "hatch-web", "Content-Type", "application/json", "Accept", "application/x-ndjson", NULL
  };
  take_lock();
  bool open = events.open && !events.at_end;
  void *context = events.context;
  if (!open) {
    muse_replies_reopen(replies);
    context = (void *)(uintptr_t)++generation;
    events.open = true;
    events.at_end = false;
    events.status = 0;
    events.failure = MUSE_ANSWER_PARTIAL;
    events.context = context;
  }
  give_lock();
  if (open) return true;
  char body[60];
  snprintf(body, sizeof(body), "{\"session_id\":\"%s\"}", chat_id());
  events.id = post("/chat/subscribe", headers, body, on_events, context);
  if (!events.id) close_events();
  return events.id != 0;
}

static void
end_current(void)
{
  take_lock();
  bool returned = current.returned_all;
  current.context = NULL;
  give_lock();
  if (current.message_id && !returned) noise_ctrl_req_cancel(current.message_id);
  current.taken = false;
}

// A late answer stays in the chat before.
static void
next_chat(void)
{
  close_events();
  chat_number = (chat_number + 1) % MAX_CHATS;
  chat_made = false;
}

static void
drop_question(void)
{
  free(questions[0].text);
  question_count--;
  memmove(&questions[0], &questions[1], sizeof(question_t) * (size_t)question_count);
}

// Gives questions[0] to Muse.
static bool
send_question(bool again)
{
  char *body = message_body(questions[0].text, chat_id());
  if (!body) return false;
  take_lock();
  muse_replies_ask(replies, chat_id());
  void *context = (void *)(uintptr_t)++generation;
  memset(&current, 0, sizeof(current));
  current.context = context;
  current.taken = true;
  current.again = again;
  current.deadline = now_ms() + questions[0].timeout_ms;
  give_lock();
  // The events first, so that the answer cannot come before them, if Muse has the chat.
  if (!chat_made || open_events()) current.message_id = post("/chat/stream", message_headers, body, on_returned, context);
  cJSON_free(body);
  if (current.message_id) return true;
  end_current();
  return false;
}

bool
MUSE_ask(int id, const char *text, bool partial, uint32_t timeout_ms)
{
  if (!replies) replies = muse_replies_new();
  if (!replies || question_count == MUSE_MAX_QUESTIONS || !MUSE_connected()) return false;
  char *copy = strdup(text);
  if (!copy) return false;
  questions[question_count++] = (question_t){ .id = id, .text = copy, .partial = partial, .timeout_ms = timeout_ms };
  if (question_count > 1 || current.taken || send_question(false)) return true;
  drop_question();
  close_events();
  return false;
}

// With the lock held. The chat is deleted, as the message will tell, or the message makes it now.
static bool
chat_is_unknown(void)
{
  return events.open && events.status == 404 && current.listened < 2;
}

// With the lock held.
static muse_answer_state_t
state_of_current(int64_t now)
{
  // A connection that is lost after the whole answer takes nothing from it.
  if (muse_replies_complete(replies, now, events.at_end)) return MUSE_ANSWER_DONE;
  if (current.gone && !current.again) return MUSE_ANSWER_PARTIAL;
  if (current.failure != MUSE_ANSWER_PARTIAL) return current.failure;
  if (chat_is_unknown()) return MUSE_ANSWER_PARTIAL;
  if (events.failure != MUSE_ANSWER_PARTIAL) return events.failure;
  if (events.at_end && current.returned_all) return MUSE_ANSWER_DISCONNECTED;
  if (now < current.deadline) return MUSE_ANSWER_PARTIAL;
  return muse_replies_skipped(replies) ? MUSE_ANSWER_TOO_LONG : MUSE_ANSWER_TIMEOUT;
}

// Listens to a chat that Muse has just made, and gives Muse the next question. False if that one cannot be sent.
static bool
go_on(void)
{
  take_lock();
  bool taken = current.taken && current.returned_all && current.failure == MUSE_ANSWER_PARTIAL;
  bool gone = current.taken && current.gone && !current.again;
  bool unknown = current.taken && chat_is_unknown();
  give_lock();
  if (unknown) {
    current.listened++;
    close_events();
  }
  if (gone) {
    end_current();
    next_chat();
    return send_question(true);
  }
  if (taken && !events.open) {
    chat_made = open_events();
    if (chat_made) return true;
    end_current();
    next_chat();
    return false;
  }
  if (current.taken) return true;
  if (question_count) return send_question(false);
  if (events.open) close_events();
  return true;
}

bool
MUSE_take_answer(muse_answer_t *answer)
{
  static char *text;
  static int lost;                // questions that end because the connection did
  bool sent = lost || go_on();
  if (!question_count) {
    free(text);
    text = NULL;
    return false;
  }
  if (!text && !(text = malloc(MUSE_REPLY_TEXT + 1))) return false;
  const question_t *question = &questions[0];
  *answer = (muse_answer_t){ .id = question->id, .text = text, .state = MUSE_ANSWER_DISCONNECTED };
  text[0] = '\0';
  if (sent && !lost) {
    take_lock();
    answer->state = state_of_current(now_ms());
    uint32_t version = muse_replies_version(replies);
    bool news = answer->state != MUSE_ANSWER_PARTIAL || (question->partial && version != current.version);
    size_t length = news ? muse_replies_text(replies, text, &answer->cut) : 0;
    current.version = version;
    give_lock();
    if (answer->state == MUSE_ANSWER_PARTIAL) return length != 0;
    end_current();
    if (answer->state != MUSE_ANSWER_DONE) next_chat();
  }
  drop_question();
  lost = lost ? lost - 1 : answer->state == MUSE_ANSWER_DISCONNECTED ? question_count : 0;
  return true;
}
