/* Checks src/reply.c on the computer: cc test/reply_test.c src/reply.c */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../include/muse_reply.h"

static int failures;
static const char *title;
static size_t piece;              /* bytes given at a time */
static muse_replies_t *replies;
static char text[MUSE_REPLY_TEXT + 1];
static bool cut;
static int asked;                 /* the question that the checks are about */

static void
check(bool holds, const char *what, int line)
{
  if (holds) return;
  failures++;
  printf("FAIL %s, %zu bytes at a time, line %d: %s\n", title, piece, line, what);
}
#define CHECK(holds) check(holds, #holds, __LINE__)
#define TEXT(expected) check((muse_replies_text(replies, asked, text, &cut), strcmp(text, expected) == 0), text, __LINE__)
#define DONE(now) CHECK(muse_replies_complete(replies, asked, now, false))
#define NOT_DONE(now) CHECK(!muse_replies_complete(replies, asked, now, false))

static void
begin(const char *name)
{
  title = name;
  muse_replies_free(replies);
  replies = muse_replies_new();
  asked = muse_replies_ask(replies);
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
  CHECK(muse_replies_acknowledge(replies, asked, json, sizeof(json) - 1));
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
  CHECK(muse_replies_complete(replies, asked, 0, true));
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

/* One more question, whose message has this id. */
static int
ask(const char *id)
{
  char json[80];
  int number = muse_replies_ask(replies);
  int length = snprintf(json, sizeof(json), "{\"message_id\":\"%s\"}", id);
  CHECK(number >= 0 && muse_replies_acknowledge(replies, number, json, (size_t)length));
  return number;
}

#define USER(id) event("message.user", "\"message_id\":\"" id "\"", 0)
#define REST(now) event("agent.status", "\"activity_code\":\"idle\"", now)
#define WORK(now) event("agent.status", "\"activity_code\":\"working\"", now)

static void
several(void)
{
  begin("two at once, and the live events name neither");
  said();
  int second = ask("two");
  USER("two");
  WORK(0);
  START("r1");
  PIECE("r1", "For one");
  END("r1");
  TEXT("");
  asked = second;
  TEXT("");
  NOT_DONE(100000);
  STORED("r1", "note", "For one");
  TEXT("");
  asked = 0;
  TEXT("For one");
  NOT_DONE(100000);
  START("r2");
  PIECE("r2", "For two");
  STORED("r2", "two", "For two.");
  REST(1000);
  NOT_DONE(1499);
  DONE(1500);
  TEXT("For one");
  asked = second;
  DONE(1500);
  TEXT("For two.");

  begin("two at once, answered the other way round");
  said();
  second = ask("two");
  USER("two");
  event("delta.message_start", "\"message_id\":\"r2\",\"reply_to_message_id\":\"two\"", 0);
  event("delta.message_start", "\"message_id\":\"r1\",\"reply_to_message_id\":\"note\"", 0);
  PIECE("r1", "On");
  PIECE("r2", "Tw");
  PIECE("r1", "e");
  PIECE("r2", "o");
  TEXT("One");
  asked = second;
  TEXT("Two");

  begin("the second comes while the first is answered");
  said();
  START("r1");
  PIECE("r1", "For ");
  second = ask("two");
  USER("two");
  PIECE("r1", "one");
  END("r1");
  TEXT("For one");
  asked = second;
  TEXT("");
  asked = 0;
  REST(0);
  DONE(500);
  WORK(600);
  DONE(600);
  muse_replies_forget(replies, 0, true);
  asked = second;
  START("r2");
  PIECE("r2", "For two");
  END("r2");
  NOT_DONE(100000);
  TEXT("For two");
  REST(700);
  DONE(1200);

  begin("an end that names its question gives it what came before");
  said();
  second = ask("two");
  USER("two");
  START("r1");
  PIECE("r1", "For two");
  event("delta.message_done", "\"message_id\":\"r1\",\"reply_to_message_id\":\"two\"", 0);
  TEXT("");
  asked = second;
  TEXT("For two");

  begin("the ids come last, in the other order");
  second = muse_replies_ask(replies);
  USER("note");
  USER("two");
  STORED("r1", "note", "One");
  STORED("r2", "two", "Two");
  CHECK(muse_replies_acknowledge(replies, second, "{\"message_id\":\"two\"}", 20));
  TEXT("");
  acknowledge();
  TEXT("One");
  asked = second;
  TEXT("Two");

  begin("an other id that two have is nobody's");
  CHECK(muse_replies_acknowledge(replies, 0, "{\"message_id\":\"a\",\"reply_to_message_id\":\"c\"}", 43));
  second = muse_replies_ask(replies);
  CHECK(muse_replies_acknowledge(replies, second, "{\"message_id\":\"b\",\"reply_to_message_id\":\"c\"}", 43));
  STORED("r1", "c", "For whom?");
  TEXT("");
  asked = second;
  TEXT("");

  begin("an answer that was given up comes late");
  said();
  WORK(0);
  muse_replies_forget(replies, 0, false);
  muse_replies_reopen(replies);
  asked = ask("two");
  USER("two");
  START("r1");
  PIECE("r1", "For one");
  END("r1");
  TEXT("");
  STORED("r1", "note", "For one");
  REST(0);
  TEXT("");
  NOT_DONE(100000);
  STORED("r2", "two", "For two");
  TEXT("For two");

  begin("one that was given up before Muse returned its id");
  muse_replies_forget(replies, 0, false);
  muse_replies_reopen(replies);
  asked = ask("two");
  USER("two");
  START("r1");
  PIECE("r1", "For whom?");
  TEXT("");

  begin("one after the other, without a word that Muse is at rest");
  said();
  START("r1");
  PIECE("r1", "One");
  END("r1");
  DONE(3000);
  muse_replies_forget(replies, 0, true);
  muse_replies_reopen(replies);
  asked = ask("two");
  USER("two");
  START("r2");
  PIECE("r2", "Two");
  END("r2");
  TEXT("Two");
  DONE(3000);

  begin("as many as can wait, and a long answer for each");
  said();
  int all[MUSE_REPLY_QUESTIONS] = { asked };
  static const char *const ids[] = { "note", "q1", "q2", "q3" };
  static char payload[8 * 1024];
  for (int i = 1; i < MUSE_REPLY_QUESTIONS; i++) all[i] = ask(ids[i]);
  CHECK(muse_replies_ask(replies) == -1);
  for (int i = MUSE_REPLY_QUESTIONS - 1; i >= 0; i--) {
    int used = snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\",\"reply_to_message_id\":\"%s\",\"display_text\":\"", i, ids[i]);
    memset(payload + used, 'a' + i, 4096);
    strcpy(payload + used + 4096, "\"");
    event("message.assistant", payload, 0);
  }
  for (int i = 0; i < MUSE_REPLY_QUESTIONS; i++) {
    CHECK(muse_replies_text(replies, all[i], text, &cut) == 4096 && !cut);
    CHECK(text[0] == 'a' + i && text[4095] == 'a' + i);
  }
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
  CHECK(muse_replies_text(replies, asked, text, &cut) == 4096 && cut);
  CHECK(memcmp(text + 4093, "\xe3\x81\x82", 4) == 0);
  STORED("r2", "note", "More");
  CHECK(muse_replies_text(replies, asked, text, &cut) == 4096 && cut);
  DONE(3000);

  begin("two that fill it together");
  said();
  for (int i = 0; i < 400; i++) PIECE("none", "0123456789");
  START("r1");
  for (int i = 0; i < 409; i++) PIECE("r1", "0123456789");
  TEXT(text);
  CHECK(!cut);
  STORED("r2", "note", "abcdef");
  CHECK(muse_replies_text(replies, asked, text, &cut) == 4096 && cut);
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
  CHECK(!muse_replies_acknowledge(replies, asked, "{\"ok\":true}", 11));
}

/* Muse answers questions of this program and of others in any order and at the same time, and at times an event names no
   question. Each text is the letter of its question, so a wrong letter is an answer that went astray. */
static void
any_order(void)
{
  enum { ALL = 7, OTHERS = 3 };
  begin("any order");
  for (int run = 0; run < 3000; run++) {
    struct { int number, parts, step; bool returned, seen; } all[ALL];
    char id[16], payload[160], json[40];
    srand((unsigned)run);
    begin("any order");
    muse_replies_forget(replies, asked, true);
    for (int i = 0; i < ALL; i++) {
      all[i].number = i < OTHERS ? -1 : muse_replies_ask(replies);
      all[i].parts = 1 + rand() % 3;
      all[i].step = 0;
      all[i].returned = i < OTHERS;
      all[i].seen = false;
    }
    bool working = false;
    for (int left = ALL; left > 0;) {
      int i = rand() % ALL;
      snprintf(id, sizeof(id), "u%d", i);
      if (!all[i].returned && rand() % 3 == 0) {
        int length = snprintf(json, sizeof(json), "{\"message_id\":\"%s\"}", id);
        CHECK(muse_replies_acknowledge(replies, all[i].number, json, (size_t)length));
        all[i].returned = true;
      }
      if (!all[i].seen) {
        if (rand() % 4) continue;
        snprintf(payload, sizeof(payload), "\"message_id\":\"%s\"", id);
        event("message.user", payload, 0);
        all[i].seen = true;
        continue;
      }
      if (all[i].step > all[i].parts + 2) continue;
      if (!working) WORK(0);
      working = true;
      int step = all[i].step++;
      int used = snprintf(payload, sizeof(payload), "\"message_id\":\"r%d\"", i);
      bool stored = step == all[i].parts + 2;
      if (stored || rand() % 4 == 0) used += snprintf(payload + used, sizeof(payload) - (size_t)used, ",\"reply_to_message_id\":\"%s\"", id);
      if (step > 0 && step <= all[i].parts) snprintf(payload + used, sizeof(payload) - (size_t)used, ",\"text\":\"%c\"", 'a' + i);
      if (stored) snprintf(payload + used, sizeof(payload) - (size_t)used, ",\"display_text\":\"%.*s\"", all[i].parts, (const char *[]){ "aaa", "bbb", "ccc", "ddd", "eee", "fff", "ggg" }[i]);
      event(step == 0 ? "delta.message_start" : stored ? "message.assistant" : step > all[i].parts ? "delta.message_done" : "delta.text_append", payload, 0);
      if (stored) left--;
      for (int q = OTHERS; q < ALL; q++) {
        muse_replies_text(replies, all[q].number, text, &cut);
        for (const char *c = text; *c; c++) CHECK(*c == 'a' + q);
      }
      bool open = false;
      for (int q = 0; q < ALL; q++) open |= all[q].seen && all[q].step <= all[q].parts + 2;
      if (!open && rand() % 2) {
        REST(0);
        working = false;
      }
    }
    REST(0);
    for (int q = OTHERS; q < ALL; q++) {
      asked = all[q].number;
      if (!all[q].returned) {
        int length = snprintf(json, sizeof(json), "{\"message_id\":\"u%d\"}", q);
        CHECK(muse_replies_acknowledge(replies, asked, json, (size_t)length));
      }
    }
    for (int q = OTHERS; q < ALL; q++) {
      asked = all[q].number;
      DONE(500);
      CHECK((int)muse_replies_text(replies, asked, text, &cut) == all[q].parts && text[0] == 'a' + q && !cut);
    }
  }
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
    several();
    sizes();
  }
  any_order();
  muse_replies_free(replies);
  printf("%s reply_test.c\n", failures ? "FAIL" : "ok  ");
  return failures != 0;
}
