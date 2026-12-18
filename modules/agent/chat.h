#ifndef CLANKER_CHAT_H
#define CLANKER_CHAT_H

#include "../../src/module.h"

/* Call on the window thread before the first frame. Keep resources valid until shutdown. */
CLANKER_MODULE_API bool clanker_chat_start_standalone(const char *resources);
/* Shut down the directly linked chat before closing the window. */
CLANKER_MODULE_API void clanker_chat_shutdown(void);

#endif
