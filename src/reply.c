#include "../include/muse_reply.h"

#include <stdlib.h>
#include <string.h>

#define MAX_LINE (24 * 1024)
#define MAX_MESSAGES 16
#define MAX_USERS 8
#define QUIET_MS 3000       /* after the last message, when Muse does not say that it is at rest */
#define REST_MS 500         /* after Muse said so, for a correction that comes late */
#define ROW_PREFIX "assistant-msg-"
#define WIDGET "[[hatch_widget:"

/* A message's id, as a hash: 0 is none. */
typedef uint64_t message_id_t;

/* A message of Muse. */
typedef struct {
  message_id_t id;
  message_id_t parent;  /* the message it names as the one it answers */
  message_id_t after;   /* the user's message before its start, 0 if the start was not seen */
  bool sure;            /* that one was the only one Muse had to answer then */
  bool ours;            /* it answers the question */
  bool done;
  bool stored;          /* the stored message gave its text, and outranks the live events */
  bool cut;
  char *text;
  size_t length;
} message_t;

/* A message of the user, from this program or not. */
typedef struct {
  message_id_t id;
  bool rested;          /* Muse was at rest after it, so its answer is over */
  bool over;            /* Muse said that its work on it is over */
  int64_t changed_ms;
} user_t;

typedef struct {
  message_id_t id, other_id;  /* 0 until Muse returned them */
  bool dropped;               /* an answer of more messages than fit */
  int64_t changed_ms;
  uint32_t version;
} question_t;

struct muse_replies {
  message_id_t chat;          /* the side chat of the question */
  question_t question;
  user_t users[MAX_USERS];    /* oldest first */
  int user_count;
  message_id_t guess;         /* the user's message taken up again for work that may be for the next one, 0 if none */
  message_t messages[MAX_MESSAGES];
  int count;
  uint64_t seq_user, seq_stored, seq_live;
  bool busy;
  int64_t busy_ms;            /* when that changed */
  bool skipped;
  bool skipping;
  char *line;
  size_t line_length;
};

/* ---- JSON, read where it lies ---- */

typedef struct {
  const char *at;
  const char *end;
} json_t;

static void
space(json_t *json)
{
  while (json->at < json->end && (*json->at == ' ' || *json->at == '\t' || *json->at == '\r' || *json->at == '\n')) json->at++;
}

static bool
is(const json_t *json, char c)
{
  return json->at < json->end && *json->at == c;
}

static bool
take(json_t *json, char c)
{
  space(json);
  if (!is(json, c)) return false;
  json->at++;
  return true;
}

static bool
skip_string(json_t *json)
{
  if (!take(json, '"')) return false;
  while (json->at < json->end) {
    char c = *json->at++;
    if (c == '"') return true;
    if (c == '\\') {
      if (json->at == json->end) return false;
      json->at++;
    }
  }
  return false;
}

static bool
skip_value(json_t *json)
{
  int depth = 0;
  do {
    space(json);
    if (json->at >= json->end) return false;
    char c = *json->at;
    if (c == '"') {
      if (!skip_string(json)) return false;
    }
    else if (c == '{' || c == '[') {
      depth++;
      json->at++;
    }
    else if (c == '}' || c == ']') {
      if (depth == 0) return false;
      depth--;
      json->at++;
    }
    else if (c == ',' || c == ':') {
      if (depth == 0) return false;
      json->at++;
    }
    else {
      const char *start = json->at;
      while (json->at < json->end && *json->at && !strchr(",:{}[]\" \t\r\n", *json->at)) json->at++;
      if (json->at == start) return false;
    }
  } while (depth > 0);
  return true;
}

static int
hex4(const char *digits)
{
  int value = 0;
  for (int i = 0; i < 4; i++) {
    char c = digits[i];
    int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (digit < 0) return -1;
    value = value << 4 | digit;
  }
  return value;
}

static size_t
utf8(uint32_t code, char *out)
{
  if (code < 0x80) {
    out[0] = (char)code;
    return 1;
  }
  size_t length = code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
  for (size_t i = length - 1; i > 0; i--) {
    out[i] = (char)(0x80 | (code & 0x3f));
    code >>= 6;
  }
  out[0] = (char)((length == 2 ? 0xc0 : length == 3 ? 0xe0 : 0xf0) | code);
  return length;
}

/* The next character of a string in UTF-8: its length, or 0 at the end. */
static size_t
character(json_t *json, char *out)
{
  if (json->at >= json->end || *json->at == '"') return 0;
  unsigned char c = (unsigned char)*json->at++;
  if (c != '\\') {
    size_t length = c < 0xc0 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
    out[0] = (char)c;
    size_t i = 1;
    while (i < length && json->at < json->end && ((unsigned char)*json->at & 0xc0) == 0x80) out[i++] = *json->at++;
    return i;
  }
  if (json->at >= json->end) return 0;
  c = (unsigned char)*json->at++;
  switch (c) {
  case 'n': c = '\n'; break;
  case 't': c = '\t'; break;
  case 'r': c = '\r'; break;
  case 'b': c = '\b'; break;
  case 'f': c = '\f'; break;
  case 'u': {
    int code = json->end - json->at >= 4 ? hex4(json->at) : -1;
    if (code < 0) return utf8(0xfffd, out);
    json->at += 4;
    if (code >= 0xd800 && code < 0xdc00 && json->end - json->at >= 6 && json->at[0] == '\\' && json->at[1] == 'u') {
      int low = hex4(json->at + 2);
      if (low >= 0xdc00 && low < 0xe000) {
        json->at += 6;
        return utf8(0x10000 + ((uint32_t)(code - 0xd800) << 10) + (uint32_t)(low - 0xdc00), out);
      }
    }
    return utf8(code >= 0xd800 && code < 0xe000 ? 0xfffd : (uint32_t)code, out);
  }
  default: break;
  }
  out[0] = (char)c;
  return 1;
}

/* A short string, cut to fit. Empty if the value is not a string. */
static void
name(json_t json, char *out, size_t size)
{
  size_t used = 0;
  space(&json);
  if (take(&json, '"')) {
    char c[4];
    size_t length;
    while ((length = character(&json, c)) && used + length < size) {
      memcpy(out + used, c, length);
      used += length;
    }
  }
  out[used] = '\0';
}

static bool
named(json_t json, const char *expected)
{
  char text[40];
  name(json, text, sizeof(text));
  return strcmp(text, expected) == 0;
}

static bool
is_string(json_t json)
{
  space(&json);
  return is(&json, '"');
}

static message_id_t
hash_of(const char *id)
{
  if (!*id) return 0;
  message_id_t hash = 14695981039346656037ull;
  for (; *id; id++) hash = (hash ^ (unsigned char)*id) * 1099511628211ull;
  return hash ? hash : 1;
}

/* A live event names a message by its id, and the stored message may have a prefix before it. */
static message_id_t
id_of(json_t json)
{
  const size_t prefix = sizeof(ROW_PREFIX) - 1;
  char text[128];
  name(json, text, sizeof(text));
  return hash_of(strncmp(text, ROW_PREFIX, prefix) ? text : text + prefix);
}

/* Steps to the next member of an object, or to the next item of an array when key is NULL. Start with first true. */
static bool
next(json_t *json, bool *first, char *key, size_t size, json_t *value)
{
  if (*first) {
    if (!take(json, key ? '{' : '[')) return false;
  }
  else if (!take(json, ',')) {
    return false;
  }
  *first = false;
  space(json);
  if (key) {
    json_t at = *json;
    if (!skip_string(json) || !take(json, ':')) return false;
    name(at, key, size);
    space(json);
  }
  value->at = json->at;
  if (!skip_value(json)) return false;
  value->end = json->at;
  return true;
}

/* ---- The text of a message ---- */

static void
clear(message_t *message)
{
  free(message->text);
  message->text = NULL;
  message->length = 0;
  message->cut = false;
}

static void
append(muse_replies_t *replies, message_t *message, json_t json)
{
  if (message->cut || !is_string(json)) return;
  take(&json, '"');
  size_t room = MUSE_REPLY_TEXT;
  for (int i = 0; i < replies->count; i++) {
    if (replies->messages[i].ours == message->ours) room -= replies->messages[i].length < room ? replies->messages[i].length : room;
  }
  size_t most = (size_t)(json.end - json.at);     /* an escape is never shorter than what it stands for */
  if (most > room) most = room;
  char *text = realloc(message->text, message->length + most + 1);
  if (!text) {
    message->cut = true;
    return;
  }
  message->text = text;
  char c[4];
  size_t length, used = 0;
  while ((length = character(&json, c))) {
    if (length == 1 && ((unsigned char)c[0] < 0x20 || c[0] == 0x7f) && c[0] != '\n' && c[0] != '\t') continue;
    if (used + length > most) {
      message->cut = true;
      break;
    }
    memcpy(text + message->length + used, c, length);
    used += length;
  }
  message->length += used;
  text[message->length] = '\0';
}

/* The text blocks of the message's own row in a transcript, a line each, without asides. False if it has no such row. */
static bool
read_transcript(muse_replies_t *replies, message_t *message, json_t transcript)
{
  static const char newline[] = "\"\\n\"";
  if (is_string(transcript)) {
    clear(message);
    append(replies, message, transcript);
    return true;
  }
  char key[24];
  json_t value, messages = { 0 }, own = { 0 };
  bool first = true;
  while (next(&transcript, &first, key, sizeof(key), &value)) {
    if (strcmp(key, "messages") == 0) messages = value;
  }
  first = true;
  while (next(&messages, &first, NULL, 0, &value)) {
    json_t row = value, member, content = { 0 };
    bool assistant = false, same = false, start = true;
    while (next(&row, &start, key, sizeof(key), &member)) {
      if (strcmp(key, "role") == 0) assistant = named(member, "assistant");
      else if (strcmp(key, "id") == 0) same = id_of(member) == message->id;
      else if (strcmp(key, "content") == 0) content = member;
    }
    if (assistant && same) own = content;
  }
  if (!is(&own, '[')) return false;
  clear(message);
  first = true;
  while (next(&own, &first, NULL, 0, &value)) {
    json_t member, text = { 0 };
    bool is_text = false, aside = false, start = true;
    while (next(&value, &start, key, sizeof(key), &member)) {
      if (strcmp(key, "type") == 0) is_text = named(member, "text");
      else if (strcmp(key, "recipient") == 0) aside = named(member, "commentary");
      else if (strcmp(key, "text") == 0) text = member;
    }
    if (!is_text || aside || !is_string(text) || text.end - text.at <= 2) continue;
    if (message->length) append(replies, message, (json_t){ newline, newline + sizeof(newline) - 1 });
    append(replies, message, text);
  }
  return true;
}

/* ---- Whose message ---- */

static message_t *
find(muse_replies_t *replies, message_id_t id)
{
  for (int i = 0; id && i < replies->count; i++) {
    if (replies->messages[i].id == id) return &replies->messages[i];
  }
  return NULL;
}

static user_t *
find_user(const muse_replies_t *replies, message_id_t id)
{
  for (int i = 0; id && i < replies->user_count; i++) {
    if (replies->users[i].id == id) return (user_t *)&replies->users[i];
  }
  return NULL;
}

static user_t *
newest_user(muse_replies_t *replies)
{
  return replies->user_count ? &replies->users[replies->user_count - 1] : NULL;
}

static void
add_user(muse_replies_t *replies, message_id_t id)
{
  if (replies->user_count == MAX_USERS) {
    memmove(&replies->users[0], &replies->users[1], sizeof(user_t) * (MAX_USERS - 1));
    replies->user_count--;
  }
  replies->users[replies->user_count++] = (user_t){ .id = id };
}

/* How many messages of the user Muse may still be answering. */
static int
open_users(const muse_replies_t *replies)
{
  int open = 0;
  for (int i = 0; i < replies->user_count; i++) open += !replies->users[i].rested;
  return open;
}

static bool
is_question(const muse_replies_t *replies, message_id_t id)
{
  return id && (id == replies->question.id || id == replies->question.other_id);
}

/* A message that names no other is given to the user's message before it only if Muse had no other to answer. Otherwise it
   waits until an event names it, as the stored message does. */
static void
decide(muse_replies_t *replies, message_t *message)
{
  bool ours = false;
  if (message->parent) {
    const message_t *answered = find(replies, message->parent);
    ours = is_question(replies, message->parent) || (answered && answered->ours);
  }
  else if (message->sure) {
    ours = is_question(replies, message->after);
  }
  if (ours != message->ours) replies->question.version++;
  message->ours = ours;
}

/* Whether it can still turn out to answer the question. */
static bool
is_open(const muse_replies_t *replies, const message_t *message)
{
  if (message->ours) return true;
  if (!message->parent && !message->sure) return message->after != 0;
  return !replies->question.id;
}

static message_t *
add(muse_replies_t *replies, message_id_t id)
{
  if (replies->count == MAX_MESSAGES) {
    int i = 0;
    while (i < MAX_MESSAGES && is_open(replies, &replies->messages[i])) i++;
    if (i == MAX_MESSAGES) {
      for (i = 0; i < MAX_MESSAGES && replies->messages[i].ours;) i++;
    }
    if (i == MAX_MESSAGES) {
      replies->question.dropped = true;
      return NULL;
    }
    clear(&replies->messages[i]);
    memmove(&replies->messages[i], &replies->messages[i + 1], sizeof(message_t) * (size_t)(MAX_MESSAGES - 1 - i));
    replies->count--;
  }
  message_t *message = &replies->messages[replies->count++];
  *message = (message_t){ .id = id };
  return message;
}

/* ---- Events ---- */

typedef struct {
  char event[24];
  bool is_event;
  uint64_t seq;
  message_id_t message_id, id, reply_to, parent, chat;
  bool ready;
  bool thread;      /* of a side chat, and not known to be the question's */
  json_t display_text, transcript, content, text, status, activity;
} event_t;

static void
read_members(event_t *event, json_t json, json_t *payload)
{
  char key[24];
  json_t value;
  bool first = true;
  while (next(&json, &first, key, sizeof(key), &value)) {
    if (payload && strcmp(key, "payload") == 0) *payload = value;
    else if (payload && strcmp(key, "type") == 0) event->is_event = named(value, "event");
    else if (payload && (strcmp(key, "event") == 0 || strcmp(key, "event_name") == 0)) name(value, event->event, sizeof(event->event));
    else if (payload && strcmp(key, "seq") == 0) {
      event->seq = 0;
      for (const char *c = value.at; c < value.end && *c >= '0' && *c <= '9'; c++) event->seq = event->seq * 10 + (uint64_t)(*c - '0');
    }
    else if (strcmp(key, "message_id") == 0) event->message_id = id_of(value);
    else if (strcmp(key, "id") == 0) event->id = id_of(value);
    else if (strcmp(key, "session_id") == 0) event->chat = id_of(value);
    else if (strcmp(key, "reply_to_message_id") == 0) event->reply_to = id_of(value);
    else if (strcmp(key, "parent_message_id") == 0) event->parent = id_of(value);
    else if (strcmp(key, "display_text_ready") == 0) event->ready = !is(&value, 'f');
    else if (strcmp(key, "is_thread") == 0) event->thread = is(&value, 't');
    else if (strcmp(key, "display_text") == 0) event->display_text = value;
    else if (strcmp(key, "transcript") == 0) event->transcript = value;
    else if (strcmp(key, "content") == 0) event->content = value;
    else if (strcmp(key, "text") == 0) event->text = value;
    else if (strcmp(key, "status") == 0) event->status = value;
    else if (strcmp(key, "activity_code") == 0) event->activity = value;
  }
}

static bool
any(json_t json, const char *const *words)
{
  for (; *words; words++) {
    if (named(json, *words)) return true;
  }
  return false;
}

/* The user's message that a status is about: it can name that one, or an answer to it. */
static user_t *
user_of(muse_replies_t *replies, message_id_t about)
{
  user_t *user = find_user(replies, about);
  const message_t *message = find(replies, about);
  if (!user && message) user = find_user(replies, message->parent ? message->parent : message->sure ? message->after : 0);
  if (!user && is_question(replies, about)) {
    add_user(replies, about);
    user = newest_user(replies);
  }
  return user;
}

static void
works_on(muse_replies_t *replies, user_t *user)
{
  if (!user) return;
  user->rested = user->over = false;
  if (user->id == replies->guess) replies->guess = 0;
}

/* Muse can say that it works on a question before it gives the question itself. So work that names no message, after Muse was
   at rest and while the question is still to come, is only taken for more on the message before it until the next one is here. */
static void
works_on_something(muse_replies_t *replies)
{
  user_t *user = newest_user(replies);
  bool guess = user && (replies->guess == user->id || open_users(replies) == 0);
  for (int i = 0; i < replies->user_count; i++) guess &= !is_question(replies, replies->users[i].id);
  works_on(replies, user);
  if (guess) replies->guess = user->id;
}

/* Most of these name no message: then they are of whatever Muse does in this chat. */
static void
on_status(muse_replies_t *replies, const event_t *event, message_id_t parent, int64_t now_ms)
{
  static const char *const ended[] = { "completed", "failed", "errored", "cancelled", "canceled", NULL };
  static const char *const resting[] = { "online", "idle", "", NULL };
  user_t *user = user_of(replies, parent ? parent : event->message_id);
  if (!user && (parent || event->thread)) return;
  json_t state = is_string(event->activity) ? event->activity : event->status;
  if (!is_string(state)) return;
  bool task = strcmp(event->event, "task.status") == 0;
  bool end = task && any(event->status, ended);
  bool busy = !end && !any(state, resting) && !any(state, ended);
  if (user) user->changed_ms = now_ms;
  if (busy && user) works_on(replies, user);
  else if (busy) works_on_something(replies);
  else if (end && user) user->over = true;
  else if (!task && !parent) {
    for (int i = 0; i < replies->user_count; i++) {
      if (!replies->users[i].rested) replies->users[i].changed_ms = now_ms;
      replies->users[i].rested = true;
    }
  }
  /* With more than one to answer, the end of a task is not the end of the work. */
  if (end && open_users(replies) > 1) return;
  if (busy != replies->busy) replies->busy_ms = now_ms;
  replies->busy = busy;
}

static void
on_event(muse_replies_t *replies, const char *line, size_t length, int64_t now_ms)
{
  event_t event = { .ready = true };
  json_t json = { line, line + length }, payload = { 0 };
  read_members(&event, json, &payload);
  if (!event.is_event || !payload.at) return;
  read_members(&event, payload, NULL);
  if (event.chat && replies->chat && event.chat != replies->chat) return;
  if (event.chat && event.chat == replies->chat) event.thread = false;
  message_id_t id = event.message_id ? event.message_id : event.id;
  message_id_t parent = event.reply_to ? event.reply_to : event.parent;

  bool user = strcmp(event.event, "message.user") == 0;
  bool stored = strcmp(event.event, "message.assistant") == 0;
  bool start = strcmp(event.event, "delta.message_start") == 0;
  bool piece = strcmp(event.event, "delta.text_append") == 0;
  bool done = strcmp(event.event, "delta.message_done") == 0;
  bool status = strcmp(event.event, "agent.status") == 0 || strcmp(event.event, "task.status") == 0;
  if (!user && !stored && !start && !piece && !done && !status) return;

  /* A stored message keeps the number it took when it started, so each kind counts on its own. */
  uint64_t *seq = user ? &replies->seq_user : stored ? &replies->seq_stored : &replies->seq_live;
  if (event.seq) {
    if (event.seq <= *seq) return;
    *seq = event.seq;
  }
  if (status) {
    on_status(replies, &event, parent, now_ms);
    return;
  }
  if (!id) return;
  if (user) {
    if (find_user(replies, id)) return;
    user_t *before = find_user(replies, replies->guess);
    if (before) before->rested = true;
    replies->guess = 0;
    add_user(replies, id);
    return;
  }

  message_t *message = find(replies, id);
  if (parent == id) {
    if (!message) return;
    parent = 0;
  }
  if (!message) {
    message = add(replies, id);
    if (!message) return;
    /* A piece without a start is of a message that was under way before. */
    const user_t *before = newest_user(replies);
    if (before && (start || stored)) {
      message->after = before->id;
      message->sure = open_users(replies) == !before->rested;
    }
  }
  if (parent) message->parent = parent;
  decide(replies, message);
  if (start) works_on(replies, message->parent ? find_user(replies, message->parent) : newest_user(replies));
  if (!is_open(replies, message)) {
    clear(message);
    return;
  }
  if (message->ours) {
    replies->question.changed_ms = now_ms;
    replies->question.version++;
  }

  if (start) return;
  if (piece) {
    if (!message->done) append(replies, message, is_string(event.text) ? event.text : event.content);
    return;
  }
  if (done && message->done && (message->stored || message->length)) return;
  if (!event.ready) {
    /* A draft: it is not the end, and it empties nothing. */
    if (message->done || !is_string(event.display_text) || event.display_text.end - event.display_text.at <= 2) return;
    clear(message);
    append(replies, message, event.display_text);
    return;
  }

  /* The text a reader sees, then the message's own row in the transcript, then the rest. */
  bool has_text = true;
  if (is_string(event.display_text)) {
    clear(message);
    append(replies, message, event.display_text);
  }
  else if (!event.transcript.at || !read_transcript(replies, message, event.transcript)) {
    json_t rest = is_string(event.content) ? event.content : event.text;
    has_text = is_string(rest) && rest.end - rest.at > 2;
    if (has_text) {
      clear(message);
      append(replies, message, rest);
    }
  }
  message->done = true;
  /* An empty text takes the message back, and no live event gives it again. */
  if (has_text && (stored || !message->length)) message->stored = true;
}

/* ---- For the caller ---- */

muse_replies_t *
muse_replies_new(void)
{
  return calloc(1, sizeof(muse_replies_t));
}

static void
drop_line(muse_replies_t *replies)
{
  free(replies->line);
  replies->line = NULL;
  replies->line_length = 0;
}

void
muse_replies_free(muse_replies_t *replies)
{
  if (!replies) return;
  for (int i = 0; i < replies->count; i++) clear(&replies->messages[i]);
  drop_line(replies);
  free(replies);
}

void
muse_replies_reopen(muse_replies_t *replies)
{
  /* What happened in between is not known, so only a question that is under way keeps what came before. */
  if (!replies->question.id) replies->user_count = 0;
  /* The first message of a side chat makes it, before anybody can listen. */
  else if (!find_user(replies, replies->question.id)) add_user(replies, replies->question.id);
  drop_line(replies);
  replies->skipping = replies->skipped = replies->busy = false;
  replies->guess = 0;
  replies->seq_user = replies->seq_stored = replies->seq_live = 0;
}

/* Muse need not say that it is at rest, so a message of the user whose answer is done counts as answered. An answer that does
   not tell its message settles nothing: the ones before it can still get theirs. */
void
muse_replies_ask(muse_replies_t *replies, const char *chat)
{
  for (int i = 0; i < replies->user_count; i++) {
    user_t *user = &replies->users[i];
    if (is_question(replies, user->id)) user->rested = true;
    for (int j = 0; j < replies->count; j++) {
      const message_t *message = &replies->messages[j];
      if (message->done && user->id == (message->parent ? message->parent : message->sure ? message->after : 0)) user->rested = true;
    }
  }
  for (int i = 0; i < replies->count; i++) {
    message_t *message = &replies->messages[i];
    clear(message);
    message->ours = false;
    if (message->done && !message->sure) message->after = 0;    /* whose it was no longer matters */
  }
  if (hash_of(chat) != replies->chat) replies->user_count = replies->count = 0;
  replies->chat = hash_of(chat);
  replies->question = (question_t){ 0 };
  replies->guess = 0;
  replies->skipped = false;
}

bool
muse_replies_acknowledge(muse_replies_t *replies, const char *text, size_t length)
{
  json_t json = { text, text + length }, value, result = json;
  char key[24];
  bool first = true;
  while (next(&json, &first, key, sizeof(key), &value)) {
    if (strcmp(key, "result") == 0 && is(&value, '{')) result = value;
  }
  event_t ids = { 0 };
  read_members(&ids, result, NULL);
  if (!ids.message_id) return false;
  replies->question.id = ids.message_id;
  replies->question.other_id = ids.reply_to;
  for (int i = 0; i < replies->count; i++) decide(replies, &replies->messages[i]);
  for (int i = 0; i < replies->count; i++) {
    if (!is_open(replies, &replies->messages[i])) clear(&replies->messages[i]);
  }
  return true;
}

/* Whether the beginning of a line already tells that it is of no use: the event comes first. So a large one, such as the
   list of approvals that the events start with, takes no memory. */
static bool
useless(const char *line, size_t length)
{
  static const char *const used[] = { "message.", "delta.", "agent.status", "task.status", NULL };
  json_t json = { line, line + length }, value;
  char key[24], event[24];
  if (!take(&json, '{')) return false;
  json_t at = json;
  if (!skip_string(&json) || !take(&json, ':')) return false;
  name(at, key, sizeof(key));
  value = json;
  if (strcmp(key, "event") || !skip_string(&json)) return false;
  name(value, event, sizeof(event));
  for (const char *const *word = used; *word; word++) {
    if (strncmp(event, *word, strlen(*word)) == 0) return false;
  }
  return true;
}

void
muse_replies_feed(muse_replies_t *replies, const char *data, size_t length, int64_t now_ms)
{
  while (length) {
    const char *newline = memchr(data, '\n', length);
    size_t part = newline ? (size_t)(newline - data) : length;
    if (newline && !replies->line && !replies->skipping) {
      on_event(replies, data, part, now_ms);
    }
    else if (part && !replies->line && !replies->skipping && useless(data, part)) {
      replies->skipping = true;
    }
    else if (part && !replies->skipping) {
      char *line = replies->line_length + part <= MAX_LINE ? realloc(replies->line, replies->line_length + part) : NULL;
      if (line) {
        memcpy(line + replies->line_length, data, part);
        replies->line = line;
        replies->line_length += part;
        if (useless(line, replies->line_length)) {
          drop_line(replies);
          replies->skipping = true;
        }
      }
      else {
        drop_line(replies);
        replies->skipping = replies->skipped = true;
      }
    }
    if (newline) {
      if (replies->line) on_event(replies, replies->line, replies->line_length, now_ms);
      drop_line(replies);
      replies->skipping = false;
      part++;
    }
    data += part;
    length -= part;
  }
}

bool
muse_replies_complete(const muse_replies_t *replies, int64_t now_ms, bool at_end)
{
  const question_t *question = &replies->question;
  bool answered = false, unnamed = false;
  if (!question->id) return false;
  for (int i = 0; i < replies->count; i++) {
    const message_t *message = &replies->messages[i];
    if (!message->ours && !message->parent && !message->sure && message->after) unnamed = true;
    if (!message->ours) continue;
    if (!message->done) return false;
    if (message->length) answered = true;
  }
  const user_t *user = find_user(replies, question->id);
  bool over = user && user->over;
  bool rested = user && user->rested;
  if (replies->busy && !over && !rested) return false;
  if (!answered && !over) return false;
  if (at_end) return true;
  int64_t since = question->changed_ms;
  if (user && user->changed_ms > since) since = user->changed_ms;
  if (!over && !rested && replies->busy_ms > since) since = replies->busy_ms;
  int64_t quiet = !answered || unnamed ? QUIET_MS : over ? 0 : rested ? REST_MS : QUIET_MS;
  return now_ms - since >= quiet;
}

/* Leaves out the marks of widgets, which only the app can show, with the space before each. */
static size_t
strip_widgets(char *text, size_t length, bool whole)
{
  const size_t mark = sizeof(WIDGET) - 1;
  size_t used = 0;
  for (size_t i = 0; i < length;) {
    size_t left = length - i;
    size_t compared = left < mark ? left : mark;
    bool open = text[i] == '[' && memcmp(text + i, WIDGET, compared) == 0 && (left >= mark || !whole);
    if (!open) {
      text[used++] = text[i++];
      continue;
    }
    while (used && (text[used - 1] == ' ' || text[used - 1] == '\n')) used--;
    size_t end = i;
    while (end + 1 < length && !(text[end] == ']' && text[end + 1] == ']')) end++;
    i = end + 1 < length ? end + 2 : length;
  }
  return used;
}

size_t
muse_replies_text(const muse_replies_t *replies, char *text, bool *cut)
{
  size_t used = 0;
  *cut = replies->question.dropped;
  for (int i = 0; i < replies->count; i++) {
    const message_t *message = &replies->messages[i];
    if (!message->ours || !message->length) continue;
    *cut |= message->cut;
    size_t gap = used ? 2 : 0;
    size_t length = message->length;
    if (used + gap + length > MUSE_REPLY_TEXT) {
      *cut = true;
      if (used + gap >= MUSE_REPLY_TEXT) break;
      length = MUSE_REPLY_TEXT - used - gap;
      while (length && ((unsigned char)message->text[length] & 0xc0) == 0x80) length--;
    }
    memcpy(text + used + gap, message->text, length);
    length = strip_widgets(text + used + gap, length, message->done && !message->cut);
    if (!length) continue;
    if (gap) memcpy(text + used, "\n\n", 2);
    used += gap + length;
  }
  text[used] = '\0';
  return used;
}

uint32_t
muse_replies_version(const muse_replies_t *replies)
{
  return replies->question.version;
}

bool
muse_replies_skipped(const muse_replies_t *replies)
{
  return replies->skipped;
}
