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
static int scene;               /* in the ids, so that none comes twice */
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
  char session[40];             /* the side chat, or "" for the main chat */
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
  const cJSON *message = cJSON_GetObjectItem(body, "message"), *session = cJSON_GetObjectItem(body, "session_id");
  if (message) snprintf(sdk[id - 16].said, sizeof(sdk[0].said), "%s", message->valuestring);
  if (session) snprintf(sdk[id - 16].session, sizeof(sdk[0].session), "%s", session->valuestring);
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

/* ---- Muse. In the main chat, no event names the message that it answers, and none says that it is at rest. A side chat is
   made by its first message, and nobody can listen to it before ---- */

enum { ANSWER_MS = 2000, MOST = 40 };

static struct {
  char said[40];
  char session[40];
  int64_t at_ms;
  bool answered;
} chat[MOST];
static int chat_count;
static int replied;
static int64_t replied_ms;      /* when the last answer ended */
static enum {
  TOGETHER,                     /* all that waits in a chat gets one answer: "a+b" to a and b */
  IN_TURN,                      /* one after the other, and the next one is not begun before */
  EACH,                         /* each when it is ready, whatever came before */
  LAST_FIRST,                   /* the last message that waits in the chat comes first */
} way;
static bool says_rest;          /* it tells when it is at rest */
static bool names;              /* the stored message names the message that it answers */
static const char *silent;      /* a message that it does not answer */
static const char *slow;        /* a message that takes slow_ms */
static int slow_ms;
static const char *removed;     /* a side chat that the user deleted */

static bool
is_made(const char *session)
{
  if (!session[0]) return true;
  for (int i = 0; i < chat_count; i++) {
    if (strcmp(chat[i].session, session) == 0) return true;
  }
  return false;
}

static void
event(const char *session, const char *name, const char *payload)
{
  char line[500], side[90] = "";
  if (session[0]) snprintf(side, sizeof(side), ",\"is_thread\":true,\"session_id\":\"%s\"", session);
  snprintf(line, sizeof(line), "{\"type\":\"event\",\"event\":\"%s\",\"payload\":{%s%s}}\n", name, payload, side);
  for (int i = 0; i < opened; i++) {
    if (!sdk[i].open || strcmp(sdk[i].path, "/chat/subscribe") || strcmp(sdk[i].session, session)) continue;
    int status = sdk[i].returned ? 0 : 200;
    sdk[i].returned = true;
    give(&sdk[i], status, line, false);
  }
}

static void
hear(const char *said, const char *session)
{
  char payload[80];
  snprintf(chat[chat_count].said, sizeof(chat[0].said), "%s", said);
  snprintf(chat[chat_count].session, sizeof(chat[0].session), "%s", session);
  chat[chat_count].at_ms = clock_ms();
  chat[chat_count].answered = false;
  snprintf(payload, sizeof(payload), "\"message_id\":\"m%d-%s\"", scene, said);
  chat_count++;
  event(session, "message.user", payload);
}

static void
phone(const char *said)
{
  hear(said, "");
}

static void
give_answer(int last, const char *text)
{
  char payload[400], parent[60];
  const char *session = chat[last].session;
  snprintf(parent, sizeof(parent), "m%d-%s", scene, chat[last].said);
  replied++;
  replied_ms = clock_ms();
  snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\"", replied);
  event(session, "delta.message_start", payload);
  snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\",\"text\":\"%s\"", replied, text);
  event(session, "delta.text_append", payload);
  snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\"", replied);
  event(session, "delta.message_done", payload);
  snprintf(payload, sizeof(payload), "\"message_id\":\"assistant-msg-r%d\",\"display_text\":\"%s\"%s%s%s", replied, text,
           names ? ",\"reply_to_message_id\":\"" : "", names ? parent : "", names ? "\"" : "");
  event(session, "message.assistant", payload);
  if (says_rest) event(session, "agent.status", "\"activity_code\":\"idle\"");
}

static bool
is_waiting(int i)
{
  return !chat[i].answered && !(silent && strcmp(chat[i].said, silent) == 0);
}

static bool
is_ready(int i)
{
  int64_t from = chat[i].at_ms;
  if ((way == IN_TURN || way == LAST_FIRST) && replied_ms > from) from = replied_ms;
  return clock_ms() - from >= (slow && strcmp(chat[i].said, slow) == 0 ? slow_ms : ANSWER_MS);
}

static void
answer_chat(void)
{
  for (int i = 0; i < chat_count; i++) {
    if (!is_waiting(i)) continue;
    int last = i;
    char text[200];
    if (way == LAST_FIRST) {
      for (int j = i + 1; j < chat_count; j++) {
        if (is_waiting(j) && strcmp(chat[j].session, chat[i].session) == 0) last = j;
      }
    }
    if (!is_ready(last)) {
      if (way == IN_TURN || way == LAST_FIRST) return;
      continue;
    }
    chat[last].answered = true;
    snprintf(text, sizeof(text), "%s", chat[last].said);
    for (int j = i + 1; way == TOGETHER && j < chat_count; j++) {
      if (!is_waiting(j) || strcmp(chat[j].session, chat[i].session)) continue;
      chat[j].answered = true;
      last = j;
      strcat(strcat(text, "+"), chat[j].said);
    }
    give_answer(last, text);
  }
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
      if (!request->open || request->returned || clock_ms() - request->at_ms < 100) continue;
      bool listens = strcmp(request->path, "/chat/subscribe") == 0;
      if (listens && is_made(request->session)) continue;
      char json[120];
      int status = listens || (removed && strcmp(request->session, removed) == 0) ? 404 : refused_status ? refused_status : 200;
      request->returned = true;
      snprintf(json, sizeof(json), "{\"ok\":true,\"result\":{\"message_id\":\"m%d-%s\"}}", scene, request->said);
      if (status == 200) hear(request->said, request->session);
      give(request, status, json, true);
    }
    answer_chat();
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
  silent = slow = removed = NULL;
  slow_ms = 30000;
  way = TOGETHER;
  refused_status = 0;
  run(400000);                  /* what is left of the scene before */
  for (int i = 0; i < opened; i++) CHECK(!sdk[i].open);
  memset(heard, 0, sizeof(heard));
  chat_count = opened = 0;
  scene++;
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
  phone("phone");
  run(60000);
  HEARD(1, "a");
  HEARD(2, "b");

  begin("somebody writes in the chat of the questions");
  CHECK(ask(1, "a"));
  run(1000);
  hear("phone", chat[0].session);
  run(200000);
  GAVE_UP(1, TIMEOUT);
  CHECK(ask(2, "b"));
  run(10000);
  HEARD(2, "b");

  begin("the chat is the same for the next question, and without a block it is the main chat");
  CHECK(ask(1, "a"));
  run(10000);
  CHECK(MUSE_say("plain") && ask(2, "b"));
  run(10000);
  HEARD(1, "a");
  HEARD(2, "b");
  CHECK(strlen(chat[0].session) == 36 && strcmp(chat[0].session, chat[2].session) == 0 && !chat[1].session[0]);

  begin("the user deleted the chat");
  char gone[40];
  CHECK(ask(1, "a"));
  run(10000);
  snprintf(gone, sizeof(gone), "%s", chat[0].session);
  removed = gone;
  chat_count = 0;
  CHECK(ask(2, "b"));
  run(10000);
  HEARD(2, "b");
  CHECK(chat_count == 1 && strcmp(chat[0].session, gone));
}

static void
late(void)
{
  begin("an answer that comes after its time is not the next one's");
  slow = "a";
  CHECK(MUSE_ask(1, "a", false, 5000) && ask(2, "b"));
  run(5200);
  GAVE_UP(1, TIMEOUT);
  run(5000);
  CHECK(chat_count == 2 && strcmp(chat[0].session, chat[1].session));
  HEARD(2, "b");
  run(35000);
  HEARD(2, "b");

  begin("the same, and the next question comes later");
  slow = "a";
  CHECK(MUSE_ask(1, "a", false, 5000));
  run(10000);
  GAVE_UP(1, TIMEOUT);
  CHECK(ask(2, "b"));
  run(40000);
  HEARD(2, "b");

  begin("one without an answer harms none after it");
  silent = "a";
  CHECK(MUSE_ask(1, "a", false, 5000) && MUSE_ask(2, "b", false, 20000) && ask(3, "c"));
  run(16000);
  GAVE_UP(1, TIMEOUT);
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
  run(40000);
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

/* ---- How often an answer comes to the right question, to compare ways to tell ---- */

static void
result(int id, const char *said, int64_t asked_ms)
{
  const char *what = "right";
  if (!heard[id].count) what = "not heard";
  else if (!heard[id].text[0]) what = "no answer";
  else if (!strstr(heard[id].text, said)) what = "WRONG";
  else if (strcmp(heard[id].text, said)) what = "with others";
  printf("  %-60s %-11s %5.1f s\n", title, what, heard[id].count ? (heard[id].at_ms - asked_ms) / 1000.0 : 0.0);
}

static void
compare(void)
{
  static const char *const ways[] = { "together", "in turn", "each", "the last first" };
  char name[80];
  for (int before = 0; before < 2; before++) {
    for (int i = 0; i < 4; i++) {
      if (i == EACH) continue;
      snprintf(name, sizeof(name), "phone a second %s, answered %s", before ? "before" : "after", ways[i]);
      begin(name);
      way = i;
      if (before) phone("phone"), run(1000);
      int64_t asked = clock_ms();
      CHECK(ask(1, "a"));
      if (!before) run(1000), phone("phone");
      run(150000);
      result(1, "a", asked);
      snprintf(name, sizeof(name), "  and the next question after it");
      asked = clock_ms();
      CHECK(ask(2, "b"));
      run(150000);
      result(2, "b", asked);
    }
  }
  for (int i = 0; i < 3; i++) {
    begin(i == 0 ? "given up, answered late, then the next" : i == 1 ? "  and the next takes 20 seconds more" : "given up, never answered, then the next");
    way = IN_TURN;
    slow = "a";
    slow_ms = 80000;
    if (i == 2) silent = "a";
    int64_t asked = clock_ms();
    CHECK(MUSE_ask(1, "a", false, 5000) && ask(2, "b"));
    run(81000);
    if (i == 1) slow = "b", slow_ms = 20000;
    run(200000);
    result(2, "b", asked);
  }
  begin("given up, answered late, in the middle of a later one");
  way = EACH;
  slow = "a";
  slow_ms = 71000;
  int64_t asked = clock_ms();
  CHECK(MUSE_ask(1, "a", false, 5000) && ask(2, "b") && ask(3, "c"));
  run(200000);
  result(2, "b", asked);
  result(3, "c", asked);
  begin("answered before anybody can listen to the new chat");
  silent = "a";
  slow = "b";
  slow_ms = 0;
  asked = clock_ms();
  CHECK(MUSE_ask(1, "a", false, 5000) && ask(2, "b"));
  run(150000);
  result(2, "b", asked);
  begin("the last of four in a row");
  asked = clock_ms();
  for (int id = 1; id <= 4; id++) CHECK(ask(id, (const char *[]){ "a", "b", "c", "d" }[id - 1]));
  run(60000);
  result(4, "d", asked);
}

/* With an argument, it prints the comparison too. */
int
main(int argc, char **argv)
{
  if (argc > 1) compare();
  on_the_board();
  in_line();
  late();
  lost();
  muse_replies_free(replies);
  printf("%s port_test.c\n", failures ? "FAIL" : "ok  ");
  return failures != 0;
}
