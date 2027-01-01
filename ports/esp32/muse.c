#include "../../include/picoruby_muse.h"
#include "../../include/muse_reply.h"

#include <stdlib.h>
#include <string.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <identity.h>
#include <noise_control.h>

// link.register holds every command in 8 KB, the SDK's own included.
#define MAX_COMMAND_TEXT 1536
// Muse waits this much longer than the gadget, so that it gets the gadget's own timeout.
#define MUSE_WAITS_LONGER_MS 2000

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
message_body(const char *text)
{
  const char *node = identity_paired_node_id();
  if (!node[0]) return NULL;
  cJSON *message = cJSON_CreateObject();
  cJSON_AddStringToObject(message, "node_id", node);
  cJSON_AddStringToObject(message, "message", text);
  cJSON_AddStringToObject(message, "output_modality", "text");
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
  char *body = message_body(text);
  if (!body) return false;
  int64_t id = post("/chat/stream", message_headers, body, on_said, NULL);
  cJSON_free(body);
  return id != 0;
}

// The message whose answer the program waits for. The session task writes to it, so it is used with the lock held,
// except for the ids of the requests and the last members, which only the VM task touches.
static struct {
  muse_reply_t *reply;            // NULL: none waits
  uint32_t generation;            // callbacks of an earlier one are dropped
  char returned[1024];            // what Muse returned for the message
  size_t returned_length;
  bool returned_all;
  bool at_end;                    // the events ended
  int event_status;
  muse_answer_state_t failure;    // PARTIAL: none
  int64_t message_id;
  int64_t events_id;
  int64_t deadline;
  bool partial;
  uint32_t version;
  char *text;
} asked;

static int64_t
now_ms(void)
{
  return esp_timer_get_time() / 1000;
}

static muse_answer_state_t
failure_of(int status)
{
  return status > 0 ? MUSE_ANSWER_REFUSED : status == NOISE_CTRL_REQ_TOO_LARGE ? MUSE_ANSWER_TOO_LONG : MUSE_ANSWER_DISCONNECTED;
}

// With the lock held. The first failure counts.
static void
fail_answer(const char *what, int status)
{
  ESP_LOGW(TAG, "Muse.say: %s: %d", what, status);
  if (asked.failure == MUSE_ANSWER_PARTIAL) asked.failure = failure_of(status);
}

static void
on_returned(void *context, int status, const uint8_t *data, size_t length, bool end)
{
  on_said(NULL, status, data, length, end);
  take_lock();
  if (asked.reply && (uint32_t)(uintptr_t)context == asked.generation && !asked.returned_all) {
    if (status < 0 || status >= 300) {
      asked.returned_all = true;
      fail_answer("the message", status);
    }
    else {
      size_t room = sizeof(asked.returned) - asked.returned_length;
      if (length > room) length = room;
      if (length) memcpy(asked.returned + asked.returned_length, data, length);
      asked.returned_length += length;
      if (end) {
        asked.returned_all = true;
        if (!muse_reply_acknowledge(asked.reply, asked.returned, asked.returned_length)) fail_answer("no message id", 200);
      }
    }
  }
  give_lock();
}

static void
on_events(void *context, int status, const uint8_t *data, size_t length, bool end)
{
  take_lock();
  if (asked.reply && (uint32_t)(uintptr_t)context == asked.generation && !asked.at_end) {
    if (status > 0) asked.event_status = status;
    if (status >= 0 && asked.event_status == 200 && length) {
      muse_reply_feed(asked.reply, (const char *)data, length, now_ms());
    }
    if (status < 0 || asked.event_status != 200) {
      asked.at_end = true;
      fail_answer("the events", status < 0 ? status : asked.event_status);
    }
    else if (end) {
      asked.at_end = true;
    }
  }
  give_lock();
}

static void
end_answer(void)
{
  take_lock();
  muse_reply_t *reply = asked.reply;
  asked.reply = NULL;
  asked.generation++;
  give_lock();
  muse_reply_free(reply);
  if (asked.events_id) noise_ctrl_req_cancel(asked.events_id);
  if (asked.message_id) noise_ctrl_req_cancel(asked.message_id);
  asked.events_id = asked.message_id = 0;
}

bool
MUSE_ask(const char *text, bool partial, uint32_t timeout_ms)
{
  // The names that the SDK's own chat uses.
  static const char *const event_headers[] = {
    "x-app-id", "hatch-web", "Content-Type", "application/json", "Accept", "application/x-ndjson", NULL
  };
  if (asked.reply) return false;
  char *body = message_body(text);
  muse_reply_t *reply = body ? muse_reply_new() : NULL;
  if (!asked.text) asked.text = malloc(MUSE_REPLY_TEXT + 1);
  if (!reply || !asked.text) {
    cJSON_free(body);
    muse_reply_free(reply);
    return false;
  }
  take_lock();
  asked.reply = reply;
  void *context = (void *)(uintptr_t)++asked.generation;
  asked.returned_length = 0;
  asked.returned_all = asked.at_end = false;
  asked.event_status = 0;
  asked.failure = MUSE_ANSWER_PARTIAL;
  give_lock();
  asked.partial = partial;
  asked.version = 0;
  asked.deadline = now_ms() + timeout_ms;
  // The events first, so that the answer cannot come before them.
  asked.events_id = post("/chat/subscribe", event_headers, "{}", on_events, context);
  if (asked.events_id) asked.message_id = post("/chat/stream", message_headers, body, on_returned, context);
  cJSON_free(body);
  if (asked.message_id) return true;
  end_answer();
  return false;
}

bool
MUSE_take_answer(muse_answer_t *answer)
{
  if (!asked.reply) {
    free(asked.text);
    asked.text = NULL;
    return false;
  }
  take_lock();
  int64_t now = now_ms();
  // A connection that is lost after the whole answer takes nothing from it.
  bool over = asked.at_end || asked.failure != MUSE_ANSWER_PARTIAL;
  answer->state = MUSE_ANSWER_PARTIAL;
  if (muse_reply_complete(asked.reply, now, over)) answer->state = MUSE_ANSWER_DONE;
  else if (asked.failure != MUSE_ANSWER_PARTIAL) answer->state = asked.failure;
  else if (asked.at_end && asked.returned_all) answer->state = MUSE_ANSWER_DISCONNECTED;
  else if (now >= asked.deadline) answer->state = muse_reply_skipped(asked.reply) ? MUSE_ANSWER_TOO_LONG : MUSE_ANSWER_TIMEOUT;
  uint32_t version = muse_reply_version(asked.reply);
  bool news = answer->state != MUSE_ANSWER_PARTIAL || (asked.partial && version != asked.version);
  size_t length = news ? muse_reply_text(asked.reply, asked.text, &answer->cut) : 0;
  asked.version = version;
  give_lock();
  answer->text = asked.text;
  if (answer->state != MUSE_ANSWER_PARTIAL) end_answer();
  else if (length == 0) return false;
  return news;
}
