/* Checks ports/esp32/muse.c on the computer, with the SDK's session and Muse played here:
   cc -Itest/stub -I$SDK/esp32/main -I$SDK/esp32/tests/link_fakes test/port_test.c src/reply.c $SDK/.../cJSON.c */
#include <stdbool.h>
#include <stdio.h>
#include <cJSON.h>

/* The SDK's small cJSON for tests has neither. Only commands use them, and none is tested here. */
static cJSON *cJSON_Duplicate(const cJSON *item, bool deep) { return NULL; }
static cJSON *cJSON_AddObjectToObject(cJSON *object, const char *name) { return NULL; }
#include "../ports/esp32/muse.c"

int64_t clock_us;
int locked;
static int failures;
static const char *title;

static void
check(bool holds, const char *what, int line)
{
  if (holds) return;
  failures++;
  printf("FAIL %s, line %d: %s\n", title, line, what);
}
#define CHECK(holds) check(holds, #holds, __LINE__)

/* ---- The SDK: requests, 3 at once ---- */

typedef struct {
  bool open;
  noise_ctrl_req_cb callback;
  void *context;
  char path[24];
  char said[40];
  bool returned;
  int64_t at_ms;
} request_t;

static request_t sdk[200];
static int opened;
static bool online;
static int refused_status;      /* what Muse returns for a message, if not 200 */

static int64_t
clock_ms(void)
{
  return clock_us / 1000;
}

const char *
identity_paired_node_id(void)
{
  return "node";
}

uint32_t
noise_ctrl_session_live(void)
{
  return online;
}

void
noise_ctrl_send_command_result(noise_ctrl_session_generation_t session, const char *id, cJSON *result)
{
}

int64_t
noise_ctrl_req_open(const char *verb, const char *path, const char *const *headers, bool end, noise_ctrl_req_cb callback, void *context)
{
  assert(!locked);
  int at_once = 0;
  for (int i = 0; i < opened; i++) at_once += sdk[i].open;
  if (!online || at_once == 3 || opened == 200) return 0;
  request_t *request = &sdk[opened];
  *request = (request_t){ .open = true, .callback = callback, .context = context, .at_ms = clock_ms() };
  snprintf(request->path, sizeof(request->path), "%s", path);
  return 16 + opened++;
}

bool
noise_ctrl_req_send(int64_t id, const void *data, size_t length, bool end, int wait)
{
  assert(!locked);
  cJSON *body = cJSON_ParseWithLength(data, length);
  const cJSON *message = cJSON_GetObjectItem(body, "message");
  if (message) snprintf(sdk[id - 16].said, sizeof(sdk[0].said), "%s", message->valuestring);
  cJSON_Delete(body);
  return true;
}

void
noise_ctrl_req_cancel(int64_t id)
{
  assert(!locked);
  sdk[id - 16].open = false;
}

static void
give(request_t *request, int status, const char *data, bool end)
{
  request->open = !end;
  request->callback(request->context, status, (const uint8_t *)data, strlen(data), end);
}

/* ---- Muse, in the main chat: no event names the message that it answers, and none says that it is at rest ---- */

enum { ANSWER_MS = 2000, MOST = 40 };

static struct {
  char said[40];
  int64_t at_ms;
  bool answered;
} chat[MOST];
static int chat_count;
static int replied;
static bool says_rest;          /* it tells when it is at rest */
static bool names;              /* the stored message names the message that it answers */
static const char *silent;      /* a message that it does not answer */
static const char *slow;        /* a message that it answers after 30 seconds */

static void
event(const char *name, const char *payload)
{
  char line[400];
  snprintf(line, sizeof(line), "{\"type\":\"event\",\"event\":\"%s\",\"payload\":{%s}}\n", name, payload);
  for (int i = 0; i < opened; i++) {
    if (sdk[i].open && strcmp(sdk[i].path, "/chat/subscribe") == 0) give(&sdk[i], sdk[i].returned ? 0 : 200, line, false), sdk[i].returned = true;
  }
}

static void
hear(const char *said)
{
  char payload[80];
  snprintf(chat[chat_count].said, sizeof(chat[0].said), "%s", said);
  chat[chat_count].at_ms = clock_ms();
  chat[chat_count].answered = false;
  snprintf(payload, sizeof(payload), "\"message_id\":\"m-%s\"", said);
  chat_count++;
  event("message.user", payload);
}

/* All that waits gets one answer: "a+b" to a and b. */
static void
answer_all(void)
{
  char text[200] = "", payload[400];
  const char *last = NULL;
  for (int i = 0; i < chat_count; i++) {
    if (chat[i].answered || (silent && strcmp(chat[i].said, silent) == 0)) continue;
    int64_t takes = slow && strcmp(chat[i].said, slow) == 0 ? 30000 : ANSWER_MS;
    if (!last && clock_ms() - chat[i].at_ms < takes) continue;
    chat[i].answered = true;
    if (last) strcat(text, "+");
    last = chat[i].said;
    strcat(text, last);
  }
  if (!last) return;
  replied++;
  snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\"", replied);
  event("delta.message_start", payload);
  snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\",\"text\":\"%s\"", replied, text);
  event("delta.text_append", payload);
  snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\"", replied);
  event("delta.message_done", payload);
  snprintf(payload, sizeof(payload), "\"message_id\":\"assistant-msg-r%d\",\"display_text\":\"%s\"%s%s%s", replied, text,
           names ? ",\"reply_to_message_id\":\"m-" : "", names ? last : "", names ? "\"" : "");
  event("message.assistant", payload);
  if (says_rest) event("agent.status", "\"activity_code\":\"idle\"");
}

/* ---- The program, which polls as Muse.run does ---- */

static struct {
  int count;
  char text[80];
  muse_answer_state_t state;
  int64_t at_ms;
} heard[MOST];
static void (*on_heard)(int id);

static void
poll(void)
{
  muse_answer_t answer;
  while (MUSE_take_answer(&answer)) {
    if (answer.state == MUSE_ANSWER_PARTIAL) continue;
    heard[answer.id].count++;
    heard[answer.id].state = answer.state;
    heard[answer.id].at_ms = clock_ms();
    snprintf(heard[answer.id].text, sizeof(heard[0].text), "%s", answer.text);
    if (on_heard) on_heard(answer.id);
  }
}

void
wait_ms(int ms)
{
  for (int i = 0; i < ms; i += 10) {
    clock_us += 10000;
    for (int r = 0; r < opened; r++) {
      request_t *request = &sdk[r];
      if (!request->open || request->returned || strcmp(request->path, "/chat/stream") || clock_ms() - request->at_ms < 100) continue;
      char json[80];
      request->returned = true;
      snprintf(json, sizeof(json), "{\"ok\":true,\"result\":{\"message_id\":\"m-%s\"}}", request->said);
      if (!refused_status) hear(request->said);
      give(request, refused_status ? refused_status : 200, json, true);
    }
    answer_all();
  }
}

static void
run(int ms)
{
  for (int i = 0; i < ms; i += 20) {
    wait_ms(20);
    poll();
  }
}

static void
begin(const char *name)
{
  title = name;
  on_heard = NULL;
  silent = slow = NULL;
  refused_status = 0;
  run(400000);                  /* what is left of the scene before */
  for (int i = 0; i < opened; i++) CHECK(!sdk[i].open);
  memset(heard, 0, sizeof(heard));
  chat_count = opened = 0;
  says_rest = names = false;
  online = true;
}

static bool
ask(int id, const char *text)
{
  return MUSE_ask(id, text, false, 120000);
}

#define HEARD(id, what) check(heard[id].count == 1 && heard[id].state == MUSE_ANSWER_DONE && strcmp(heard[id].text, what) == 0, \
                              heard[id].count ? heard[id].text[0] ? heard[id].text : "no text" : "not heard", __LINE__)
#define GAVE_UP(id, why) CHECK(heard[id].count == 1 && heard[id].state == MUSE_ANSWER_##why && !heard[id].text[0])
#define WAITS(id) CHECK(!heard[id].count)

/* As on the board: one alone, two at once, and two more, 3 seconds apart, while those wait. */
static void
on_the_board(void)
{
  for (int i = 0; i < 4; i++) {
    begin(i == 0 ? "the board's order" : i == 1 ? "the board's order, and Muse says that it rests" : i == 2 ? "the board's order, with names" : "the board's order, with both");
    says_rest = i & 1;
    names = i & 2;
    CHECK(ask(1, "a"));
    run(10000);
    HEARD(1, "a");
    CHECK(ask(2, "b"));
    run(200);
    CHECK(ask(3, "c"));
    run(3000);
    CHECK(ask(4, "d"));
    run(3000);
    CHECK(ask(5, "e"));
    run(200000);
    HEARD(2, "b");
    HEARD(3, "c");
    HEARD(4, "d");
    HEARD(5, "e");
  }
}

static void
say_after(int id)
{
  if (id < 5) CHECK(ask(id + 5, id == 1 ? "f" : id == 2 ? "g" : id == 3 ? "h" : "i"));
}

static void
in_line(void)
{
  begin("four wait, and the block says the next thing");
  for (int id = 1; id <= 4; id++) CHECK(ask(id, (const char *[]){ "a", "b", "c", "d" }[id - 1]));
  CHECK(!ask(5, "e"));
  on_heard = say_after;
  run(10000);
  HEARD(1, "a");
  CHECK(heard[1].at_ms < heard[2].at_ms || !heard[2].count);
  CHECK(chat_count == 2);
  run(60000);
  for (int id = 2; id <= 9; id++) if (id != 5) HEARD(id, ((const char *[]){ "b", "c", "d", "", "f", "g", "h", "i" }[id - 2]));
  CHECK(chat_count == 8);

  begin("with a word that Muse rests, the next one goes sooner");
  says_rest = true;
  CHECK(ask(1, "a") && ask(2, "b"));
  run(5600);
  HEARD(1, "a");
  HEARD(2, "b");

  begin("somebody writes in the chat meanwhile");
  CHECK(ask(1, "a") && ask(2, "b"));
  run(3000);
  hear("phone");
  run(60000);
  HEARD(1, "a");
  HEARD(2, "b");

  begin("one answer to us and somebody else");
  CHECK(ask(1, "a"));
  run(1000);
  hear("phone");
  run(200000);
  GAVE_UP(1, TIMEOUT);
  CHECK(ask(2, "b"));
  run(10000);
  HEARD(2, "b");
}

static void
late(void)
{
  begin("an answer that comes after its time is not the next one's");
  slow = "a";
  CHECK(MUSE_ask(1, "a", false, 5000) && ask(2, "b"));
  run(5200);
  GAVE_UP(1, TIMEOUT);
  run(20000);
  CHECK(chat_count == 1);
  run(20000);
  CHECK(chat_count == 2);
  HEARD(2, "b");

  begin("the same, and the next question comes later");
  slow = "a";
  CHECK(MUSE_ask(1, "a", false, 5000));
  run(10000);
  GAVE_UP(1, TIMEOUT);
  CHECK(ask(2, "b"));
  run(40000);
  HEARD(2, "b");

  begin("one without an answer holds up the others for a minute, and harms none");
  silent = "a";
  CHECK(MUSE_ask(1, "a", false, 5000) && MUSE_ask(2, "b", false, 20000) && ask(3, "c"));
  run(64000);
  GAVE_UP(1, TIMEOUT);
  WAITS(2);
  CHECK(chat_count == 1);
  run(20000);
  HEARD(2, "b");
  HEARD(3, "c");
}

static int tries;

static void
try_again(int id)
{
  if (heard[id].state != MUSE_ANSWER_DONE && tries < 20) tries += ask(id + 1, "again");
}

static void
go_offline(void)
{
  online = false;
  for (int i = 0; i < opened; i++) {
    if (sdk[i].open) give(&sdk[i], -1, "", true);
  }
}

static void
lost(void)
{
  begin("the connection is lost");
  CHECK(ask(1, "a") && ask(2, "b") && ask(3, "c"));
  run(1000);
  go_offline();
  run(100);
  for (int id = 1; id <= 3; id++) GAVE_UP(id, DISCONNECTED);
  CHECK(!ask(4, "d"));
  online = true;
  CHECK(ask(5, "e"));
  run(70000);
  HEARD(5, "e");

  begin("the connection is lost, and the answer comes once it is back");
  slow = "a";
  CHECK(ask(1, "a"));
  run(1000);
  go_offline();
  run(5000);
  online = true;
  CHECK(ask(2, "b"));
  run(20000);
  CHECK(chat_count == 1);
  run(20000);
  HEARD(2, "b");

  begin("only the requests are lost, and the block says it again");
  tries = 0;
  CHECK(ask(1, "a") && ask(2, "b"));
  on_heard = try_again;
  run(1000);
  go_offline();
  online = true;
  run(100000);
  GAVE_UP(1, DISCONNECTED);
  CHECK(tries == 2);

  begin("Muse refuses the message");
  refused_status = 500;
  CHECK(ask(1, "a"));
  run(200);
  GAVE_UP(1, REFUSED);
  refused_status = 0;
  CHECK(ask(2, "b"));
  run(10000);
  HEARD(2, "b");
  run(1000);
  for (int i = 0; i < opened; i++) CHECK(!sdk[i].open);
}

int
main(void)
{
  on_the_board();
  in_line();
  late();
  lost();
  muse_replies_free(replies);
  printf("%s port_test.c\n", failures ? "FAIL" : "ok  ");
  return failures != 0;
}
