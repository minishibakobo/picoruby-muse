/* Checks src/reply.c on the computer: cc test/reply_test.c src/reply.c */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../include/muse_reply.h"

static int failures;
static const char *title;
static size_t piece;              /* bytes given at a time */
static muse_replies_t *replies;
static char text[MUSE_REPLY_TEXT + 1];
static bool cut;

static void
check(bool holds, const char *what, int line)
{
  if (holds) return;
  failures++;
  printf("FAIL %s, %zu bytes at a time, line %d: %s\n", title, piece, line, what);
}
#define CHECK(holds) check(holds, #holds, __LINE__)
#define TEXT(expected) check((muse_replies_text(replies, text, &cut), strcmp(text, expected) == 0), text, __LINE__)
#define DONE(now) CHECK(muse_replies_complete(replies, now, false))
#define NOT_DONE(now) CHECK(!muse_replies_complete(replies, now, false))

static void
begin(const char *name)
{
  title = name;
  muse_replies_free(replies);
  replies = muse_replies_new();
  muse_replies_ask(replies, "");
}

static void
feed(const char *data, size_t length, int64_t now)
{
  for (size_t at = 0; at < length; at += piece) {
    size_t part = length - at < piece ? length - at : piece;
    char *exact = malloc(part);   /* so that a sanitizer sees a read past the end */
    memcpy(exact, data + at, part);
    muse_replies_feed(replies, exact, part, now);
    free(exact);
  }
}

static void
event(const char *name, const char *payload, int64_t now)
{
  static char line[64 * 1024];
  int length = snprintf(line, sizeof(line), "{\"type\":\"event\",\"event\":\"%s\",\"payload\":{%s}}\n", name, payload);
  feed(line, (size_t)length, now);
}

static void
acknowledge(void)
{
  static const char json[] = "{\"ok\":true,\"result\":{\"message_id\":\"note\"}}";
  CHECK(muse_replies_acknowledge(replies, json, sizeof(json) - 1));
}

static void
said(void)
{
  event("message.user", "\"message_id\":\"note\"", 0);
  acknowledge();
}

#define START(id) event("delta.message_start", "\"message_id\":\"" id "\"", 0)
#define PIECE(id, part) event("delta.text_append", "\"message_id\":\"" id "\",\"text\":\"" part "\"", 0)
#define END(id) event("delta.message_done", "\"message_id\":\"" id "\"", 0)
#define STORED(id, to, shown) \
  event("message.assistant", "\"message_id\":\"" id "\",\"reply_to_message_id\":\"" to "\",\"display_text\":\"" shown "\"", 0)
#define TRANSCRIPT(id, blocks) \
  "\"message_id\":\"" id "\",\"transcript\":{\"messages\":[{\"id\":\"assistant-msg-" id "\",\"role\":\"assistant\",\"content\":[" blocks "]}]}"

static void
whose(void)
{
  begin("a reply in parts");
  said();
  NOT_DONE(100000);
  START("r1");
  PIECE("r1", "Let me ");
  TEXT("Let me ");
  PIECE("r1", "see.");
  NOT_DONE(100000);
  END("r1");
  NOT_DONE(2999);
  DONE(3000);
  CHECK(muse_replies_complete(replies, 0, true));
  TEXT("Let me see.");

  begin("events before Muse returned the message id");
  event("message.user", "\"message_id\":\"note\"", 0);
  START("r1");
  PIECE("r1", "Yes");
  TEXT("");
  acknowledge();
  TEXT("Yes");

  begin("a reply to somebody else");
  event("message.user", "\"message_id\":\"other\"", 0);
  START("x");
  PIECE("x", "For the other");
  said();
  PIECE("x", " one");
  END("x");
  STORED("x", "other", "For the other one");
  TEXT("");
  NOT_DONE(100000);

  begin("a reply that was under way before");
  PIECE("x", "Old");
  said();
  PIECE("x", " news");
  END("x");
  TEXT("");

  begin("the stored message names another one after all");
  said();
  START("x");
  PIECE("x", "For you?");
  TEXT("For you?");
  STORED("x", "other", "For you?");
  TEXT("");
  NOT_DONE(100000);

  begin("the stored message names ours after all");
  said();
  event("message.user", "\"message_id\":\"other\"", 0);
  START("r1");
  PIECE("r1", "Mi");
  TEXT("");
  STORED("assistant-msg-r1", "note", "Mine");
  TEXT("Mine");
  DONE(3000);

  begin("a reply without our message in the events");
  acknowledge();
  STORED("r1", "note", "Yes");
  TEXT("Yes");

  begin("a reply to the reply");
  said();
  STORED("r1", "note", "One");
  STORED("r2", "r1", "Two");
  TEXT("One\n\nTwo");

  begin("more messages of others than it remembers");
  said();
  START("r1");
  PIECE("r1", "Mine");
  event("message.user", "\"message_id\":\"other\"", 0);
  for (int i = 0; i < 20; i++) {
    char payload[80];
    snprintf(payload, sizeof(payload), "\"message_id\":\"x%d\"", i);
    event("delta.message_start", payload, 0);
  }
  TEXT("Mine");
}

static void
texts(void)
{
  begin("what the reader sees comes before the rest");
  said();
  event("message.assistant", "\"content\":\"raw\",\"display_text\":\"Shown\",\"text\":\"raw\",\"message_id\":\"r1\",\"reply_to_message_id\":\"note\"", 0);
  TEXT("Shown");

  begin("the message's own row of a transcript, without asides");
  said();
  START("r1");
  event("delta.message_done", TRANSCRIPT("r1", "{\"type\":\"text\",\"text\":\"One\"},{\"type\":\"text\",\"text\":\"aside\",\"recipient\":\"commentary\"},"
        "{\"type\":\"tool\",\"text\":\"no\"},{\"text\":\"Two\",\"type\":\"text\"}") ",\"content\":\"raw\"", 0);
  TEXT("One\nTwo");

  begin("a transcript without the message's row");
  said();
  event("message.assistant", "\"message_id\":\"r1\",\"reply_to_message_id\":\"note\",\"content\":\"Mine\",\"transcript\":{\"messages\":"
        "[{\"id\":\"r0\",\"role\":\"assistant\",\"content\":[{\"type\":\"text\",\"text\":\"Older\"}]}]}", 0);
  TEXT("Mine");

  begin("a transcript with only an aside takes the message back");
  said();
  START("r1");
  PIECE("r1", "Draft");
  event("delta.message_done", TRANSCRIPT("r1", "{\"type\":\"text\",\"text\":\"aside\",\"recipient\":\"commentary\"}"), 0);
  TEXT("");

  begin("an empty content says nothing");
  said();
  START("r1");
  PIECE("r1", "Draft");
  event("delta.message_done", "\"message_id\":\"r1\",\"content\":\"\"", 0);
  TEXT("Draft");

  begin("a message that was taken back stays away");
  said();
  START("r1");
  PIECE("r1", "Draft");
  STORED("r1", "note", "");
  event("delta.message_done", "\"message_id\":\"r1\",\"content\":\"Draft\"", 0);
  TEXT("");
  NOT_DONE(100000);

  begin("a live end changes nothing of the stored message");
  said();
  STORED("r1", "note", "Published");
  event("delta.message_done", "\"message_id\":\"r1\",\"display_text\":\"\"", 0);
  TEXT("Published");
  event("message.assistant", "\"message_id\":\"r1\",\"display_text\":\"\",\"display_text_ready\":false", 0);
  TEXT("Published");

  begin("the stored message has the text that the end did not");
  said();
  START("r1");
  END("r1");
  NOT_DONE(100000);
  STORED("assistant-msg-r1", "note", "Four.");
  TEXT("Four.");

  begin("parts that name their own message");
  said();
  event("delta.text_append", "\"message_id\":\"r1\",\"parent_message_id\":\"r1\",\"text\":\"lost\"", 0);
  START("r1");
  event("delta.text_append", "\"message_id\":\"r1\",\"parent_message_id\":\"r1\",\"text\":\"Four.\"", 0);
  TEXT("Four.");

  begin("one of three is taken back");
  said();
  STORED("a", "note", "One");
  STORED("b", "note", "Two");
  STORED("c", "note", "Three");
  STORED("a", "note", "");
  TEXT("Two\n\nThree");

  begin("escapes and UTF-8");
  said();
  STORED("r1", "note", "\\u96e8\\u3067\\u3059 \\ud83c\\udf27 \xe5\x82\x98 \\\"a\\\\b\\\"\\n\\u0007\\ud83c!");
  TEXT("\xe9\x9b\xa8\xe3\x81\xa7\xe3\x81\x99 \xf0\x9f\x8c\xa7 \xe5\x82\x98 \"a\\b\"\n\xef\xbf\xbd!");

  begin("widgets");
  said();
  START("r1");
  PIECE("r1", "Rain. [[hatch_wid");
  TEXT("Rain.");
  PIECE("r1", "get:1]] Bye [1]");
  END("r1");
  TEXT("Rain. Bye [1]");

  begin("only a widget");
  said();
  STORED("r1", "note", "[[hatch_widget:1]]");
  TEXT("");
  DONE(3000);

  begin("a part that comes again");
  said();
  START("r1");
  for (int i = 0; i < 2; i++) {
    static const char line[] = "{\"type\":\"event\",\"event\":\"delta.text_append\",\"seq\":7,\"payload\":{\"message_id\":\"r1\",\"text\":\"Once\"}}\n";
    feed(line, sizeof(line) - 1, 0);
  }
  TEXT("Once");
}

static void
work(void)
{
  begin("Muse is at work between two messages");
  said();
  event("agent.status", "\"activity_code\":\"working\"", 0);
  STORED("r1", "note", "I will look.");
  NOT_DONE(50000);
  STORED("r2", "note", "Found.");
  event("agent.status", "\"activity_code\":\"idle\"", 60000);
  NOT_DONE(60499);
  event("agent.status", "\"activity_code\":\"idle\"", 60499);
  DONE(60500);
  TEXT("I will look.\n\nFound.");

  begin("Muse says that the work is over");
  said();
  event("task.status", "\"status\":\"running\",\"reply_to_message_id\":\"note\"", 0);
  STORED("r1", "note", "Yes");
  event("task.status", "\"status\":\"completed\",\"reply_to_message_id\":\"other\"", 0);
  NOT_DONE(100000);
  event("task.status", "\"status\":\"completed\",\"reply_to_message_id\":\"note\"", 0);
  DONE(0);

  begin("the main chat, where nothing names our message");
  for (int late = 0; late < 2; late++) {
    if (late) begin("the main chat, and Muse returns the message id last");
    event("task.status", "\"status\":\"running\"", 0);
    event("message.user", "\"message_id\":\"note\"", 0);
    if (!late) acknowledge();
    event("agent.status", "\"activity_code\":\"thinking\"", 0);
    START("r1");
    event("delta.text_append", "\"message_id\":\"r1\",\"parent_message_id\":\"r1\",\"text\":\"Four.\"", 0);
    END("r1");
    NOT_DONE(100000);
    event("task.status", "\"status\":\"completed\"", 1000);
    if (!late) NOT_DONE(3999);
    event("agent.status", "\"activity_code\":\"idle\"", 1100);
    if (late) acknowledge();
    NOT_DONE(1599);
    DONE(1600);
    TEXT("Four.");
  }

  begin("Muse goes back to work after a rest");
  said();
  STORED("r1", "note", "One");
  event("agent.status", "\"activity_code\":\"idle\"", 0);
  event("agent.status", "\"activity_code\":\"working\"", 100);
  NOT_DONE(100000);
  event("agent.status", "\"activity_code\":\"idle\"", 200);
  START("r2");
  NOT_DONE(100000);

  begin("a rest before our message, and work in a side chat");
  event("agent.status", "\"activity_code\":\"idle\"", 0);
  said();
  STORED("r1", "note", "One");
  event("agent.status", "\"activity_code\":\"working\",\"is_thread\":true", 0);
  NOT_DONE(2999);
  DONE(3000);

  begin("the work is over without an answer");
  said();
  event("task.status", "\"status\":\"failed\",\"reply_to_message_id\":\"note\"", 0);
  NOT_DONE(2999);
  DONE(3000);
  TEXT("");
}

/* The next question, whose message has this id. */
static void
ask(const char *id)
{
  char json[80];
  muse_replies_ask(replies, "");
  int length = snprintf(json, sizeof(json), "{\"message_id\":\"%s\"}", id);
  CHECK(muse_replies_acknowledge(replies, json, (size_t)length));
}

#define USER(id) event("message.user", "\"message_id\":\"" id "\"", 0)
#define REST(now) event("agent.status", "\"activity_code\":\"idle\"", now)
#define WORK(now) event("agent.status", "\"activity_code\":\"working\"", now)
#define REPLY(id, shown) event("message.assistant", "\"message_id\":\"" id "\",\"display_text\":\"" shown "\"", 0)

static void
one_after_another(void)
{
  begin("the next question, without a word that Muse is at rest");
  said();
  START("r1");
  PIECE("r1", "One");
  END("r1");
  DONE(3000);
  ask("two");
  TEXT("");
  NOT_DONE(100000);
  USER("two");
  START("r2");
  PIECE("r2", "Two");
  END("r2");
  PIECE("r1", "!");
  REPLY("r1", "One!");
  TEXT("Two");
  DONE(3000);

  begin("one answer to us and somebody else, and then one to us in another chat");
  said();
  USER("other");
  START("r1");
  PIECE("r1", "For both");
  END("r1");
  REPLY("r1", "For both");
  TEXT("");
  NOT_DONE(100000);
  muse_replies_ask(replies, "c2");
  CHECK(muse_replies_acknowledge(replies, "{\"message_id\":\"two\"}", 20));
  muse_replies_reopen(replies);
  event("delta.message_start", "\"message_id\":\"r3\",\"session_id\":\"c1\"", 0);
  event("delta.text_append", "\"message_id\":\"r3\",\"text\":\"No\",\"session_id\":\"c1\"", 0);
  event("agent.status", "\"activity_code\":\"working\",\"is_thread\":true,\"session_id\":\"c2\"", 0);
  START("r2");
  PIECE("r2", "Two");
  END("r2");
  TEXT("Two");
  NOT_DONE(100000);
  event("agent.status", "\"activity_code\":\"idle\",\"is_thread\":true,\"session_id\":\"c2\"", 0);
  DONE(500);

  begin("an answer that tells no message leaves those before it open");
  said();
  USER("other");
  START("r1");
  PIECE("r1", "One");
  END("r1");
  STORED("r1b", "note", "One");
  ask("two");
  USER("two");
  START("r2");
  PIECE("r2", "For the other");
  END("r2");
  TEXT("");
  STORED("r2", "other", "For the other");
  TEXT("");
  STORED("r3", "two", "Two");
  TEXT("Two");

  begin("somebody else waits for an answer when we ask");
  said();
  REPLY("r1", "One");
  USER("other");
  ask("two");
  USER("two");
  START("r2");
  PIECE("r2", "For the other");
  END("r2");
  TEXT("");
  START("r3");
  PIECE("r3", "For");
  TEXT("");
  STORED("r3", "two", "For two");
  TEXT("For two");

  begin("the question before had no answer");
  said();
  ask("two");
  USER("two");
  REPLY("r1", "Two");
  TEXT("Two");

  begin("the events start again in the middle of an answer");
  said();
  START("r1");
  PIECE("r1", "On");
  muse_replies_reopen(replies);
  REPLY("r1", "One");
  TEXT("One");
  DONE(3000);

  begin("the events start again for the next question");
  said();
  REPLY("r1", "One");
  USER("other");
  muse_replies_ask(replies, "");
  muse_replies_reopen(replies);
  USER("two");
  REPLY("r2", "Two");
  CHECK(muse_replies_acknowledge(replies, "{\"message_id\":\"two\"}", 20));
  TEXT("Two");

  begin("an end that names its question gives it what came before");
  said();
  USER("other");
  START("r1");
  PIECE("r1", "Yes");
  TEXT("");
  event("delta.message_done", "\"message_id\":\"r1\",\"reply_to_message_id\":\"note\"", 0);
  TEXT("Yes");
  REST(1000);
  NOT_DONE(1499);
  DONE(1500);
}

/* Muse says that it works on the next question before it gives that question. */
static void
early_work(void)
{
  for (int late = 0; late < 2; late++) {
    begin(late ? "work before the next question, and Muse returns its id last" : "work before the next question");
    said();
    START("r1");
    PIECE("r1", "One");
    END("r1");
    event("task.status", "\"status\":\"completed\"", 0);
    REST(0);
    DONE(500);
    muse_replies_ask(replies, "");
    if (!late) CHECK(muse_replies_acknowledge(replies, "{\"message_id\":\"two\"}", 20));
    event("task.status", "\"status\":\"running\"", 1000);
    event("task.status", "\"status\":\"running\"", 1000);
    USER("two");
    WORK(1000);
    START("r2");
    PIECE("r2", "Two");
    if (late) CHECK(muse_replies_acknowledge(replies, "{\"message_id\":\"two\"}", 20));
    TEXT("Two");
    NOT_DONE(100000);
    REST(2000);
    END("r2");
    event("task.status", "\"status\":\"completed\"", 2000);
    NOT_DONE(2499);
    DONE(2500);
    TEXT("Two");
  }

  begin("the work before the next question was more on the one before");
  said();
  REPLY("r1", "One");
  REST(0);
  ask("two");
  WORK(0);
  START("r1b");
  USER("two");
  PIECE("r1b", "More");
  END("r1b");
  TEXT("");
  START("r2");
  PIECE("r2", "Two");
  TEXT("");
  STORED("r2", "two", "Two");
  TEXT("Two");

  begin("work that names the one before is not for the next question");
  said();
  REPLY("r1", "One");
  REST(0);
  ask("two");
  event("agent.status", "\"activity_code\":\"working\",\"reply_to_message_id\":\"note\"", 0);
  WORK(0);
  USER("two");
  START("r1b");
  PIECE("r1b", "More");
  TEXT("");

  begin("the early work was for somebody else, who came before us");
  said();
  REPLY("r1", "One");
  REST(0);
  ask("two");
  WORK(0);
  USER("other");
  USER("two");
  START("x");
  PIECE("x", "For the other");
  TEXT("");
}

static void
sizes(void)
{
  static char payload[40 * 1024];
  begin("a long reply");
  said();
  int used = snprintf(payload, sizeof(payload), "\"message_id\":\"r1\",\"reply_to_message_id\":\"note\",\"display_text\":\"a");
  for (int i = 0; i < 1500; i++) used += snprintf(payload + used, sizeof(payload) - (size_t)used, "\xe3\x81\x82");
  snprintf(payload + used, sizeof(payload) - (size_t)used, "\"");
  event("message.assistant", payload, 0);
  CHECK(muse_replies_text(replies, text, &cut) == 4096 && cut);
  CHECK(memcmp(text + 4093, "\xe3\x81\x82", 4) == 0);
  STORED("r2", "note", "More");
  CHECK(muse_replies_text(replies, text, &cut) == 4096 && cut);
  DONE(3000);

  begin("two that fill it together");
  said();
  for (int i = 0; i < 400; i++) PIECE("none", "0123456789");
  START("r1");
  for (int i = 0; i < 409; i++) PIECE("r1", "0123456789");
  TEXT(text);
  CHECK(!cut);
  STORED("r2", "note", "abcdef");
  CHECK(muse_replies_text(replies, text, &cut) == 4096 && cut);
  CHECK(strcmp(text + 4090, "\n\nabcd") == 0);

  begin("a long event of no use");
  said();
  memset(payload, 'x', sizeof(payload));
  memcpy(payload, "\"a\":\"", 5);
  payload[sizeof(payload) - 2] = '"';
  payload[sizeof(payload) - 1] = '\0';
  feed("{\"event\":\"approvals.snapshot\",\"payload\":{", 41, 0);
  feed(payload, strlen(payload), 0);
  feed("}}\n", 3, 0);
  CHECK(!muse_replies_skipped(replies));
  STORED("r1", "note", "Yes");
  TEXT("Yes");

  begin("an event that is too long, and then the reply");
  said();
  memset(payload, 'x', sizeof(payload));
  payload[sizeof(payload) - 1] = '\n';
  feed(payload, sizeof(payload), 0);
  CHECK(piece >= sizeof(payload) || muse_replies_skipped(replies));
  STORED("r1", "note", "Yes");
  TEXT("Yes");

  begin("what is not an event");
  said();
  static const char *const lines[] = { "", "{", "[]", "{\"a\"}", "nonsense", "{\"type\":\"event\",\"event\":\"message.user\"}", "{\"type\":\"event\"",
    "{\"type\":\"event\",\"event\":\"message.assistant\",\"payload\":{\"message_id\":\"r1\",\"reply_to_message_id\":\"note\",\"display_text\":\"cut",
    "{\"type\":\"event\",\"event\":\"message.assistant\",\"payload\":{\"message_id\":\"assistant-msg-\",\"reply_to_message_id\":\"note\",\"display_text\":\"x\"}}",
    "{\"type\":\"event\",\"event\":\"message.assistant\",\"payload\":[1,{\"x\":null}],\"y\":}" };
  for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) {
    feed(lines[i], strlen(lines[i]), 0);
    feed("\n", 1, 0);
  }
  feed("{\"a\":[\0]}\n", 10, 0);
  TEXT("");
  CHECK(!muse_replies_acknowledge(replies, "{\"ok\":true}", 11));
}

/* The same numbers on every computer, unlike rand(). */
static uint32_t chance;

static int
pick(int below)
{
  chance ^= chance << 13;
  chance ^= chance >> 17;
  chance ^= chance << 5;
  return (int)(chance % (uint32_t)below);
}

/* Muse answers a question of this program and several of others in any order and at the same time, and at times an event names
   no question. Then comes the next one of this program, while others still wait. Each text is the letter of its question, so a wrong letter is an answer that went astray. */
static void
any_order(void)
{
  enum { ALL = 5, TURNS = 4, RUNS = 30000 };
  static const char *const texts[] = { "aaa", "bbb", "ccc", "ddd", "eee" };
  int strays = 0;
  for (int run = 0; run < RUNS; run++) {
    struct { int parts, step; bool seen; } all[ALL] = { 0 };
    char ids[ALL][24], payload[160], json[40];
    chance = (uint32_t)run * 2654435761u + 1;
    begin("any order");
    int failures_before = failures;
    bool returned = false, working = false;
    int more = 0;
    for (int i = 0; i < ALL; i++) {
      all[i].parts = 1 + pick(3);
      snprintf(ids[i], sizeof(ids[i]), "u%d-0", i);
    }
    /* Number 0 is ours. */
    for (int turn = 0; turn < TURNS;) {
      int i = pick(ALL);
      if (!returned && pick(3) == 0) {
        int length = snprintf(json, sizeof(json), "{\"message_id\":\"%s\"}", ids[0]);
        CHECK(muse_replies_acknowledge(replies, json, (size_t)length));
        returned = true;
      }
      if (!all[i].seen) {
        if (pick(4)) continue;
        if (!working && pick(2)) {
          WORK(0);
          working = true;
        }
        snprintf(payload, sizeof(payload), "\"message_id\":\"%s\"", ids[i]);
        event("message.user", payload, 0);
        all[i].seen = true;
        continue;
      }
      bool stored = all[i].step == all[i].parts + 2;
      if (all[i].step <= all[i].parts + 2) {
        if (!working) WORK(0);
        working = true;
        int step = all[i].step++;
        int used = snprintf(payload, sizeof(payload), "\"message_id\":\"r%s\"", ids[i]);
        if (stored || pick(4) == 0) used += snprintf(payload + used, sizeof(payload) - (size_t)used, ",\"reply_to_message_id\":\"%s\"", ids[i]);
        if (step > 0 && step <= all[i].parts) snprintf(payload + used, sizeof(payload) - (size_t)used, ",\"text\":\"%c\"", 'a' + i);
        if (stored) snprintf(payload + used, sizeof(payload) - (size_t)used, ",\"display_text\":\"%.*s\"", all[i].parts, texts[i]);
        event(step == 0 ? "delta.message_start" : stored ? "message.assistant" : step > all[i].parts ? "delta.message_done" : "delta.text_append", payload, 0);
      }
      muse_replies_text(replies, text, &cut);
      for (const char *c = text; *c; c++) CHECK(*c == 'a');
      bool open = false;
      for (int q = 0; q < ALL; q++) open |= all[q].seen && all[q].step <= all[q].parts + 2;
      if (!open && pick(2)) {
        REST(0);
        working = false;
      }
      /* Somebody else has more to say. */
      if (i > 0 && all[i].step > all[i].parts + 2 && pick(4) == 0) {
        all[i].step = 0;
        all[i].seen = false;
        snprintf(ids[i], sizeof(ids[i]), "u%d-%d", i, ++more);
      }
      if (all[0].step <= all[0].parts + 2 || !returned) continue;
      CHECK((int)muse_replies_text(replies, text, &cut) == all[0].parts && !cut);
      all[0].step = 0;
      all[0].seen = returned = false;
      all[0].parts = 1 + pick(3);
      snprintf(ids[0], sizeof(ids[0]), "u0-%d", ++turn);
      muse_replies_ask(replies, "");
    }
    strays += failures > failures_before;
  }
  if (strays) printf("%d of %d orders went wrong\n", strays, RUNS);
}

int
main(void)
{
  static const size_t pieces[] = { 1, 2, 3, 7, 64, 1000, 100000 };
  for (size_t i = 0; i < sizeof(pieces) / sizeof(pieces[0]); i++) {
    piece = pieces[i];
    whose();
    texts();
    work();
    one_after_another();
    early_work();
    sizes();
  }
  any_order();
  muse_replies_free(replies);
  printf("%s reply_test.c\n", failures ? "FAIL" : "ok  ");
  return failures != 0;
}
