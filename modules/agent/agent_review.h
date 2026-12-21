#ifndef CLANKER_AGENT_REVIEW_H
#define CLANKER_AGENT_REVIEW_H

#include <stdbool.h>
#include <stdint.h>

typedef struct Agent_Reviews Agent_Reviews;

typedef enum {
    REVIEW_WAITING, REVIEW_QUESTION, REVIEW_SENDING, REVIEW_SENT, REVIEW_FAILED,
} Review_Delivery;

typedef Review_Delivery (*Review_Deliver)(void *context, uint32_t worker, const char *prompt, bool started);

const char *agent_review_open(Agent_Reviews **, const char *workspace, uint32_t worker,
                              const char *name, const char *path, uint32_t *id, bool *opened);
void agent_reviews_tick(Agent_Reviews *, int64_t now_ms, Review_Deliver, void *);
void agent_reviews_suspend(Agent_Reviews *);
void agent_reviews_close(Agent_Reviews *);

#endif
