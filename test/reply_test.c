/* Checks src/reply.c on the computer: cc test/reply_test.c src/reply.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/muse_reply.h"

static int failures;
static const char *title;
static size_t piece;              /* bytes given at a time */
static muse_reply_t *reply;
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
#define TEXT(expected) check((muse_reply_text(reply, text, &cut), strcmp(text, expected) == 0), text, __LINE__)
#define DONE(now) CHECK(muse_reply_complete(reply, now, false))
#define NOT_DONE(now) CHECK(!muse_reply_complete(reply, now, false))

static void
begin(const char *name)
{
  title = name;
  muse_reply_free(reply);
  reply = muse_reply_new();
}

static void
feed(const char *data, size_t length, int64_t now)
{
  for (size_t at = 0; at < length; at += piece) {
    size_t part = length - at < piece ? length - at : piece;
    char *exact = malloc(part);   /* so that a sanitizer sees a read past the end */
    memcpy(exact, data + at, part);
    muse_reply_feed(reply, exact, part, now);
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
  CHECK(muse_reply_acknowledge(reply, json, sizeof(json) - 1));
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
  CHECK(muse_reply_complete(reply, 0, true));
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
    NOT_DONE(1499);
    DONE(1500);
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
  CHECK(muse_reply_text(reply, text, &cut) == 4096 && cut);
  CHECK(memcmp(text + 4093, "\xe3\x81\x82", 4) == 0);
  STORED("r2", "note", "More");
  CHECK(muse_reply_text(reply, text, &cut) == 4096 && cut);
  DONE(3000);

  begin("two that fill it together");
  said();
  for (int i = 0; i < 400; i++) PIECE("none", "0123456789");
  START("r1");
  for (int i = 0; i < 409; i++) PIECE("r1", "0123456789");
  TEXT(text);
  CHECK(!cut);
  STORED("r2", "note", "abcdef");
  CHECK(muse_reply_text(reply, text, &cut) == 4096 && cut);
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
  CHECK(!muse_reply_skipped(reply));
  STORED("r1", "note", "Yes");
  TEXT("Yes");

  begin("an event that is too long, and then the reply");
  said();
  memset(payload, 'x', sizeof(payload));
  payload[sizeof(payload) - 1] = '\n';
  feed(payload, sizeof(payload), 0);
  CHECK(piece >= sizeof(payload) || muse_reply_skipped(reply));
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
  CHECK(!muse_reply_acknowledge(reply, "{\"ok\":true}", 11));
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
    sizes();
  }
  muse_reply_free(reply);
  printf("%s reply_test.c\n", failures ? "FAIL" : "ok  ");
  return failures != 0;
}
