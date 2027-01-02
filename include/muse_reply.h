#ifndef MUSE_REPLY_DEFINED_H_
#define MUSE_REPLY_DEFINED_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Finds the answer to a question in the events of the chat. Plain C, and the caller locks. */

/* Bytes of text kept of an answer. */
#define MUSE_REPLY_TEXT 4096

typedef struct muse_replies muse_replies_t;

muse_replies_t *muse_replies_new(void);
void muse_replies_free(muse_replies_t *replies);

/* The events start again, on a new request. A question that Muse has taken goes on. */
void muse_replies_reopen(muse_replies_t *replies);

/* A new question, in place of the one before. Ask it when the answer to that one is complete or will not come: while Muse
   has two to answer, it may give one answer to both, and need not tell which one an answer is for. chat: the id of its side chat, or "" for the main chat. */
void muse_replies_ask(muse_replies_t *replies, const char *chat);

/* What Muse returned for the question: its id. False if it holds none. */
bool muse_replies_acknowledge(muse_replies_t *replies, const char *json, size_t length);

/* The next bytes of the events, one JSON object a line, in pieces of any size. */
void muse_replies_feed(muse_replies_t *replies, const char *data, size_t length, int64_t now_ms);

/* Whether the answer is whole: its messages are done and Muse is not at work on it. That is known soon after Muse says that
   it is at rest, and without that after a few quiet seconds, or when the events are at their end. */
bool muse_replies_complete(const muse_replies_t *replies, int64_t now_ms, bool at_end);

/* The answer so far, up to MUSE_REPLY_TEXT bytes and a NUL. Returns its length. */
size_t muse_replies_text(const muse_replies_t *replies, char *text, bool *cut);

/* Goes up when the text may have changed. */
uint32_t muse_replies_version(const muse_replies_t *replies);

/* Whether an event was too long to read. */
bool muse_replies_skipped(const muse_replies_t *replies);

#ifdef __cplusplus
}
#endif

#endif
